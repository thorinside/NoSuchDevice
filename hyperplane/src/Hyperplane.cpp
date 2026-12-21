#include "Hyperplane.hpp"
Hyperplane::Hyperplane()
{
    toCore.setQuality(8);
    toHost.setQuality(8);
    config(NUM_PARAMS, NUM_INPUTS, NUM_OUTPUTS, NUM_LIGHTS);
    configParam(AMOUNT, 0, 1, 0.5f, "Fold / Drive");
    configParam(MODEL, 0, 1, 0, "Model");
    configParam(BIAS, 0, 1, 0.5f, "Bias (inactive in Fold development profile)");
    configParam(MIX, 0, 1, 1, "Mix", "%", 0, 100);
    configButton(MODE, "Mode: Fold / Saturate / Distort");
    const char* names[] = {"Fold / Drive CV", "Model CV", "Bias CV", "Mix CV", "Left audio", "Right audio"};
    for(int i = 0; i < NUM_INPUTS; ++i) configInput(i, names[i]);
    configOutput(LEFT_OUT, "Left audio");
    configOutput(RIGHT_OUT, "Right audio");
    // No Rack-only bypass route or mono normal: these need a common product law.
}
void Hyperplane::start(float hostRate)
{
    if(rate != 0) recovered = processor.selectedEffect();
    rate = hostRate;
    ready.clear();
    cursor = 0;
    primed = false;
    latency = 0;
    pendingPress = false;
    // Tear down old filter history even when reloading the same patch.
    toCore.setRates(1, 1);
    toHost.setRates(1, 1);
    // Bound both converters' per-call bursts, including FIFO priming.
    if(coreRate && rate != coreRate && rate >= coreRate / 30.f && rate <= coreRate * 30.f) {
        toCore.setRates(rate, coreRate);
        toHost.setRates(coreRate, rate);
        if(toCore.st && toHost.st) {
            latency = speex_resampler_get_input_latency(toCore.st);
            if(latency >= 2048) latency = 0;
            for(int i = 0; i < rate / coreRate; ++i) ready.push(Frame{});
        }
    }
    processor.initialise(latency ? coreRate : rate, recovered);
}
void Hyperplane::onSampleRateChange(const SampleRateChangeEvent& e)
{
    if(rate != e.sampleRate) start(e.sampleRate);
}
hyperplane::StereoFrame Hyperplane::render(hyperplane::StereoFrame in,
                                          const hyperplane::ControlInputs& panel, bool pressed)
{
    if(!latency) return processor.processRackVolts(in, panel, pressed);

    // Align modulation and button edges with the input filter's group delay.
    if(!primed) {
        std::fill_n(history, latency, Controls{panel, false});
        primed = true;
    }
    const Controls controls = history[cursor];
    history[cursor] = {panel, pressed};
    cursor = (cursor + 1) % latency;

    // One host frame can yield zero or several core frames. Keep short button
    // presses until a core tick, and buffer the return converter's bursts.
    pendingPress |= controls.pressed;
    Frame input{{std::isfinite(in.left) ? in.left : 0.f, std::isfinite(in.right) ? in.right : 0.f}};
    Frame core[32], output[32];
    int count = 1, ticks = 32;
    toCore.process(&input, &count, core, &ticks);
    for(int i = 0; i < ticks; ++i) {
        auto y = processor.processRackVolts({core[i].samples[0], core[i].samples[1]},
                                            controls.panel, pendingPress);
        pendingPress = controls.pressed;
        core[i] = Frame{{y.left, y.right}};
    }
    if(ticks) {
        int frames = 32;
        toHost.process(core, &ticks, output, &frames);
        for(int i = 0; i < frames; ++i) ready.push(output[i]);
    }
    if(ready.empty()) return {};
    auto y = ready.shift();
    return {y.samples[0], y.samples[1]};
}
void Hyperplane::process(const ProcessArgs& args)
{
    if(rate != args.sampleRate) start(args.sampleRate);
    hyperplane::ControlInputs panel;
    for(int i = 0; i < 4; ++i) {
        panel.knobs[i] = params[i].getValue();
        panel.cvVolts[i] = inputs[i].getVoltage();
    }
    const auto out = render(
        {inputs[LEFT_IN].getVoltage(), inputs[RIGHT_IN].getVoltage()}, panel,
        params[MODE].getValue() >= 0.5f);
    outputs[LEFT_OUT].setChannels(1);
    outputs[RIGHT_OUT].setChannels(1);
    outputs[LEFT_OUT].setVoltage(out.left);
    outputs[RIGHT_OUT].setVoltage(out.right);
    const auto selected = processor.selectedEffect();
    lights[RED].setBrightness(selected == hyperplane::Effect::Fold ? 0.0f : 1.0f);
    lights[GREEN].setBrightness(selected == hyperplane::Effect::Saturate ? 0.30f : 0.0f);
    lights[BLUE].setBrightness(selected == hyperplane::Effect::Fold ? 1.0f : 0.0f);
}
json_t* Hyperplane::dataToJson()
{
    json_t* root = json_object();
    json_object_set_new(root, "mode", json_integer(static_cast<int>(rate == 0 ? recovered : processor.selectedEffect())));
    json_object_set_new(root, "developmentProfile", json_string("HistoricalLpOff"));
    if(coreRate) json_object_set_new(root, "coreSampleRate", json_integer(coreRate));
    return root;
}
void Hyperplane::dataFromJson(json_t* root)
{
    const auto value = json_object_get(root, "mode");
    const auto index = json_is_integer(value) ? json_integer_value(value) : 0;
    recovered = index >= 0 && index < 3 ? static_cast<hyperplane::Effect>(index) : hyperplane::Effect::Fold;
    // Accept only the three clocks covered by the hardware reference suite.
    const auto saved = json_object_get(root, "coreSampleRate");
    const auto hz = json_is_integer(saved) ? json_integer_value(saved) : 0;
    coreRate = hz == 44100 || hz == 48000 || hz == 96000 ? int(hz) : 0;
    const float hostRate = rate;
    rate = 0;
    if(hostRate) start(hostRate);
}
void Hyperplane::onReset(const ResetEvent& e)
{
    rack::engine::Module::onReset(e);
    recovered = hyperplane::Effect::Fold;
    coreRate = 0;
    const float hostRate = rate;
    rate = 0;
    if(hostRate) start(hostRate);
}
