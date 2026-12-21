#pragma once

#include "aln_distortion_bank/aln_distortion_core.h"
#include "distort_models.h"

namespace hyperplane {

// The pinned NT bank, with each model's previous leaf retained between samples.
// Its antialiaser otherwise traverses the same previous input's tree again on
// every sample. Keep the original arithmetic, including the small-delta guard,
// and advance all eight models so switching retains the NT's warm histories.
class DistortBank {
  public:
    // First initialization is before StartAudio. Effect resets reuse the copy.
    void initialise(float sampleRate)
    {
        models_ = initialiseDistortModels();
        bank_.initialise(sampleRate);
    }

    float process(float input, float drive, float bias, uint8_t model)
    {
        using namespace aln_distortion;
        const auto selected = clampModelIndex(model);
        if(!bank_.initialised)
        {
            bank_.currentModel = bank_.previousModel = selected;
            bank_.blend = 1.0f;
            bank_.initialised = true;
        }
        else if(selected != bank_.currentModel)
        {
            bank_.previousModel = bank_.currentModel;
            bank_.currentModel = selected;
            bank_.blend = 0.0f;
        }
        bank_.blend = clamp(bank_.blend + bank_.maximumStep, 0.0f, 1.0f);
        const float inputGain = clamp(drive, 0.0f, kMaximumDrive);
        const float wetAmount = clamp(drive, 0.0f, 1.0f);
        const float driven = inputGain * (input + bias);
        float shaped[kDistortionModelCount];
        for(uint8_t i = 0; i < kDistortionModelCount; ++i)
        {
            const float limited = clamp(antialiased(driven, i), -5.0f, 5.0f);
            const float circuit = bank_.states[i].dcBlocker.process(limited);
            shaped[i] = input + wetAmount * (circuit - input);
        }
        return shaped[bank_.previousModel]
            + bank_.blend * (shaped[bank_.currentModel] - shaped[bank_.previousModel]);
    }

  private:
    float antialiased(float input, uint8_t index)
    {
        using namespace aln_distortion;
        const auto& model = models_[index];
        auto& state = bank_.states[index].antialiaser;
        const float current = clamp(input, model.inputMinimum, model.inputMaximum);
        const float previous = clamp(state.previousInput, model.inputMinimum, model.inputMaximum);
        const float delta = current - previous;
        const auto currentLeaf = leafIndex(model, current);
        float raw;
        if(!state.initialised)
        {
            raw = evaluateRawLeaf(model, current, currentLeaf);
            state.initialised = true;
        }
        else
        {
            const auto previousLeaf = previousLeaves_[index];
            if(currentLeaf == previousLeaf || fabsf(delta) <= 1.0e-5f)
                raw = 0.5f * (evaluateRawLeaf(model, current, currentLeaf)
                    + evaluateRawLeaf(model, previous, previousLeaf));
            else
                raw = (evaluateRawAntiderivative(model, current, currentLeaf)
                    - evaluateRawAntiderivative(model, previous, previousLeaf)) / delta;
        }
        state.previousInput = current;
        previousLeaves_[index] = currentLeaf;
        return model.outputGain * raw + model.outputOffset;
    }

    aln_distortion::DistortionBank bank_;
    const aln_distortion::DistortionModelData* models_ = nullptr;
    uint16_t previousLeaves_[aln_distortion::kDistortionModelCount] = {};
};

} // namespace hyperplane
