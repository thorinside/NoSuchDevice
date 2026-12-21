#include "effect_engine.h"

namespace hyperplane {

void EffectEngine::initialise(float sampleRate)
{
    audio_.initialise(sampleRate);
    readiness_ = {};
    readiness_.audioInitialised = true;
    selected_ = active_ = Effect::Fold;
    phase_ = Phase::Muted;
    envelope_ = fadeStart_ = 0.0f;
    fadeSamples_ = static_cast<uint32_t>(0.01f * sampleRate + 0.5f);
    fadePosition_ = 0;
    saveDelaySamples_ = static_cast<uint32_t>(sampleRate + 0.5f);
    saveRemaining_ = 0;
    savePending_ = false;
    mapper_ = ControlMapper{};
    controls_ = ControlInputs{};
}

void EffectEngine::recoverEffect(Effect effect)
{
    if(phase_ != Phase::Muted) return;
    selected_ = active_ = effect;
    readiness_.effectRecovered = true;
}

void EffectEngine::setControls(const ControlInputs& controls)
{
    controls_ = controls;
    readiness_.liveControlsSampled = true;
    if(phase_ != Phase::Muted) parameters_ = mapper_.map(active_, controls_);
}

void EffectEngine::press()
{
    if(phase_ == Phase::Muted) return; // Never bypass startup or replace recovery.
    switch(selected_)
    {
        case Effect::Fold: selected_ = Effect::Saturate; break;
        case Effect::Saturate: selected_ = Effect::Distort; break;
        case Effect::Distort: selected_ = Effect::Fold; break;
    }
    saveRemaining_ = saveDelaySamples_;
    savePending_ = true;
    if(phase_ != Phase::FadeOut)
    {
        fadeStart_ = envelope_;
        fadePosition_ = 0;
        phase_ = Phase::FadeOut;
    }
    // Already fading out: only replace the target, never restart or queue.
}

StereoFrame EffectEngine::process(StereoFrame input)
{
    if(phase_ == Phase::Muted)
    {
        if(!readiness_.ready()) return {0.0f, 0.0f};
        parameters_ = mapper_.map(active_, controls_);
        phase_ = Phase::FadeIn; // Reuse the switching envelope, with fresh history.
    }
    if(saveRemaining_ > 0) --saveRemaining_;
    if(phase_ == Phase::FadeOut)
    {
        envelope_ = fadeStart_ * (1.0f - static_cast<float>(++fadePosition_) / fadeSamples_);
        if(fadePosition_ == fadeSamples_)
        {
            // This frame is silent. No target processing until the first
            // fade-in frame, so every bit of its history is fresh at the seam.
            envelope_ = 0.0f;
            active_ = selected_;
            audio_.reset(active_);
            mapper_ = ControlMapper{};
            parameters_ = mapper_.map(active_, controls_);
            fadePosition_ = 0;
            phase_ = Phase::FadeIn;
            return {0.0f, 0.0f};
        }
    }
    else if(phase_ == Phase::FadeIn)
    {
        envelope_ = static_cast<float>(++fadePosition_) / fadeSamples_;
        if(fadePosition_ == fadeSamples_) phase_ = Phase::Steady;
    }
    const auto wet = audio_.process(active_, parameters_, input);
    return {wet.left * envelope_, wet.right * envelope_};
}

void EffectEngine::serviceSave(SelectionPersistence& persistence)
{
    if(!savePending_ || saveRemaining_ != 0 || phase_ != Phase::Steady) return;
    savePending_ = false; // One request per settled selection burst, not a retry loop.
    Effect saved;
    if(!persistence.readPersistedSelection(saved) || saved != active_)
        persistence.requestSave(active_);
}

} // namespace hyperplane
