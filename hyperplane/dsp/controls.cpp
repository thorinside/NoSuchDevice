#include "controls.h"
#include <algorithm>

namespace hyperplane {
float normalizedPosition(float knob, float cvVolts)
{
    return aln_fold::clamp(knob + cvVolts / 10.0f, 0.0f, 1.0f);
}
float drivePercent(float position)
{
    const float x = aln_fold::clamp(position, 0.0f, 1.0f);
    return x <= 0.5f ? 200.0f * x : 100.0f + 1400.0f * (x - 0.5f);
}
Parameters ControlMapper::map(Effect effect, const ControlInputs& in)
{
    const float amount = normalizedPosition(in.knobs[0], in.cvVolts[0]);
    const float selection = normalizedPosition(in.knobs[1], in.cvVolts[1]);
    const int count = effect == Effect::Fold ? 2 : effect == Effect::Saturate ? 3 : 8;
    if(!initialised_ || effect != effect_)
        model_ = std::min(static_cast<int>(selection * count), count - 1);
    else {
        while(model_ < count - 1 && selection >= (model_ + 1.0f) / count + 0.005f) ++model_;
        while(model_ > 0 && selection < static_cast<float>(model_) / count - 0.005f) --model_;
    }
    initialised_ = true;
    effect_ = effect;
    Parameters p;
    if(effect == Effect::Fold) p.fold = 100.0f * amount;
    else {
        p.drive = drivePercent(amount);
        p.bias = 200.0f * normalizedPosition(in.knobs[2], in.cvVolts[2]) - 100.0f;
    }
    p.model = model_;
    p.mix = 100.0f * normalizedPosition(in.knobs[3], in.cvVolts[3]);
    p.lowPass = in.lowPass;
    return p;
}
} // namespace hyperplane
