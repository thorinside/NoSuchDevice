#pragma once
#include "effect_engine.h"

namespace hyperplane {
// Explicit provisional choice. There is intentionally no default profile.
enum class DevelopmentProfile { HistoricalLpOff };
class Processor {
  public:
    explicit Processor(DevelopmentProfile profile);
    void initialise(float sampleRate, Effect recovered = Effect::Fold);
    StereoFrame processNormalized(StereoFrame input, const ControlInputs& panel,
                                  bool modeHeld);
    StereoFrame processRackVolts(StereoFrame input, const ControlInputs& panel,
                                 bool modeHeld);
    Effect selectedEffect() const { return engine_.selectedEffect(); }
    Effect activeEffect() const { return engine_.activeEffect(); }
    float envelope() const { return engine_.envelope(); }
    const Parameters& parameters() const { return engine_.parameters(); }
  private:
    DevelopmentProfile profile_;
    EffectEngine engine_;
    ControlInputs smoothed_;
    double controlPhase_ = 0.0;
    double controlStep_ = 1000.0 / 48000.0;
    bool first_ = true, held_ = false;
};
} // namespace hyperplane
