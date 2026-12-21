#pragma once

#include "aln_distortion_bank/generated/aln_distortion_models.h"

namespace hyperplane {

// ARM hardware copies once to DTCM before audio starts. Desktop hosts use the
// immutable source tables directly, avoiding shared initialization writes.
const aln_distortion::DistortionModelData* initialiseDistortModels();

} // namespace hyperplane
