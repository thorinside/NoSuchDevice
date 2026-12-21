#include "Hyperplane.hpp"
// The host harness needs Rack's registry header rather than our src/plugin.hpp.
// Plugin runtime code does not access this registry.
#include RACK_HOST_REGISTRY_HEADER
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <iostream>
#include <dlfcn.h>
#include <memory>
#include "panel_layout.h"
size_t checks=0;
float maximumError=0;
void require(bool ok,const char* message) {
    ++checks;
    if(!ok) { std::cerr<<"FAIL "<<message<<'\n'; std::exit(1); }
}
int main(int argc,char** argv) {
    rack::Context context;
    context.event=new rack::widget::EventState;
    // Only the host harness constructs Rack internals. Plugin code uses the API.
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
    context.engine=new rack::engine::Engine;
#pragma clang diagnostic pop
    rack::contextSet(&context);
    void* handle=dlopen(argc>1 ? argv[1] : "./plugin.dylib",RTLD_NOW|RTLD_LOCAL);
    if(!handle) { std::cerr<<dlerror()<<'\n'; return 1; }
    auto init=reinterpret_cast<void(*)(rack::Plugin*)>(dlsym(handle,"init"));
    require(init!=nullptr,"built plugin exports init");
    rack::Plugin plugin;
    auto manifest=json_load_file("plugin.json",0,nullptr);
    require(manifest!=nullptr,"manifest loads");
    plugin.fromJson(manifest); init(&plugin);
    plugin.modulesFromJson(json_object_get(manifest,"modules")); json_decref(manifest);
    require(plugin.slug=="NoSuchDevice"&&plugin.models.size()==5,"combined plugin identity");
    // Full Module::fromJson resolves model identity through Rack's host registry.
    // This private harness owns the registry for the duration of the check.
    rack::plugin::plugins.push_back(&plugin);
    auto* model=rack::plugin::getModel("NoSuchDevice","Hyperplane");
    require(model!=nullptr,"Hyperplane registered");
    {
        std::unique_ptr<rack::app::ModuleWidget> widget(model->createModuleWidget(nullptr));
        require(std::fabs(widget->box.size.x-rack::mm2px(rack::Vec(50.8f,0)).x)<.001f,"actual 10HP widget width");
        require(widget->getParams().size()==5&&widget->getInputs().size()==6&&widget->getOutputs().size()==2,"actual D widget topology");
        for(int i=0;i<4;++i) {
            const auto* knob=widget->getParam(i);
            const auto center=knob->box.pos.plus(knob->box.size.div(2));
            const auto point=hyperplane::panel::knobs[i];
            const auto expected=rack::mm2px(rack::Vec(point.x+.15,point.y));
            require(std::fabs(center.x-expected.x)<.001f&&std::fabs(center.y-expected.y)<.001f,"actual knob centers preserve D geometry");
        }
    }
    for(float rate : {44100.0f,48000.0f,96000.0f}) for(int mode=0;mode<3;++mode) {
        std::unique_ptr<rack::engine::Module> owner(model->createModule());
        auto& rack=*owner;
        json_t* state=json_object(); json_object_set_new(state,"mode",json_integer(mode));
        rack.dataFromJson(state); json_decref(state);
        hyperplane::Processor hardware(hyperplane::DevelopmentProfile::HistoricalLpOff);
        hardware.initialise(rate,static_cast<hyperplane::Effect>(mode));
        require(rack.params.size()==5&&rack.inputs.size()==6&&rack.outputs.size()==2,"Revision D topology");
        hyperplane::ControlInputs p; p.knobs[0]=.6f; p.knobs[1]=.7f; p.knobs[2]=.3f; p.knobs[3]=.8f;
        for(int i=0;i<4;++i) rack.params[i].setValue(p.knobs[i]);
        // The Rack engine owns connection bookkeeping. This standalone harness
        // marks the ports connected before exercising the actual DSO entry.
        for(auto& input : rack.inputs) input.channels=1;
        for(auto& output : rack.outputs) output.channels=1;
        rack::engine::Module::ProcessArgs args{}; args.sampleRate=rate; args.sampleTime=1/rate;
        for(int i=0;i<12000;++i) {
            const float l=.5f*std::sin(i*.06f),r=.4f*std::sin(i*.013f);
            if(i==2000) { rack.params[Hyperplane::MIX].setValue(.3f); p.knobs[3]=.3f; }
            if(i==3000) { rack.inputs[Hyperplane::BIAS_CV].setVoltage(3); p.cvVolts[2]=3; }
            const bool press=(i>=5000&&i<5300)||(i==5400);
            rack.params[Hyperplane::MODE].setValue(press?1:0);
            rack.inputs[Hyperplane::LEFT_IN].setVoltage(l*5);
            rack.inputs[Hyperplane::RIGHT_IN].setVoltage(r*5);
            args.frame=i; rack.process(args);
            const auto expected=hardware.processNormalized({l,r},p,press);
            for(int c=0;c<2;++c) {
                const float actual=rack.outputs[c].getVoltage(),target=(c?expected.right:expected.left)*5;
                maximumError=std::max(maximumError,std::fabs(actual-target));
                require(std::isfinite(actual)&&std::fabs(actual-target)<3e-5f,"actual Rack process versus projected hardware input units");
                require(rack.outputs[c].getChannels()==1,"monophonic output per physical jack");
            }
        }
        auto saved=rack.dataToJson();
        require(json_integer_value(json_object_get(saved,"mode"))==static_cast<int>(hardware.selectedEffect()),"patch saves logical mode");
        json_decref(saved);
        rack::engine::Module::ResetEvent e; rack.onReset(e);
        saved=rack.dataToJson();
        require(json_integer_value(json_object_get(saved,"mode"))==0,"reset returns to Fold");
        json_decref(saved);
    }
    // Compare the DSO's streaming path to a whole-block stereo conversion
    // around an independent core. Reuse each module across host-rate changes.
    for(int hz : {44100, 48000, 96000}) {
        std::unique_ptr<rack::engine::Module> m(model->createModule());
        auto state = json_pack("{s:i,s:i,s:s}", "mode", 2, "coreSampleRate", hz,
                               "developmentProfile", "HistoricalLpOff");
        m->dataFromJson(state);
        auto checkState = [&]() {
            auto saved = m->dataToJson();
            require(json_equal(state, saved), "explicit core rate and mode survive restore");
            json_decref(saved);
        };
        checkState();
        for(auto& input : m->inputs) input.channels = 1;
        for(auto& output : m->outputs) output.channels = 1;
        hyperplane::ControlInputs panel{};
        for(int i = 0; i < 4; ++i) panel.knobs[i] = m->params[i].getValue();
        for(int host : {44100, 96000, 48000}) {
            using Frame = rack::dsp::Frame<2>;
            std::vector<Frame> input(host/10), core(hz/10 + 4), expected(host/10 + 16);
            for(size_t i = 0; i < input.size(); ++i)
                input[i] = Frame{{3.f*std::sin(.041f*i), 2.f*std::cos(.082f*i)}};
            rack::dsp::SampleRateConverter<2> up, down;
            up.setQuality(8); down.setQuality(8);
            up.setRates(host, hz); down.setRates(hz, host);
            int n = input.size(), ticks = core.size(), frames = expected.size();
            up.process(input.data(), &n, core.data(), &ticks);
            require(ticks == hz/10, "100 ms produces exact saved-rate frame count");
            hyperplane::Processor reference(hyperplane::DevelopmentProfile::HistoricalLpOff);
            reference.initialise(hz, hyperplane::Effect::Distort);
            for(int i = 0; i < ticks; ++i) {
                auto y = reference.processRackVolts({core[i].samples[0], core[i].samples[1]}, panel, false);
                core[i] = Frame{{y.left, y.right}};
            }
            down.process(core.data(), &ticks, expected.data(), &frames);
            require(frames == host/10, "100 ms returns exact host frame count");
            int delay = host == hz ? 0 : (host + hz - 1)/hz;
            rack::engine::Module::ProcessArgs args{};
            args.sampleRate = host; args.sampleTime = 1.f/host;
            for(int i = 0; i < frames; ++i) {
                for(int c = 0; c < 2; ++c)
                    m->inputs[Hyperplane::LEFT_IN+c].setVoltage(input[i].samples[c]);
                args.frame = i;
                m->process(args);
                for(int c = 0; c < 2; ++c) {
                    float target = i < delay ? 0.f : expected[i-delay].samples[c];
                    require(std::fabs(m->outputs[c].getVoltage()-target) < 3e-5f,
                            "saved core clock drives stereo DSP independently of host");
                }
            }
            checkState();
        }
        for(auto bad : {json_integer(-1), json_integer(0), json_integer(12345),
                        json_integer(4294967296LL+hz), json_real(hz), json_string("96000"),
                        json_true(), json_null()}) {
            m->dataFromJson(state);
            auto invalid = json_pack("{s:o}", "coreSampleRate", bad);
            m->dataFromJson(invalid);
            json_decref(invalid);
            auto saved = m->dataToJson();
            require(!json_object_get(saved, "coreSampleRate"), "invalid rate clears explicit clock");
            json_decref(saved);
            rack::engine::Module::ProcessArgs args{};
            args.sampleRate = 44100; args.sampleTime = 1.f/args.sampleRate;
            hyperplane::Processor native(hyperplane::DevelopmentProfile::HistoricalLpOff);
            native.initialise(args.sampleRate);
            m->inputs[Hyperplane::LEFT_IN].setVoltage(2.f);
            m->inputs[Hyperplane::RIGHT_IN].setVoltage(-1.f);
            for(int i = 0; i < 128; ++i) {
                m->process(args);
                auto y = native.processRackVolts({2.f, -1.f}, panel, false);
                require(std::fabs(m->outputs[0].getVoltage()-y.left) < 3e-5f &&
                        std::fabs(m->outputs[1].getVoltage()-y.right) < 3e-5f,
                        "invalid rate restores native DSP without stale filter history");
            }
        }
        m->dataFromJson(state);
        json_object_del(state, "coreSampleRate");
        m->dataFromJson(state);
        checkState();
        json_object_set_new(state, "coreSampleRate", json_integer(hz));
        m->dataFromJson(state);
        m->onReset({});
        auto saved = m->dataToJson();
        require(!json_object_get(saved, "coreSampleRate"), "reset restores native clock");
        json_decref(saved);
        json_decref(state);
    }
    std::unique_ptr<rack::engine::Module> invalidOwner(model->createModule());
    auto& invalid=*invalidOwner;
    json_t* state=json_object(); json_object_set_new(state,"mode",json_integer(99));
    invalid.dataFromJson(state); json_decref(state);
    state=invalid.dataToJson();
    require(json_integer_value(json_object_get(state,"mode"))==0,"invalid patch mode falls back");
    json_decref(state);
    // Full Rack module JSON, persisted to disk and loaded into a new module.
    // Exercise all modes and controls, plus a changed runtime sample rate.
    for(int mode=0;mode<3;++mode) {
        std::unique_ptr<rack::engine::Module> before(model->createModule()),after(model->createModule());
        state=json_object(); json_object_set_new(state,"mode",json_integer(mode));
        before->dataFromJson(state); json_decref(state);
        const float values[]={.13f,.72f,.38f,.46f};
        for(int i=0;i<4;++i) before->params[i].setValue(values[i]);
        state=before->toJson();
        require(json_dump_file(state,"build/roundtrip-module.json",JSON_INDENT(2))==0,"save full module state to disk");
        json_decref(state); state=json_load_file("build/roundtrip-module.json",0,nullptr);
        require(state!=nullptr,"reload saved full module state from disk");
        after->fromJson(state); json_decref(state);
        for(int i=0;i<4;++i) require(after->params[i].getValue()==values[i],"reload preserves all four controls");
        rack::engine::Module::ProcessArgs args{}; args.sampleRate=48000; args.sampleTime=1/48000.0f;
        for(int frame=0;frame<600;++frame) { args.frame=frame; after->process(args); }
        require(after->lights[Hyperplane::RED].getBrightness()==(mode==0?0.0f:1.0f),"saved mode has steady red component in silence");
        require(after->lights[Hyperplane::GREEN].getBrightness()==(mode==1?.30f:0.0f),"saved mode has steady green component in silence");
        require(after->lights[Hyperplane::BLUE].getBrightness()==(mode==0?1.0f:0.0f),"saved mode has steady blue component in silence");
        state=after->dataToJson();
        require(json_integer_value(json_object_get(state,"mode"))==mode,"reload preserves each logical mode"); json_decref(state);
        args.sampleRate=96000; args.sampleTime=1/96000.0f; after->process(args);
        state=after->dataToJson();
        require(json_integer_value(json_object_get(state,"mode"))==mode,"sample-rate change retains selected mode"); json_decref(state);
    }
    {
        std::unique_ptr<rack::engine::Module> button(model->createModule());
        rack::engine::Module::ProcessArgs args{}; args.sampleRate=48000; args.sampleTime=1/48000.0f;
        button->process(args); // Make startup ready before accepting a press.
        for(int expected : {1,2,0}) {
            button->params[Hyperplane::MODE].setValue(1);
            for(int frame=0;frame<1500;++frame) { args.frame=frame; button->process(args); }
            state=button->dataToJson();
            require(json_integer_value(json_object_get(state,"mode"))==expected,"held Mode cycles once in Fold/Saturate/Distort order");
            json_decref(state);
            button->params[Hyperplane::MODE].setValue(0); button->process(args);
        }
    }
    std::cout<<"Built Rack DSO Module::process and widget factory: "<<checks<<" checks across 3 rates/modes; max adapter error "<<maximumError<<" V.\n";
    rack::plugin::plugins.pop_back();
    // Do not dlclose before plugin/model/module destructors release their code.
}
