#pragma once
#include "plugin.hpp"
#include "processor.h"

struct Hyperplane : rack::engine::Module {
    enum Params { AMOUNT, MODEL, BIAS, MIX, MODE, NUM_PARAMS };
    enum Inputs { AMOUNT_CV, MODEL_CV, BIAS_CV, MIX_CV, LEFT_IN, RIGHT_IN, NUM_INPUTS };
    enum Outputs { LEFT_OUT, RIGHT_OUT, NUM_OUTPUTS };
    enum Lights { RED, GREEN, BLUE, NUM_LIGHTS };
    hyperplane::Processor processor{hyperplane::DevelopmentProfile::HistoricalLpOff};
    // Zero means the original native-rate schema, not a saved core clock.
    int coreRate = 0;
    float rate = 0.0f;
    using Frame = rack::dsp::Frame<2>;
    rack::dsp::SampleRateConverter<2> toCore, toHost;
    rack::dsp::RingBuffer<Frame, 64> ready;
    struct Controls { hyperplane::ControlInputs panel; bool pressed; };
    Controls history[2048];
    int cursor = 0;
    bool primed = false;
    int latency = 0;
    bool pendingPress = false;
    void start(float hostRate);
    void onSampleRateChange(const SampleRateChangeEvent& e) override;
    hyperplane::StereoFrame render(hyperplane::StereoFrame in,
                                   const hyperplane::ControlInputs& panel, bool pressed);
    hyperplane::Effect recovered = hyperplane::Effect::Fold;
    Hyperplane();
    void process(const ProcessArgs& args) override;
    json_t* dataToJson() override;
    void dataFromJson(json_t* root) override;
    void onReset(const ResetEvent& e) override;
};
