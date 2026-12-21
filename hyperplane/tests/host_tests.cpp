#include "processor.h"
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <iostream>
#include <limits>
using namespace hyperplane;
namespace {
size_t checks=0;
float maxAdapterError=0, maximumPeak=0;
void require(bool ok, const char* message) {
    ++checks;
    if(!ok) { std::cerr << "FAIL: " << message << '\n'; std::exit(1); }
}
void near(float a,float b,float tolerance,const char* message) {
    maxAdapterError=std::max(maxAdapterError,std::fabs(a-b));
    require(std::isfinite(a)&&std::isfinite(b)&&std::fabs(a-b)<=tolerance,message);
}
ControlInputs controls(float amount=0.6f) {
    ControlInputs p; p.knobs[0]=amount; p.knobs[1]=0.25f; p.knobs[2]=0.5f; p.knobs[3]=1; return p;
}
void controlLaw() {
    const float knob[]={0,.25f,.5f,.75f,1}, drive[]={0,50,100,450,800};
    for(int i=0;i<5;++i) near(drivePercent(knob[i]),drive[i],0,"Drive anchor");
    for(float k : {0.0f,0.5f,1.0f}) for(float cv : {-5.0f,0.0f,5.0f}) {
        near(normalizedPosition(k,cv),std::max(0.0f,std::min(1.0f,k+cv/10)),0,"CV summing and clamp");
    }
    for(auto effect : {Effect::Fold,Effect::Saturate,Effect::Distort}) {
        const int count=effect==Effect::Fold?2:effect==Effect::Saturate?3:8;
        ControlMapper mapper;
        for(int model=0;model<count;++model) {
            auto p=controls(); p.knobs[1]=(model+0.5f)/count;
            const auto mapped=mapper.map(effect,p);
            require(mapped.model==model,"every model reachable in upstream order");
            require(mapped.level==100 && mapped.memory==50,"fixed Level and Memory");
        }
        mapper=ControlMapper{}; auto p=controls(); p.knobs[1]=0;
        require(mapper.map(effect,p).model==0,"model initial");
        p.knobs[1]=1.0f/count+0.004f;
        require(mapper.map(effect,p).model==0,"hysteresis inside positive boundary");
        p.knobs[1]=1.0f/count+0.006f;
        require(mapper.map(effect,p).model==1,"hysteresis outside positive boundary");
        p.knobs[1]=1.0f/count-0.004f;
        require(mapper.map(effect,p).model==1,"hysteresis inside negative boundary");
        p.knobs[1]=1.0f/count-0.006f;
        require(mapper.map(effect,p).model==0,"hysteresis outside negative boundary");
    }
}
void adapterParity() {
    for(float rate : {44100.0f,48000.0f,96000.0f}) for(auto effect : {Effect::Fold,Effect::Saturate,Effect::Distort}) {
        const int count=effect==Effect::Fold?2:effect==Effect::Saturate?3:8;
        for(int model=0;model<count;++model) for(float amount : {0.0f,0.5f,1.0f}) {
            Processor volts(DevelopmentProfile::HistoricalLpOff), normalized(DevelopmentProfile::HistoricalLpOff);
            volts.initialise(rate,effect); normalized.initialise(rate,effect);
            auto p=controls(amount); p.knobs[1]=(model+0.5f)/count;
            for(int i=0;i<5000;++i) {
                const float left=0.5f*std::sin(6.28318530718f*113*i/rate);
                const float right=0.7f*std::sin(6.28318530718f*997*i/rate);
                if(i==2100) { p.cvVolts[0]=2; p.cvVolts[2]=-3; p.knobs[3]=0.7f; }
                const bool mode=i==3000 || i==3050;
                const auto a=volts.processRackVolts({5*left,5*right},p,mode);
                const auto b=normalized.processNormalized({left,right},p,mode);
                near(a.left,b.left*5,3e-5f,"Rack / normalized left units");
                near(a.right,b.right*5,3e-5f,"Rack / normalized right units");
                require(volts.selectedEffect()==normalized.selectedEffect(),"mode selection parity");
                maximumPeak=std::max(maximumPeak,std::max(std::fabs(a.left),std::fabs(a.right)));
                require(std::fabs(a.left)<=10.01f&&std::fabs(a.right)<=10.01f,"in-domain bounded output");
            }
        }
    }
}
void stereoAndDry() {
    for(auto effect : {Effect::Fold,Effect::Saturate,Effect::Distort}) {
        Processor both(DevelopmentProfile::HistoricalLpOff), left(DevelopmentProfile::HistoricalLpOff), right(DevelopmentProfile::HistoricalLpOff), dry(DevelopmentProfile::HistoricalLpOff);
        for(auto* processor : {&both,&left,&right,&dry}) processor->initialise(48000,effect);
        auto p=controls(0.6f), d=p; d.knobs[3]=0;
        for(int i=0;i<10000;++i) {
            const float l=0.4f*std::sin(i*.07f),r=0.7f*std::sin(i*.023f);
            const auto a=both.processNormalized({l,r},p,false);
            const auto b=left.processNormalized({l,0},p,false),c=right.processNormalized({0,r},p,false);
            near(a.left,b.left,0,"left independent of right history");
            near(a.right,c.right,0,"right independent of left history");
            near(b.right,0,1e-6f,"unpatched right remains silent");
            near(c.left,0,1e-6f,"unpatched left remains silent");
            const auto bypass=dry.processNormalized({l,r},d,false);
            if(i>500) { near(bypass.left,l,2e-6f,"Mix zero left dry"); near(bypass.right,r,2e-6f,"Mix zero right dry"); }
        }
    }
}
void switchingAndReset() {
    Processor p(DevelopmentProfile::HistoricalLpOff); auto controls_=controls();
    for(int i=0;i<600;++i) p.processNormalized({0.2f,-0.2f},controls_,false);
    require(p.envelope()==1,"startup fade settles");
    p.processNormalized({0.2f,-0.2f},controls_,true);
    require(p.selectedEffect()==Effect::Saturate,"first mode press");
    StereoFrame seam{};
    for(int i=1;i<480;++i) seam=p.processNormalized({0.2f,-0.2f},controls_,true);
    require(seam.left==0&&seam.right==0,"480th fade-out frame is exact silence");
    require(p.activeEffect()==Effect::Saturate,"destination reset at silent seam");
    for(int i=0;i<700;++i) p.processNormalized({0.2f,-0.2f},controls_,true);
    require(p.selectedEffect()==Effect::Saturate,"held button does not repeat");
    p.processNormalized({0,0},controls_,false); p.processNormalized({0,0},controls_,true);
    require(p.selectedEffect()==Effect::Distort,"next fresh edge cycles");
    p.processNormalized({0,0},controls_,false); p.processNormalized({0,0},controls_,true);
    require(p.selectedEffect()==Effect::Fold,"interrupted fade replaces target");
    p.initialise(48000,Effect::Fold); Processor fresh(DevelopmentProfile::HistoricalLpOff);
    for(int i=0;i<2000;++i) {
        const auto a=p.processNormalized({.1f,-.3f},controls_,false);
        const auto b=fresh.processNormalized({.1f,-.3f},controls_,false);
        near(a.left,b.left,0,"reset clears left history"); near(a.right,b.right,0,"reset clears right history");
    }
    auto invalid=controls_; invalid.knobs[0]=std::numeric_limits<float>::quiet_NaN();
    invalid.cvVolts[1]=std::numeric_limits<float>::infinity();
    const auto finite=p.processNormalized({std::numeric_limits<float>::quiet_NaN(),0},invalid,false);
    require(std::isfinite(finite.left)&&std::isfinite(finite.right),"invalid host values cannot poison shared state");
}
}
int main() {
    controlLaw(); adapterParity(); stereoAndDry(); switchingAndReset();
    std::cout << "Shared DSP: " << checks << " checks; 13 models; 44.1/48/96 kHz. Maximum adapter error "
              << maxAdapterError << " V, matrix peak " << maximumPeak << " V.\n";
}
