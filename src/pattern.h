#ifndef PATTERN_H
#define PATTERN_H

#include <algorithm>
#include <array>
#include <cstdint>
#include <iostream>
#include <vector>

#include "polygon.h"
#include "utils.h"

static const int MAX_LAYERS = 16;
static const int MAX_GEOMETRY_TRANSFORMS = 8;
static const int MAX_TRANSFORMS = 16;

struct PatternTransformFeatureStats {
    uint16_t transform_id = 0;
    uint64_t extracted_corner_count = 0;
    uint64_t edge_filtered_corner_count = 0;
    uint64_t ght_feature_count = 0;
};

class FeatureIndex {
private:
    struct alignas(16) Entry {
        uint32_t key;
        uint32_t start_idx;
        uint32_t count;
        uint32_t padding;
    };

    struct CompactTable {
        std::vector<Entry> buckets;
        uint32_t mask = 0;
        inline OffsetSpan query(uint32_t key, const PatternOffset* pool_base) const {
            if (mask == 0) return {nullptr, 0};

            uint32_t idx = (key * 0x9E3779B9) & mask;
            const Entry* table_ptr = buckets.data();

            while (true) {
                const Entry& entry = table_ptr[idx];
                
                if (entry.count == 0) {
                    return {nullptr, 0};
                }

                if (entry.key == key) {
                    return { pool_base + entry.start_idx, entry.count };
                }

                idx = (idx + 1) & mask;
            }
        }
    };

    struct TempData {
        uint32_t key;
        PatternOffset offset;
    };

    std::vector<CompactTable> tables;
    std::vector<PatternOffset> offset_pool;
    std::vector<std::vector<TempData>> temp_buffers;
    
public:
    FeatureIndex();
    void AddCorner(const Corner& corner, const Point& anchor, uint16_t feature_id);
    void Build();
    inline OffsetSpan Query(uint8_t layer, uint8_t type, 
                            int16_t len_in, int16_t len_out) const {
        int idx = (layer * 16) + int(type);
        const uint32_t key =  static_cast<uint32_t>((len_in) << 16) | 
                   (static_cast<uint16_t>(len_out));
                             
        return tables[idx].query(key, offset_pool.data());
    }
};

class Pattern {
public:
    void SetMarker(BoundingBox& box);
    void SetEdgeMoveSpec(const EdgeMoveSpec* spec);
    void ExtractPatternCorners(std::vector<Polygon>& polys);
    FeatureIndex ExtractFeatureTable();
    std::vector<Corner> corners;
    std::vector<uint8_t> layerOrder;
    const std::array<bool, MAX_GEOMETRY_TRANSFORMS>& EnabledTransforms() const { return enabledTransforms; }
    const std::vector<PatternTransformFeatureStats>& TransformFeatureStats() const {
        return transformFeatureStats;
    }
private:
    BoundingBox marker;
    Point anchor;
    const EdgeMoveSpec* edgeMoveSpec = nullptr;
    std::vector<Corner> featureTableCorners;
    std::vector<Point> featureTableAnchors;
    std::vector<uint16_t> featureTableFeatureIds;
    std::vector<PatternTransformFeatureStats> transformFeatureStats;
    std::array<bool, MAX_GEOMETRY_TRANSFORMS> enabledTransforms{};
};
#endif // PATTERN_H
