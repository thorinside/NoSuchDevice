#pragma once
#include "stereo_engine.h"

namespace hyperplane {
struct ControlInputs {
    float knobs[4] = {};
    float cvVolts[4] = {};
    bool lowPass = false; // Internal historical seam; never a Revision D control.
};
float normalizedPosition(float knob, float cvVolts);
float drivePercent(float position);
class ControlMapper {
  public:
    Parameters map(Effect effect, const ControlInputs& inputs);
  private:
    bool initialised_ = false;
    Effect effect_ = Effect::Fold;
    int model_ = 0;
};
} // namespace hyperplane
