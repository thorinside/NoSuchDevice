#include "stereo_engine.h"

namespace hyperplane {
namespace {
float foldMix(float dry, float wet, float percent)
{
    // Explicit endpoints preserve dry bits (including -0) and small wet tails.
    if(percent == 0.0f) return dry;
    if(percent == 100.0f) return wet;
    return dry + percent * 0.01f * (wet - dry);
}
} // namespace

// Adapted from the pinned ALN NT wrappers (MIT, Neal Sanche).
// Keep operation order aligned with those wrappers, including always advancing
// the optional low-pass filter and the output DC blocker even at bypass.
void StereoEngine::Fold::initialise(float sampleRate)
{
    amount.initialise(sampleRate);
    model.initialise(sampleRate);
    filter.setCutoff(1326.0f, sampleRate);
    // First-order, prewarped 5 Hz high-pass; see FOLD_DC_REMOVAL.md.
    const float k = tanf(3.14159265358979323846f * 5.0f / sampleRate);
    dcGain = 1.0f / (1.0f + k);
    dcPole = (1.0f - k) / (1.0f + k);
}

float StereoEngine::Fold::process(float dry, const Parameters& p)
{
    const float fold = amount.process(p.fold * 0.01f);
    const uint8_t selected = p.model == 0
        ? aln_fold::kBuchla259Model : aln_fold::kSixteenFoldModel;
    float wet = model.process(aln_fold::clamp(dry, -5.0f, 5.0f), fold, selected);
    const float filtered = filter.process(wet);
    if(p.lowPass) wet = filtered;
    const float highPass = dcGain * (wet - previousWet) + dcPole * previousHighPass;
    previousWet = wet;
    previousHighPass = highPass;
    return foldMix(dry, highPass, p.mix);
}

void StereoEngine::Distort::initialise(float sampleRate)
{
    drive.initialise(sampleRate);
    bias.initialise(sampleRate);
    mix.initialise(sampleRate);
    level.initialise(sampleRate);
    bank.initialise(sampleRate);
    filter.setCutoff(6000.0f, sampleRate);
    outputDcBlocker.initialise(sampleRate);
}

float StereoEngine::Distort::process(float dry, const Parameters& p, float modelInputScale)
{
    const uint8_t circuit = static_cast<uint8_t>(aln_distortion::clamp(
        static_cast<float>(p.model), 0.0f,
        static_cast<float>(aln_distortion::kDistortionModelCount - 1u)));
    const float smoothedDrive = drive.process(p.drive * 0.01f);
    const float smoothedBias = bias.process(p.bias * 0.01f);
    const float smoothedMix = mix.process(p.mix * 0.01f);
    const float smoothedLevel = level.process(p.level * 0.01f);
    const float input = aln_distortion::clamp(dry, -5.0f, 5.0f);
    const float modelInput = input * modelInputScale;
    float wet = bank.process(modelInput, smoothedDrive, smoothedBias, circuit);
    // Below unity Drive, the upstream bank blends its input with the circuit.
    // Restore that dry contribution so the trim affects only model excitation;
    // zero Drive remains unity and both Drive and Mix keep their original law.
    wet += (1.0f - aln_distortion::clamp(smoothedDrive, 0.0f, 1.0f))
        * (input - modelInput);
    const float filtered = filter.process(wet);
    if(p.lowPass) wet = filtered;
    const float mixed = dry + smoothedMix * (wet - dry);
    const float limited = aln_distortion::clamp(smoothedLevel * mixed, -5.0f, 5.0f);
    const float dcBlocked = outputDcBlocker.process(limited, 5.0f);
    const float dcRemovalAmount = aln_distortion::clamp(
        4.0f * smoothedMix * smoothedDrive, 0.0f, 1.0f);
    return limited + dcRemovalAmount * (dcBlocked - limited);
}

void StereoEngine::Saturate::initialise(float sampleRate)
{
    drive.initialise(sampleRate);
    bias.initialise(sampleRate);
    memory.initialise(sampleRate);
    mix.initialise(sampleRate);
    level.initialise(sampleRate);
    bank.initialise(sampleRate);
    filter.setCutoff(6000.0f, sampleRate);
    outputDcBlocker.initialise(sampleRate);
}

float StereoEngine::Saturate::process(float dry, const Parameters& p)
{
    const uint8_t stage = static_cast<uint8_t>(aln_saturation::clamp(
        static_cast<float>(p.model), 0.0f,
        static_cast<float>(aln_saturation::kStageCount - 1u)));
    const float smoothedDrive = drive.process(p.drive * 0.01f);
    const float smoothedBias = bias.process(p.bias * 0.01f);
    const float smoothedMemory = memory.process(p.memory * 0.01f);
    const float smoothedMix = mix.process(p.mix * 0.01f);
    const float smoothedLevel = level.process(p.level * 0.01f);
    float wet = bank.process(aln_saturation::clamp(dry, -5.0f, 5.0f),
                             smoothedDrive, smoothedBias, smoothedMemory, stage);
    const float filtered = filter.process(wet);
    if(p.lowPass) wet = filtered;
    const float mixed = dry + smoothedMix * (wet - dry);
    const float limited = aln_saturation::clamp(smoothedLevel * mixed, -5.0f, 5.0f);
    const float dcBlocked = outputDcBlocker.process(limited, 5.0f);
    const float dcRemovalAmount = aln_saturation::clamp(
        4.0f * smoothedMix * smoothedDrive, 0.0f, 1.0f);
    return limited + dcRemovalAmount * (dcBlocked - limited);
}

float StereoEngine::Channel::process(Effect effect, float input, const Parameters& p)
{
    switch(effect)
    {
        case Effect::Fold: return fold.process(input, p);
        case Effect::Saturate: return saturate.process(input, p);
        case Effect::Distort: return distort.process(input, p);
    }
    return 0.0f;
}

void StereoEngine::initialise(float sampleRate)
{
    sampleRate_ = sampleRate;
    reset(Effect::Fold);
    reset(Effect::Saturate);
    reset(Effect::Distort);
}

void StereoEngine::reset(Effect effect)
{
    for(auto& channel : channels_)
        switch(effect)
        {
            case Effect::Fold:
                channel.fold = Fold{};
                channel.fold.initialise(sampleRate_);
                break;
            case Effect::Saturate:
                channel.saturate = Saturate{};
                channel.saturate.initialise(sampleRate_);
                break;
            case Effect::Distort:
                channel.distort = Distort{};
                channel.distort.initialise(sampleRate_);
                break;
        }
}

StereoFrame StereoEngine::processVolts(Effect effect, const Parameters& p,
                                      StereoFrame input)
{
    return {channels_[0].process(effect, input.left, p),
            channels_[1].process(effect, input.right, p)};
}

StereoFrame StereoEngine::process(Effect effect, const Parameters& p,
                                 StereoFrame input)
{
    const StereoFrame inputVolts = {input.left * kInputVoltsPerUnit,
                                    input.right * kInputVoltsPerUnit};
    if(effect == Effect::Fold)
    {
        // Scale only wet: dry never takes a lossy voltage-domain round trip.
        Parameters wetParameters = p;
        wetParameters.mix = 100.0f;
        const auto wet = processVolts(effect, wetParameters, inputVolts);
        return {foldMix(input.left, wet.left * kOutputScale, p.mix),
                foldMix(input.right, wet.right * kOutputScale, p.mix)};
    }
    if(effect == Effect::Distort)
    {
        return {channels_[0].distort.process(inputVolts.left, p, kDistortModelInputScale) * kOutputScale,
                channels_[1].distort.process(inputVolts.right, p, kDistortModelInputScale) * kOutputScale};
    }
    const auto volts = processVolts(effect, p, inputVolts);
    return {volts.left * kOutputScale, volts.right * kOutputScale};
}

} // namespace hyperplane
