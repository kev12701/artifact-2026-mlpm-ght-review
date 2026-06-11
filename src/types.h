#ifndef TYPES_H
#define TYPES_H

#include <algorithm>
#include <array>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

#include "hash.h"
#include "polygon.h"
#include "utils.h"


enum class InitialLayerStrategy {
    StandardVoting,
    RepetitionOptimized,
};

inline const char* StrategyName(InitialLayerStrategy strategy) {
    switch (strategy) {
        case InitialLayerStrategy::StandardVoting:
            return "standard GHT voting";
        case InitialLayerStrategy::RepetitionOptimized:
            return "repetition-optimized GHT voting";
    }
    return "unknown";
}

struct PatternLayerStats {
    uint32_t feature_count = 0;
    uint64_t first_signature = 0;
    bool single_signature = true;
    std::vector<FeatureMask> required_masks;
};

struct VoteOffset {
    int32_t dx = 0;
    int32_t dy = 0;
    uint32_t count = 0;
    FeatureMask mask;
};

struct OffsetBounds {
    int32_t min_dx = 0;
    int32_t max_dx = 0;
    int32_t min_dy = 0;
    int32_t max_dy = 0;
    bool valid = false;
};

struct LayerTask {
    uint8_t layer = 0;
    uint32_t required_votes = 0;
    uint32_t effective_feature_count = 0;
    std::vector<FeatureMask> required_masks;
    std::unordered_map<uint64_t, std::vector<VoteOffset>> vote_offsets_by_signature;
    std::unordered_map<uint64_t, OffsetBounds> offset_bounds_by_signature;
    bool multi_transform = false;
    bool use_feature_masks = false;
    bool single_pattern_signature = false;
    std::vector<Corner> corners;
};

struct LayoutLayerCorners {
    std::vector<Corner> corners;
};

struct RepetitionVariant {
    uint16_t transform_id = 0;
    FeatureMask required_mask;
    std::vector<PatternOffset> offsets;
};

struct RepetitionVariantKey {
    std::vector<std::pair<int32_t, int32_t>> offsets;
    bool operator<(const RepetitionVariantKey& other) const {
        return offsets < other.offsets;
    }
};

struct ExactToken {
    uint8_t layer = 0;
    int32_t x0 = 0;
    int32_t y0 = 0;
    int32_t x1 = 0;
    int32_t y1 = 0;
};

inline bool operator==(const ExactToken& lhs, const ExactToken& rhs) {
    return lhs.layer == rhs.layer &&
           lhs.x0 == rhs.x0 && lhs.y0 == rhs.y0 &&
           lhs.x1 == rhs.x1 && lhs.y1 == rhs.y1;
}
struct ExactSignature {
    uint64_t hash = 1469598103934665603ULL;
    uint64_t count = 0;
    std::vector<ExactToken> tokens;
};

struct ExactCandidate {
    Point anchor;
    uint16_t transform_mask = 0xFFFF;
};

struct ExactCandidateWindow {
    size_t candidate_index = 0;
    uint16_t transform_id = 0;
    BoundingBox box{};
};

struct ExactWindowGroup {
    size_t representative = 0;
    std::vector<size_t> windows;
};

struct SeedGhtPlan {
    bool valid = false;
    uint64_t signature = 0;
    std::vector<PatternOffset> offsets;
    size_t layout_seed_count = 0;
};

struct TransformSeedPlan {
    bool valid = false;
    std::vector<PatternOffset> seed_offsets;
    std::vector<uint64_t> signatures;
    std::vector<uint8_t> transform_multiplicities;
    std::vector<uint16_t> coordinate_bucket_ids;
};

struct ExactTransformFlex {
    std::vector<ExactToken> tokens;
};

struct ExactLayoutPolygon {
    const gdstk::Polygon* polygon = nullptr;
    BoundingBox box{};
    uint8_t layer = 0;
    bool is_rectangle = false;
};

struct ExactLayoutSpatialIndex {
    static constexpr int32_t kCellSize = 4096;
    static constexpr int64_t kMaxCellsPerPolygon = 256;
    int32_t min_x_cell = 0;
    std::vector<std::vector<uint32_t>> polygon_ids_by_x_cell;
    std::unordered_map<int64_t, std::vector<uint32_t>> polygon_ids_by_cell;
    std::vector<uint32_t> large_polygon_ids;
    bool enabled = false;
    bool two_dimensional = false;

    static int32_t Cell(int32_t value) {
        if (value >= 0) {
            return value / kCellSize;
        }
        return -(((-value) + kCellSize - 1) / kCellSize);
    }

    static int64_t Key(int32_t x_cell, int32_t y_cell) {
        return (static_cast<int64_t>(x_cell) << 32) ^
               static_cast<uint32_t>(y_cell);
    }

    void AddPolygonX(uint32_t polygon_id, const BoundingBox& box) {
        if (box.bottomLeft.x >= box.topRight.x ||
            box.bottomLeft.y >= box.topRight.y) {
            return;
        }
        const int32_t min_cell = Cell(box.bottomLeft.x);
        const int32_t max_cell = Cell(box.topRight.x - 1);
        bool inserted = false;
        for (int32_t x_cell = min_cell; x_cell <= max_cell; ++x_cell) {
            const int64_t index = static_cast<int64_t>(x_cell) - min_x_cell;
            if (index < 0 ||
                index >= static_cast<int64_t>(polygon_ids_by_x_cell.size())) {
                continue;
            }
            polygon_ids_by_x_cell[static_cast<size_t>(index)].push_back(polygon_id);
            inserted = true;
        }
        if (inserted) {
            enabled = true;
        }
    }

    void AddPolygon2D(uint32_t polygon_id, const BoundingBox& box) {
        if (box.bottomLeft.x >= box.topRight.x ||
            box.bottomLeft.y >= box.topRight.y) {
            return;
        }
        const int32_t min_x_cell = Cell(box.bottomLeft.x);
        const int32_t max_x_cell = Cell(box.topRight.x - 1);
        const int32_t min_y_cell = Cell(box.bottomLeft.y);
        const int32_t max_y_cell = Cell(box.topRight.y - 1);
        const int64_t cell_count =
                static_cast<int64_t>(max_x_cell - min_x_cell + 1) *
                static_cast<int64_t>(max_y_cell - min_y_cell + 1);
        if (cell_count > kMaxCellsPerPolygon) {
            large_polygon_ids.push_back(polygon_id);
            enabled = true;
            two_dimensional = true;
            return;
        }
        for (int32_t y_cell = min_y_cell; y_cell <= max_y_cell; ++y_cell) {
            for (int32_t x_cell = min_x_cell; x_cell <= max_x_cell; ++x_cell) {
                polygon_ids_by_cell[Key(x_cell, y_cell)].push_back(polygon_id);
            }
        }
        enabled = true;
        two_dimensional = true;
    }

    const std::vector<uint32_t>* XBucket(int32_t x_cell) const {
        const int64_t index = static_cast<int64_t>(x_cell) - min_x_cell;
        if (index < 0 ||
            index >= static_cast<int64_t>(polygon_ids_by_x_cell.size())) {
            return nullptr;
        }
        return &polygon_ids_by_x_cell[static_cast<size_t>(index)];
    }

    const std::vector<uint32_t>* Bucket(int32_t x_cell, int32_t y_cell) const {
        const auto it = polygon_ids_by_cell.find(Key(x_cell, y_cell));
        if (it == polygon_ids_by_cell.end()) {
            return nullptr;
        }
        return &it->second;
    }
};

struct AnchorRangeIndex {
    static constexpr int32_t kCellSize = 4096;
    std::unordered_map<int32_t, std::vector<int32_t>> xs_by_y_cell;
    bool enabled = false;

    void Build(const std::vector<AnchorCandidate>& candidates) {
        xs_by_y_cell.clear();
        if (candidates.empty()) {
            enabled = false;
            return;
        }
        xs_by_y_cell.reserve(candidates.size() / 8 + 1);
        for (const AnchorCandidate& candidate : candidates) {
            xs_by_y_cell[Cell(candidate.p.y)].push_back(candidate.p.x);
        }
        for (auto& [cell, xs] : xs_by_y_cell) {
            (void)cell;
            std::sort(xs.begin(), xs.end());
            xs.erase(std::unique(xs.begin(), xs.end()), xs.end());
        }
        enabled = true;
    }

    bool MayContain(int32_t min_x, int32_t max_x,
                    int32_t min_y, int32_t max_y) const {
        if (!enabled) {
            return true;
        }
        const int32_t first_cell = Cell(min_y);
        const int32_t last_cell = Cell(max_y);
        for (int32_t cell = first_cell; cell <= last_cell; ++cell) {
            auto it = xs_by_y_cell.find(cell);
            if (it == xs_by_y_cell.end()) {
                continue;
            }
            const std::vector<int32_t>& xs = it->second;
            auto lower = std::lower_bound(xs.begin(), xs.end(), min_x);
            if (lower != xs.end() && *lower <= max_x) {
                return true;
            }
        }
        return false;
    }

    static int32_t Cell(int32_t value) {
        if (value >= 0) {
            return value / kCellSize;
        }
        return -(((-value) + kCellSize - 1) / kCellSize);
    }
};

struct ExactWindowIndex {
    static constexpr int32_t kCellSize = 4096;
    std::unordered_map<int64_t, std::vector<uint32_t>> window_ids_by_cell;

    static int32_t Cell(int32_t value) {
        if (value >= 0) {
            return value / kCellSize;
        }
        return -(((-value) + kCellSize - 1) / kCellSize);
    }

    static int64_t Key(int32_t x_cell, int32_t y_cell) {
        return (static_cast<int64_t>(x_cell) << 32) ^
               static_cast<uint32_t>(y_cell);
    }

    void Build(const std::vector<ExactCandidateWindow>& windows) {
        window_ids_by_cell.clear();
        window_ids_by_cell.reserve(windows.size() * 2 + 1);
        for (uint32_t window_id = 0; window_id < windows.size(); ++window_id) {
            const BoundingBox& box = windows[window_id].box;
            const int32_t min_x_cell = Cell(box.bottomLeft.x);
            const int32_t max_x_cell = Cell(box.topRight.x - 1);
            const int32_t min_y_cell = Cell(box.bottomLeft.y);
            const int32_t max_y_cell = Cell(box.topRight.y - 1);
            for (int32_t y_cell = min_y_cell; y_cell <= max_y_cell; ++y_cell) {
                for (int32_t x_cell = min_x_cell; x_cell <= max_x_cell; ++x_cell) {
                    window_ids_by_cell[Key(x_cell, y_cell)].push_back(window_id);
                }
            }
        }
    }
};

struct StageStat {
    std::string name;
    double elapsed_sec = 0.0;
    uint64_t current_rss = 0;
    uint64_t peak_rss = 0;
};

struct MatchingTiming {
    double layout_corner_sec = 0.0;
    double exact_index_sec = 0.0;
    double layer_task_sec = 0.0;
    double setup_sec = 0.0;
    double ght_sec = 0.0;
    double handoff_sec = 0.0;
    double result_sec = 0.0;
    double exact_sec = 0.0;
    double overhead_sec = 0.0;
    double total_sec = 0.0;

    double BuildSec() const {
        return layout_corner_sec + exact_index_sec;
    }

    double AccountedSubtotal() const {
        return BuildSec() + layer_task_sec + setup_sec + ght_sec
               + handoff_sec + result_sec + exact_sec + overhead_sec;
    }
};


constexpr uint32_t kPackedVoteCoordBits = 26;
constexpr uint32_t kPackedVoteLaneBits = 12;
constexpr uint32_t kPackedVoteSeedBits = 9;
constexpr uint64_t kPackedVoteSeedMask = (uint64_t{1} << kPackedVoteSeedBits) - 1;
constexpr uint64_t kPackedVoteCoordMask = (uint64_t{1} << kPackedVoteCoordBits) - 1;
constexpr uint64_t kPackedVoteLaneMask = (uint64_t{1} << kPackedVoteLaneBits) - 1;
constexpr int32_t kPackedVoteCoordBias = int32_t{1} << (kPackedVoteCoordBits - 1);
inline uint64_t FeatureSignature(uint8_t layer,
                                 uint8_t type,
                                 uint16_t len_in,
                                 uint16_t len_out) {
    return (static_cast<uint64_t>(layer) << 56) |
           (static_cast<uint64_t>(type) << 48) |
           (static_cast<uint64_t>(len_in) << 24) |
           static_cast<uint64_t>(len_out);
}

inline uint64_t FeatureSignature(const Corner& corner) {
    return FeatureSignature(corner.layer, corner.type, corner.len_in, corner.len_out);
}
#endif // TYPES_H
