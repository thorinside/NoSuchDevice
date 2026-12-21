#pragma once

#include "controls.h"

namespace hyperplane {

// Scheduler-facing port, independent of the settings store. Methods must be
// nonblocking: read the confirmed persisted selection (false if none), and
// enqueue a save, never perform filesystem I/O here. The effect-memory adapter
// will own storage and completion; requesting a save does not mean it succeeded.
class SelectionPersistence {
  public:
    virtual ~SelectionPersistence() = default;
    virtual bool readPersistedSelection(Effect& selection) const = 0;
    virtual void requestSave(Effect selection) = 0;
};

// Single audio-context owner: controls/presses at block boundaries, processing
// per stereo frame, serviceSave in the same context when an adapter is attached.
class EffectEngine {
  public:
    enum class Phase { Muted, Steady, FadeOut, FadeIn };
    struct Readiness {
        bool audioInitialised = false;
        bool effectRecovered = false;
        bool liveControlsSampled = false;
        bool ready() const
        {
            return audioInitialised && effectRecovered && liveControlsSampled;
        }
    };

    // Begin a new boot after hardware audio configuration; stays silent until
    // recovery (including Fold fallback) and the first live sample arrive.
    void initialise(float sampleRate);
    void recoverEffect(Effect effect); // Startup only, before audio starts.
    void setControls(const ControlInputs& controls);
    void press(); // One already-debounced rising edge, never a held-button poll.
    StereoFrame process(StereoFrame input);
    void serviceSave(SelectionPersistence& persistence);

    Effect selectedEffect() const { return selected_; }
    Effect activeEffect() const { return active_; }
    Phase phase() const { return phase_; }
    const Parameters& parameters() const { return parameters_; } // Shared stereo setting.
    Readiness readiness() const { return readiness_; }
    float envelope() const { return envelope_; } // Gain used for latest output.

  private:
    StereoEngine audio_;
    ControlMapper mapper_;
    ControlInputs controls_;
    Parameters parameters_;
    Effect selected_ = Effect::Fold, active_ = Effect::Fold;
    Readiness readiness_;
    Phase phase_ = Phase::Muted;
    float envelope_ = 0.0f, fadeStart_ = 0.0f;
    uint32_t fadeSamples_ = 480, fadePosition_ = 0;
    uint32_t saveDelaySamples_ = 48000, saveRemaining_ = 0;
    bool savePending_ = false;
};

} // namespace hyperplane
