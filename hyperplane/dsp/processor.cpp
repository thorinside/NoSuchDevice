#include "processor.h"
#include <cmath>

namespace hyperplane {
namespace {
float finiteClamp(float value, float lo, float hi)
{
    return std::isfinite(value) ? aln_fold::clamp(value, lo, hi) : 0.0f;
}
float smooth(float value, float target, float quantum)
{
    return std::fabs(target - value) <= 0.5f * quantum
        ? target : value + 0.2f * (target - value);
}
}
Processor::Processor(DevelopmentProfile profile) : profile_(profile) { initialise(48000.0f); }
void Processor::initialise(float rate, Effect recovered)
{
    engine_.initialise(rate);
    engine_.recoverEffect(recovered);
    controlStep_ = 1000.0 / rate;
    controlPhase_ = 0.0;
    first_ = true;
    held_ = false;
    smoothed_ = {};
}
StereoFrame Processor::processNormalized(StereoFrame input, const ControlInputs& panel,
                                         bool modeHeld)
{
    if(first_ || controlPhase_ >= 1.0 - 1.0e-10) {
        if(!first_) controlPhase_ -= 1.0;
        for(int i = 0; i < 4; ++i) {
            const float knob = finiteClamp(panel.knobs[i], 0.0f, 1.0f);
            const float cv = finiteClamp(panel.cvVolts[i], -5.0f, 5.0f);
            smoothed_.knobs[i] = first_ ? knob : smooth(smoothed_.knobs[i], knob, 1.0f/32768.0f);
            smoothed_.cvVolts[i] = first_ ? cv : smooth(smoothed_.cvVolts[i], cv, 10.0f/65536.0f);
        }
        switch(profile_) {
            case DevelopmentProfile::HistoricalLpOff: smoothed_.lowPass = false; break;
        }
        engine_.setControls(smoothed_);
        first_ = false;
    }
    controlPhase_ += controlStep_;
    // Mouse/API edges are already clean. Physical button debouncing belongs to
    // its GPIO adapter, before this shared held-state edge detector.
    if(modeHeld && !held_) engine_.press();
    held_ = modeHeld;
    input.left = std::isfinite(input.left) ? input.left : 0.0f;
    input.right = std::isfinite(input.right) ? input.right : 0.0f;
    return engine_.process(input);
}
StereoFrame Processor::processRackVolts(StereoFrame in, const ControlInputs& controls,
                                        bool modeHeld)
{
    const auto out = processNormalized({in.left / 5.0f, in.right / 5.0f}, controls, modeHeld);
    return {out.left * 5.0f, out.right * 5.0f};
}
} // namespace hyperplane
