#ifndef STREAMING_GHT_H
#define STREAMING_GHT_H

#include <cstddef>
#include <cstdint>
#include <vector>

#include "hash.h"
#include "pattern.h"
#include "types.h"

std::vector<AnchorCandidate> RunSingleLayerSeedGht(
        const LayerTask& task,
        const FeatureIndex& feature_table,
        const std::vector<Corner>& pattern_corners,
        bool full_verify_required,
        bool edge_move_enabled,
        int thread_count);

#endif
