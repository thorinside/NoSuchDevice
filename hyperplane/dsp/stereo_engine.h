#pragma once

#include "effect.h"
#include "distort_bank.h"
#include "aln_distortion_bank/aln_distortion_core.h"
#include "aln_fold_wavefolder/aln_fold_core.h"
#include "aln_saturation/aln_saturation_core.h"

namespace hyperplane {

// Upstream UI units, not normalized knob positions. Callers supply normal ranges.
// Level and Memory stay at these defaults in the Patch.init control mapping.
struct Parameters {
    float fold = 100.0f;    // 0..100 percent
    float drive = 100.0f;   // 0..800 percent
    int model = 0;         // Fold: 0..1, Distort: 0..7, Saturate: 0..2
    float bias = 0.0f;      // -100..100 percent (upstream maps to -1..1 V)
    float mix = 100.0f;     // 0..100 percent
    bool lowPass = false;
    float level = 100.0f;   // upstream 0..200 percent; firmware uses 100
    float memory = 50.0f;   // upstream 0..100 percent; firmware uses 50
};

struct StereoFrame {
    float left;
    float right;
};

// Patch SM nominal audio range is +/-5 V; see FIDELITY.md. These are fixed
// voltage conversions, not a signal-dependent gain or NT converter assumption.
constexpr float kInputVoltsPerUnit = 5.0f;
constexpr float kOutputScale = 1.0f / 5.0f;

// Distort's circuit excitation gets 14 dB of input headroom on Patch.init.
// This is a sound adjustment, separate from physical voltage conversion:
// nominal 10 Vpp at the jack drives the models like 2 Vpp at noon.
constexpr float kDistortModelInputScale = 0.2f;

class StereoEngine {
  public:
    // Call before processing; also clears all per-channel processing history.
    void initialise(float sampleRate);

    // Clear only the selected effect on both channels, before its first sample.
    void reset(Effect effect);

    // Voltage-domain seam: pinned NT contribution, before platform output scale.
    StereoFrame processVolts(Effect effect, const Parameters& parameters,
                            StereoFrame input);

    // Daisy normalized audio in/out, including Distort's model-input trim.
    // Exactly one effect runs on each channel.
    StereoFrame process(Effect effect, const Parameters& parameters,
                        StereoFrame input);

  private:
    struct Fold {
        aln_fold::FoldSmoother amount;
        aln_fold::ModelCrossfader model;
        aln_fold::OnePole filter;
        float dcGain = 1.0f, dcPole = 0.0f;
        float previousWet = 0.0f, previousHighPass = 0.0f;
        void initialise(float sampleRate);
        float process(float input, const Parameters& p);
    };
    struct Distort {
        aln_distortion::ControlSmoother drive, bias, mix, level;
        DistortBank bank;
        aln_distortion::OnePole filter;
        aln_distortion::BoundedDcBlocker outputDcBlocker;
        void initialise(float sampleRate);
        float process(float input, const Parameters& p, float modelInputScale = 1.0f);
    };
    struct Saturate {
        aln_saturation::ControlSmoother drive, bias, memory, mix, level;
        aln_saturation::SaturationBank bank;
        aln_saturation::OnePole filter;
        aln_saturation::BoundedDcBlocker outputDcBlocker;
        void initialise(float sampleRate);
        float process(float input, const Parameters& p);
    };
    struct Channel {
        Fold fold;
        Distort distort;
        Saturate saturate;
        float process(Effect effect, float input, const Parameters& p);
    };
    Channel channels_[2];
    float sampleRate_ = 48000.0f;
};

} // namespace hyperplane
