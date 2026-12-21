#include "distort_models.h"
#include <cstddef>
#include <cstring>

namespace hyperplane {
#if defined(__arm__)
namespace {
using namespace aln_distortion;
template<typename T, size_t N> constexpr size_t count(const T (&)[N]) { return N; }
constexpr size_t kNodes = count(kModel0Nodes) + count(kModel1Nodes)
    + count(kModel2Nodes) + count(kModel3Nodes) + count(kModel4Nodes)
    + count(kModel5Nodes) + count(kModel6Nodes) + count(kModel7Nodes);
constexpr size_t kLeaves = count(kModel0Leaves) + count(kModel1Leaves)
    + count(kModel2Leaves) + count(kModel3Leaves) + count(kModel4Leaves)
    + count(kModel5Leaves) + count(kModel6Leaves) + count(kModel7Leaves);
static_assert(kDistortionModelCount == 8, "Review RAM layout for changed model banks");
struct ModelStorage {
    DistortionModelData models[kDistortionModelCount];
    DTreeNode nodes[kNodes];
    AffineLeaf leaves[kLeaves];
};
static_assert(sizeof(ModelStorage) < 65536, "Leave at least half of DTCM for the stack");
bool prepared = false; // Ordinary, startup-cleared BSS, unlike the NOLOAD tables.
} // namespace

// Named for the linker-map placement check. NOLOAD means every used byte must
// be initialized explicitly, including descriptors and their rebased pointers.
extern "C" {
__attribute__((section(".dtcmram_bss"), aligned(4)))
ModelStorage hyperplane_distort_models;
}

const aln_distortion::DistortionModelData* initialiseDistortModels()
{
    auto& storage = hyperplane_distort_models;
    if(!prepared)
    {
        size_t node = 0, leaf = 0;
        for(unsigned i = 0; i < kDistortionModelCount; ++i)
        {
            const auto& source = kDistortionModels[i];
            std::memcpy(storage.nodes + node, source.nodes,
                        source.nodeCount * sizeof(DTreeNode));
            std::memcpy(storage.leaves + leaf, source.leaves,
                        source.leafCount * sizeof(AffineLeaf));
            std::memcpy(&storage.models[i], &source, sizeof(source));
            storage.models[i].nodes = storage.nodes + node;
            storage.models[i].leaves = storage.leaves + leaf;
            node += source.nodeCount;
            leaf += source.leafCount;
        }
        prepared = true;
    }
    return storage.models;
}
#else
// Rack can create separate instances concurrently. The desktop model tables
// already have static read-only storage: copying them adds shared writes without
// the embedded target's QSPI/DTCM benefit. No lock enters effect resets or audio.
const aln_distortion::DistortionModelData* initialiseDistortModels()
{
    return aln_distortion::kDistortionModels;
}
#endif
} // namespace hyperplane
