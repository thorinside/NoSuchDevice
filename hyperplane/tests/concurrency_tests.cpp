#include "processor.h"
#include <array>
#include <atomic>
#include <cmath>
#include <cstdlib>
#include <iostream>
#include <thread>
#include <vector>
using namespace hyperplane;
constexpr int models=13, frames=600, workers=32;
using Outputs=std::array<std::array<StereoFrame,frames>,models>;
void render(Outputs& output) {
    int index=0;
    for(int e=0;e<3;++e) {
        const int count=e==0?2:e==1?3:8;
        for(int m=0;m<count;++m,++index) {
            Processor processor(DevelopmentProfile::HistoricalLpOff);
            processor.initialise(48000,static_cast<Effect>(e));
            ControlInputs panel;
            panel.knobs[0]=.65f; panel.knobs[1]=(m+.5f)/count;
            panel.knobs[2]=.35f; panel.knobs[3]=.8f;
            for(int i=0;i<frames;++i)
                output[index][i]=processor.processNormalized({.6f*std::sin(i*.06f),.3f*std::cos(i*.17f)},panel,false);
        }
    }
}
int main() {
    Outputs reference;
    std::array<Outputs,workers> actual;
    std::atomic<int> ready{0}; std::atomic<bool> start{false};
    std::vector<std::thread> threads;
    for(int w=0;w<workers;++w) threads.emplace_back([&,w] {
        ++ready;
        while(!start.load()) std::this_thread::yield();
        render(actual[w]);
    });
    while(ready.load()!=workers) std::this_thread::yield();
    start=true;
    for(auto& t:threads) t.join();
    // Render the serial reference only after the concurrent cold start, so a
    // shared initializer cannot be silently pre-warmed by the reference run.
    render(reference);
    for(const auto& result:actual) for(int m=0;m<models;++m) for(int i=0;i<frames;++i) {
        if(result[m][i].left!=reference[m][i].left || result[m][i].right!=reference[m][i].right) {
            std::cerr<<"FAIL: concurrent construction changed independent stereo output\n"; return 1;
        }
    }
    std::cout<<"Concurrent host construction: 32 workers, all 13 choices, 499200 channel comparisons exactly match serial output.\n";
}
