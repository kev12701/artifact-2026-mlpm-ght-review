#include "layer_task.h"
#include <unordered_set>
#include <algorithm>
#include <array>
#include <cstdlib>
#include <map>
#include <iostream>
#include <iomanip>
#include <unordered_map>
#include <omp.h>
#include "hash.h"
#include "utils.h"
#include "polygon.h"

namespace {

struct SignatureKeySet {
    std::vector<uint32_t> table;
    uint32_t mask = 0;

    void Build(std::vector<uint32_t>& keys) {
        if (keys.empty()) {
            return;
        }
        std::sort(keys.begin(), keys.end());
        keys.erase(std::unique(keys.begin(), keys.end()), keys.end());

        size_t capacity = 16;
        while (capacity < keys.size() * 2) {
            capacity <<= 1;
        }
        table.assign(capacity, 0);
        mask = static_cast<uint32_t>(capacity - 1);
        for (uint32_t key : keys) {
            const uint32_t stored = key + 1;
            uint32_t slot = (key * 0x9E3779B9u) & mask;
            while (table[slot] != 0) {
                slot = (slot + 1) & mask;
            }
            table[slot] = stored;
        }
    }

    bool Contains(uint32_t key) const {
        if (mask == 0) {
            return false;
        }
        const uint32_t stored = key + 1;
        uint32_t slot = (key * 0x9E3779B9u) & mask;
        while (table[slot] != 0) {
            if (table[slot] == stored) {
                return true;
            }
            slot = (slot + 1) & mask;
        }
        return false;
    }
};

using SignatureFilter = std::array<SignatureKeySet, 4096>;

uint32_t LengthPairKey(uint16_t len_in, uint16_t len_out) {
    return (static_cast<uint32_t>(len_in) << 16) | len_out;
}

uint16_t SignatureFilterIndex(uint8_t layer, uint8_t type) {
    return static_cast<uint16_t>((static_cast<uint16_t>(layer) << 4) |
                                 static_cast<uint16_t>(type & 0x0F));
}

bool SignatureRequired(const SignatureFilter& filter,
                       uint8_t layer,
                       uint8_t type,
                       uint16_t len_in,
                       uint16_t len_out) {
    return filter[SignatureFilterIndex(layer, type)].Contains(
            LengthPairKey(len_in, len_out));
}

size_t RuntimePositiveSizeEnvLocal(const char* name, size_t fallback) {
    const char* value = std::getenv(name);
    if (value == nullptr || *value == '\0') {
        return fallback;
    }
    char* end = nullptr;
    const long parsed = std::strtol(value, &end, 10);
    if (end == value || parsed <= 0) {
        return fallback;
    }
    return static_cast<size_t>(parsed);
}

uint8_t Popcount64(uint64_t value) {
    return static_cast<uint8_t>(__builtin_popcountll(value));
}

void AppendMatchingPolygonCorners(const gdstk::Polygon* polygon,
                                  uint8_t layer,
                                  const SignatureFilter& signature_filter,
                                  std::vector<Corner>& out,
                                  ExactLayoutPolygon* exact_polygon = nullptr) {
    if (polygon == nullptr || polygon->point_array.count < 4) {
        return;
    }

    const gdstk::Vec2* ptr = polygon->point_array.items;
    const size_t n = polygon->point_array.count;
    if (n == 4) {
        int32_t min_x = static_cast<int32_t>(ptr[0].x);
        int32_t min_y = static_cast<int32_t>(ptr[0].y);
        int32_t max_x = min_x;
        int32_t max_y = min_y;
        for (size_t j = 1; j < 4; ++j) {
            const int32_t x = static_cast<int32_t>(ptr[j].x);
            const int32_t y = static_cast<int32_t>(ptr[j].y);
            if (x < min_x) min_x = x;
            if (y < min_y) min_y = y;
            if (x > max_x) max_x = x;
            if (y > max_y) max_y = y;
        }
        if (exact_polygon != nullptr) {
            bool has_bottom_left = false;
            bool has_bottom_right = false;
            bool has_top_left = false;
            bool has_top_right = false;
            for (size_t j = 0; j < 4; ++j) {
                const int32_t x = static_cast<int32_t>(ptr[j].x);
                const int32_t y = static_cast<int32_t>(ptr[j].y);
                if (x == min_x && y == min_y) {
                    has_bottom_left = true;
                } else if (x == max_x && y == min_y) {
                    has_bottom_right = true;
                } else if (x == min_x && y == max_y) {
                    has_top_left = true;
                } else if (x == max_x && y == max_y) {
                    has_top_right = true;
                }
            }
            exact_polygon->polygon = polygon;
            exact_polygon->layer = layer;
            exact_polygon->box = {{min_x, min_y}, {max_x, max_y}};
            exact_polygon->is_rectangle =
                    min_x < max_x && min_y < max_y &&
                    has_bottom_left && has_bottom_right &&
                    has_top_left && has_top_right;
        }
        const uint16_t width = static_cast<uint16_t>(max_x - min_x);
        const uint16_t height = static_cast<uint16_t>(max_y - min_y);
        if (SignatureRequired(signature_filter, layer, 0, width, height)) {
            out.push_back({min_x, min_y, width, height, 0, layer, 0});
        }
        return;
    }

    const gdstk::Vec2* p_prev = &ptr[n - 1];
    const gdstk::Vec2* p_curr = &ptr[0];
    int32_t min_x = static_cast<int32_t>(p_curr->x);
    int32_t min_y = static_cast<int32_t>(p_curr->y);
    int32_t max_x = min_x;
    int32_t max_y = min_y;
    int dx_in = static_cast<int>(p_curr->x - p_prev->x);
    int dy_in = static_cast<int>(p_curr->y - p_prev->y);
    uint16_t len_in = static_cast<uint16_t>(std::abs(dx_in + dy_in));
    uint8_t dir_in_code = ((dx_in > 0) << 1) | ((dy_in > 0) & 0x1);

    for (size_t j = 0; j + 1 < n; ++j) {
        const gdstk::Vec2* p_next = &ptr[j + 1];
        const int32_t curr_x = static_cast<int32_t>(p_curr->x);
        const int32_t curr_y = static_cast<int32_t>(p_curr->y);
        if (curr_x < min_x) min_x = curr_x;
        if (curr_y < min_y) min_y = curr_y;
        if (curr_x > max_x) max_x = curr_x;
        if (curr_y > max_y) max_y = curr_y;
        int dx_out = static_cast<int>(p_next->x - p_curr->x);
        int dy_out = static_cast<int>(p_next->y - p_curr->y);
        uint16_t len_out = static_cast<uint16_t>(std::abs(dx_out + dy_out));
        uint8_t dir_out_code = ((dx_out > 0) << 1) | ((dy_out > 0) & 0x1);
        uint8_t type = (dir_in_code << 2) | dir_out_code;

        if (SignatureRequired(signature_filter, layer, type, len_in, len_out)) {
            out.push_back({
                    static_cast<int32_t>(p_curr->x),
                    static_cast<int32_t>(p_curr->y),
                    len_in,
                    len_out,
                    type,
                    layer,
                    0});
        }

        dx_in = dx_out;
        dy_in = dy_out;
        len_in = len_out;
        dir_in_code = dir_out_code;
        p_curr = p_next;
    }

    const gdstk::Vec2* p_next = &ptr[0];
    const int32_t curr_x = static_cast<int32_t>(p_curr->x);
    const int32_t curr_y = static_cast<int32_t>(p_curr->y);
    if (curr_x < min_x) min_x = curr_x;
    if (curr_y < min_y) min_y = curr_y;
    if (curr_x > max_x) max_x = curr_x;
    if (curr_y > max_y) max_y = curr_y;
    int dx_out = static_cast<int>(p_next->x - p_curr->x);
    int dy_out = static_cast<int>(p_next->y - p_curr->y);
    uint16_t len_out = static_cast<uint16_t>(std::abs(dx_out + dy_out));
    uint8_t dir_out_code = ((dx_out > 0) << 1) | ((dy_out > 0) & 0x1);
    uint8_t type = (dir_in_code << 2) | dir_out_code;
    if (SignatureRequired(signature_filter, layer, type, len_in, len_out)) {
        out.push_back({
                static_cast<int32_t>(p_curr->x),
                static_cast<int32_t>(p_curr->y),
                len_in,
                len_out,
                type,
                layer,
                0});
    }
    if (exact_polygon != nullptr) {
        exact_polygon->polygon = polygon;
        exact_polygon->layer = layer;
        exact_polygon->box = {{min_x, min_y}, {max_x, max_y}};
        exact_polygon->is_rectangle = false;
    }
}

uint64_t CountMatchingPolygonCorners(const gdstk::Polygon* polygon,
                                     uint8_t layer,
                                     const SignatureFilter& signature_filter) {
    if (polygon == nullptr || polygon->point_array.count < 4) {
        return 0;
    }

    const gdstk::Vec2* ptr = polygon->point_array.items;
    const size_t n = polygon->point_array.count;
    if (n == 4) {
        int32_t min_x = static_cast<int32_t>(ptr[0].x);
        int32_t min_y = static_cast<int32_t>(ptr[0].y);
        int32_t max_x = min_x;
        int32_t max_y = min_y;
        for (size_t j = 1; j < 4; ++j) {
            const int32_t x = static_cast<int32_t>(ptr[j].x);
            const int32_t y = static_cast<int32_t>(ptr[j].y);
            if (x < min_x) min_x = x;
            if (y < min_y) min_y = y;
            if (x > max_x) max_x = x;
            if (y > max_y) max_y = y;
        }
        const uint16_t width = static_cast<uint16_t>(max_x - min_x);
        const uint16_t height = static_cast<uint16_t>(max_y - min_y);
        return SignatureRequired(signature_filter, layer, 0, width, height) ? 1 : 0;
    }

    uint64_t count = 0;
    const gdstk::Vec2* p_curr = &ptr[0];
    const gdstk::Vec2* p_prev = &ptr[n - 1];
    int dx_in = static_cast<int>(p_curr->x - p_prev->x);
    int dy_in = static_cast<int>(p_curr->y - p_prev->y);
    uint16_t len_in = static_cast<uint16_t>(std::abs(dx_in + dy_in));
    uint8_t dir_in_code = ((dx_in > 0) << 1) | ((dy_in > 0) & 0x1);

    for (size_t j = 0; j + 1 < n; ++j) {
        const gdstk::Vec2* p_next = &ptr[j + 1];
        int dx_out = static_cast<int>(p_next->x - p_curr->x);
        int dy_out = static_cast<int>(p_next->y - p_curr->y);
        uint16_t len_out = static_cast<uint16_t>(std::abs(dx_out + dy_out));
        const uint8_t dir_out_code = ((dx_out > 0) << 1) | ((dy_out > 0) & 0x1);
        const uint8_t type = (dir_in_code << 2) | dir_out_code;

        if (SignatureRequired(signature_filter, layer, type, len_in, len_out)) {
            ++count;
        }

        dx_in = dx_out;
        dy_in = dy_out;
        len_in = len_out;
        dir_in_code = dir_out_code;
        p_curr = p_next;
    }

    const gdstk::Vec2* p_next = &ptr[0];
    int dx_out = static_cast<int>(p_next->x - p_curr->x);
    int dy_out = static_cast<int>(p_next->y - p_curr->y);
    uint16_t len_out = static_cast<uint16_t>(std::abs(dx_out + dy_out));
    const uint8_t dir_out_code = ((dx_out > 0) << 1) | ((dy_out > 0) & 0x1);
    const uint8_t type = (dir_in_code << 2) | dir_out_code;
    if (SignatureRequired(signature_filter, layer, type, len_in, len_out)) {
        ++count;
    }
    return count;
}

SignatureFilter BuildSignatureFilter(const std::vector<Corner>& pattern_corners) {
    std::array<std::vector<uint32_t>, 4096> signature_keys;
    for (const Corner& corner : pattern_corners) {
        signature_keys[SignatureFilterIndex(corner.layer, corner.type)].push_back(
                LengthPairKey(corner.len_in, corner.len_out));
    }
    SignatureFilter signature_filter;
    for (size_t i = 0; i < signature_keys.size(); ++i) {
        signature_filter[i].Build(signature_keys[i]);
    }
    return signature_filter;
}

BoundingBox GdstkPolygonBoundingBox(const gdstk::Polygon& polygon) {
    const gdstk::Vec2* ptr = polygon.point_array.items;
    int32_t min_x = static_cast<int32_t>(ptr[0].x);
    int32_t min_y = static_cast<int32_t>(ptr[0].y);
    int32_t max_x = min_x;
    int32_t max_y = min_y;
    for (uint64_t i = 1; i < polygon.point_array.count; ++i) {
        const int32_t x = static_cast<int32_t>(ptr[i].x);
        const int32_t y = static_cast<int32_t>(ptr[i].y);
        if (x < min_x) min_x = x;
        if (y < min_y) min_y = y;
        if (x > max_x) max_x = x;
        if (y > max_y) max_y = y;
    }
    return {{min_x, min_y}, {max_x, max_y}};
}

bool GdstkPolygonIsRectangleBox(const gdstk::Polygon& polygon,
                                const BoundingBox& box) {
    if (polygon.point_array.count != 4 ||
        box.bottomLeft.x >= box.topRight.x ||
        box.bottomLeft.y >= box.topRight.y) {
        return false;
    }

    const gdstk::Vec2* ptr = polygon.point_array.items;
    bool has_bottom_left = false;
    bool has_bottom_right = false;
    bool has_top_left = false;
    bool has_top_right = false;
    for (uint64_t i = 0; i < 4; ++i) {
        const int32_t x = static_cast<int32_t>(ptr[i].x);
        const int32_t y = static_cast<int32_t>(ptr[i].y);
        if (x == box.bottomLeft.x && y == box.bottomLeft.y) {
            has_bottom_left = true;
        } else if (x == box.topRight.x && y == box.bottomLeft.y) {
            has_bottom_right = true;
        } else if (x == box.bottomLeft.x && y == box.topRight.y) {
            has_top_left = true;
        } else if (x == box.topRight.x && y == box.topRight.y) {
            has_top_right = true;
        } else {
            return false;
        }
    }
    return has_bottom_left && has_bottom_right && has_top_left && has_top_right;
}

ExactLayoutPolygon MakeExactLayoutPolygon(const gdstk::Polygon* polygon,
                                          uint8_t layer) {
    ExactLayoutPolygon exact_polygon;
    exact_polygon.polygon = polygon;
    exact_polygon.layer = layer;
    exact_polygon.box = GdstkPolygonBoundingBox(*polygon);
    exact_polygon.is_rectangle =
            GdstkPolygonIsRectangleBox(*polygon, exact_polygon.box);
    return exact_polygon;
}

}  // namespace

std::vector<uint64_t> CountMatchingLayoutCorners(
        const std::unordered_map<gdstk::Tag, gdstk::Array<gdstk::Polygon*>>& polygon_layers,
        const std::vector<Corner>& pattern_corners,
        int thread_count) {
    const SignatureFilter signature_filter = BuildSignatureFilter(pattern_corners);
    std::vector<uint64_t> counts(MAX_LAYERS, 0);
    const int workers = std::max(thread_count, 1);

    for (const auto& [tag, polygons] : polygon_layers) {
        const uint8_t layer = static_cast<uint8_t>(tag);
        uint64_t layer_count = 0;
        #pragma omp parallel for num_threads(workers) schedule(static, 512) \
                reduction(+:layer_count)
        for (uint64_t i = 0; i < polygons.count; ++i) {
            layer_count += CountMatchingPolygonCorners(
                    polygons[i], layer, signature_filter);
        }
        if (layer >= counts.size()) {
            counts.resize(static_cast<size_t>(layer) + 1, 0);
        }
        counts[layer] = layer_count;
    }

    return counts;
}

std::vector<LayoutLayerCorners> ExtractLayoutCorners(
        const std::unordered_map<gdstk::Tag, gdstk::Array<gdstk::Polygon*>>& polygon_layers,
        const std::vector<Corner>& pattern_corners,
        int thread_count,
        std::vector<ExactLayoutPolygon>* exact_layout_polygons) {
    const SignatureFilter signature_filter = BuildSignatureFilter(pattern_corners);

    std::vector<LayoutLayerCorners> layer_corners;
    layer_corners.reserve(polygon_layers.size());

    for (const auto& [tag, polygons] : polygon_layers) {
        if (polygons.count == 0) {
            layer_corners.emplace_back();
            continue;
        }

        const int workers = std::max(thread_count, 1);
        const uint8_t layer = static_cast<uint8_t>(tag);
        std::vector<std::vector<Corner>> thread_corners(workers);
        std::vector<std::vector<ExactLayoutPolygon>> thread_exact_polygons;
        if (exact_layout_polygons != nullptr) {
            thread_exact_polygons.resize(workers);
        }
        #pragma omp parallel num_threads(workers)
        {
            const int thread_id = omp_get_thread_num();
            std::vector<Corner>& local = thread_corners[thread_id];
            local.reserve(static_cast<size_t>(
                    std::min<uint64_t>(polygons.count / workers + 1024, 1u << 20)));
            std::vector<ExactLayoutPolygon>* local_exact =
                    exact_layout_polygons == nullptr ? nullptr
                                                     : &thread_exact_polygons[thread_id];
            if (local_exact != nullptr) {
                local_exact->reserve(polygons.count / workers + 1024);
            }
            #pragma omp for schedule(static, 256)
            for (uint64_t i = 0; i < polygons.count; ++i) {
                const gdstk::Polygon* polygon = polygons[i];
                ExactLayoutPolygon exact_polygon;
                ExactLayoutPolygon* exact_polygon_ptr =
                        local_exact != nullptr ? &exact_polygon : nullptr;
                AppendMatchingPolygonCorners(
                        polygon, layer, signature_filter, local,
                        exact_polygon_ptr);
                if (local_exact != nullptr && exact_polygon.polygon != nullptr) {
                    local_exact->push_back(exact_polygon);
                }
            }
        }

        size_t total_corners = 0;
        for (const std::vector<Corner>& local : thread_corners) {
            total_corners += local.size();
        }
        std::vector<Corner> corners;
        if (thread_corners.size() == 1) {
            corners = std::move(thread_corners.front());
        } else {
            corners.reserve(total_corners);
            for (std::vector<Corner>& local : thread_corners) {
                corners.insert(corners.end(), local.begin(), local.end());
            }
        }

        LayoutLayerCorners layer_result;
        layer_result.corners = std::move(corners);
        layer_corners.push_back(std::move(layer_result));

        if (exact_layout_polygons != nullptr) {
            size_t total_polygons = 0;
            for (const std::vector<ExactLayoutPolygon>& local : thread_exact_polygons) {
                total_polygons += local.size();
            }
            exact_layout_polygons->reserve(exact_layout_polygons->size() + total_polygons);
            for (std::vector<ExactLayoutPolygon>& local : thread_exact_polygons) {
                exact_layout_polygons->insert(exact_layout_polygons->end(),
                                              local.begin(), local.end());
            }
        }
    }

    return layer_corners;
}

std::unordered_map<uint8_t, PatternLayerStats> BuildPatternLayerStats(
        const std::vector<Corner>& pattern_corners) {
    std::unordered_map<uint8_t, PatternLayerStats> stats_by_layer;

    for (size_t global_index = 0; global_index < pattern_corners.size(); ++global_index) {
        const Corner& corner = pattern_corners[global_index];
        PatternLayerStats& stats = stats_by_layer[corner.layer];
        const uint64_t signature = FeatureSignature(corner);
        const size_t transform_id = corner.reserved;
        if (stats.required_masks.size() <= transform_id) {
            stats.required_masks.resize(transform_id + 1);
        }

        if (stats.feature_count == 0) {
            stats.first_signature = signature;
        } else if (stats.first_signature != signature) {
            stats.single_signature = false;
        }

        stats.required_masks[transform_id].Set(static_cast<uint16_t>(global_index));
        ++stats.feature_count;
    }

    return stats_by_layer;
}

std::vector<LayerTask> BuildLayerTasks(
        std::vector<LayoutLayerCorners>&& layout_corners,
        const std::vector<Corner>& pattern_corners) {
    const auto pattern_stats = BuildPatternLayerStats(pattern_corners);
    std::vector<LayerTask> tasks;
    tasks.reserve(layout_corners.size());

    for (auto& layer_corners : layout_corners) {
        if (layer_corners.corners.empty()) {
            continue;
        }

        const uint8_t layer = layer_corners.corners.front().layer;
        const auto stats_it = pattern_stats.find(layer);
        if (stats_it == pattern_stats.end() || stats_it->second.feature_count == 0) {
            std::cout << "Skipping layout layer " << static_cast<int>(layer)
                      << " because the pattern has no feature on it.\n";
            continue;
        }

        LayerTask task;
        task.layer = layer;
        task.required_masks = stats_it->second.required_masks;
        auto mask_it = std::find_if(task.required_masks.begin(), task.required_masks.end(),
                                    [](const FeatureMask& mask) { return mask.Count() > 0; });
        if (mask_it == task.required_masks.end()) {
            continue;
        }
        task.required_votes = mask_it->Count();
        task.effective_feature_count = task.required_votes;
        task.multi_transform = std::count_if(
                task.required_masks.begin(), task.required_masks.end(),
                [](const FeatureMask& mask) { return mask.Count() > 0; }) > 1;
        task.use_feature_masks = task.multi_transform;
        task.single_pattern_signature = stats_it->second.single_signature;
        task.corners = std::move(layer_corners.corners);
        tasks.push_back(std::move(task));
    }

    std::sort(tasks.begin(), tasks.end(), [](
            const LayerTask& lhs, const LayerTask& rhs) {
        return lhs.corners.size() < rhs.corners.size();
    });

    return tasks;
}

InitialLayerStrategy SelectInitialLayerStrategy(const LayerTask& task) {
    if (task.single_pattern_signature && task.required_votes > 1) {
        return InitialLayerStrategy::RepetitionOptimized;
    }
    return InitialLayerStrategy::StandardVoting;
}

uint64_t InitialLayerScheduleScore(const LayerTask& task) {
    const uint64_t layout_corners = task.corners.size();
    if (task.single_pattern_signature && task.required_votes > 1) {
        return layout_corners;
    }

    const uint64_t vote_multiplier = std::max<uint32_t>(task.required_votes, 1);
    if (layout_corners > std::numeric_limits<uint64_t>::max() / vote_multiplier) {
        return std::numeric_limits<uint64_t>::max();
    }
    return layout_corners * vote_multiplier;
}

std::vector<RepetitionVariant> BuildRepetitionVariants(
        const LayerTask& task,
        const FeatureIndex& feature_table,
        const std::vector<Corner>& pattern_corners) {
    std::map<RepetitionVariantKey, RepetitionVariant> merged_variants;

    for (uint16_t transform_id = 0; transform_id < task.required_masks.size() &&
                                      transform_id < MAX_TRANSFORMS; ++transform_id) {
        const FeatureMask& required_mask = task.required_masks[transform_id];
        if (required_mask.Count() == 0) {
            continue;
        }

        const Corner* sample = nullptr;
        for (size_t feature_id = 0; feature_id < pattern_corners.size(); ++feature_id) {
            if (required_mask.Test(static_cast<uint16_t>(feature_id))) {
                sample = &pattern_corners[feature_id];
                break;
            }
        }
        if (sample == nullptr) {
            continue;
        }

        RepetitionVariant variant;
        variant.transform_id = transform_id;
        variant.required_mask = required_mask;

        const OffsetSpan offsets = feature_table.Query(
                sample->layer, sample->type, sample->len_in, sample->len_out);
        variant.offsets.reserve(required_mask.Count());
        for (const PatternOffset& offset : offsets) {
            if (required_mask.Test(offset.corner_index)) {
                variant.offsets.push_back(offset);
            }
        }

        if (variant.offsets.size() != required_mask.Count()) {
            continue;
        }
        std::sort(variant.offsets.begin(), variant.offsets.end(),
                  [](const PatternOffset& lhs, const PatternOffset& rhs) {
                      return lhs.corner_index < rhs.corner_index;
                  });

        RepetitionVariantKey key;
        key.offsets.reserve(variant.offsets.size());
        for (const PatternOffset& offset : variant.offsets) {
            key.offsets.push_back({offset.dx, offset.dy});
        }

        auto [it, inserted] = merged_variants.emplace(key, variant);
        if (!inserted) {
            it->second.required_mask |= variant.required_mask;
        }
    }

    std::vector<RepetitionVariant> variants;
    variants.reserve(merged_variants.size());
    for (auto& [key, variant] : merged_variants) {
        (void)key;
        variants.push_back(std::move(variant));
    }
    return variants;
}

std::vector<LayerTask> ScheduleLayerTasks(std::vector<LayerTask>&& tasks) {
    if (!Config::getInstance().getTrueCorner() || tasks.size() <= 1) {
        return std::move(tasks);
    }
    const bool any_feature_mask_layer = std::any_of(
            tasks.begin(), tasks.end(),
            [](const LayerTask& task) { return task.use_feature_masks; });
    if (!any_feature_mask_layer) {
        return std::move(tasks);
    }

    std::vector<uint64_t> initial_scores(tasks.size(), 0);
    size_t seed_index = 0;
    uint64_t best_score = std::numeric_limits<uint64_t>::max();
    for (size_t i = 0; i < tasks.size(); ++i) {
        initial_scores[i] = InitialLayerScheduleScore(tasks[i]);
        if (initial_scores[i] < best_score ||
            (initial_scores[i] == best_score &&
             tasks[i].corners.size() < tasks[seed_index].corners.size())) {
            best_score = initial_scores[i];
            seed_index = i;
        }
    }

    std::vector<size_t> order;
    order.reserve(tasks.size());
    order.push_back(seed_index);

    std::vector<size_t> remaining;
    remaining.reserve(tasks.size() - 1);
    for (size_t i = 0; i < tasks.size(); ++i) {
        if (i != seed_index) {
            remaining.push_back(i);
        }
    }
    std::stable_sort(remaining.begin(), remaining.end(),
                     [&](size_t lhs, size_t rhs) {
                         if (!tasks[lhs].use_feature_masks ||
                             !tasks[rhs].use_feature_masks) {
                             return tasks[lhs].corners.size() < tasks[rhs].corners.size();
                         }
                         if (tasks[lhs].effective_feature_count !=
                             tasks[rhs].effective_feature_count) {
                             return tasks[lhs].effective_feature_count >
                                    tasks[rhs].effective_feature_count;
                         }
                         if (initial_scores[lhs] != initial_scores[rhs]) {
                             return initial_scores[lhs] < initial_scores[rhs];
                         }
                         return tasks[lhs].corners.size() < tasks[rhs].corners.size();
                     });
    order.insert(order.end(), remaining.begin(), remaining.end());

    std::cout << "Initial seed layer selected by schedule score: layer "
              << static_cast<int>(tasks[seed_index].layer)
              << ", score " << best_score << ".\n";

    std::vector<LayerTask> scheduled;
    scheduled.reserve(tasks.size());
    for (size_t index : order) {
        scheduled.push_back(std::move(tasks[index]));
    }
    return scheduled;
}

std::vector<VoteOffset> MergeVoteOffsets(const OffsetSpan& offsets) {
    std::map<std::pair<int32_t, int32_t>, VoteOffset> merged;
    for (const PatternOffset& offset : offsets) {
        VoteOffset& vote_offset = merged[{offset.dx, offset.dy}];
        vote_offset.dx = offset.dx;
        vote_offset.dy = offset.dy;
        vote_offset.mask |= FeatureBit(offset.corner_index);
    }

    std::vector<VoteOffset> result;
    result.reserve(merged.size());
    for (auto& [delta, vote_offset] : merged) {
        (void)delta;
        vote_offset.count = vote_offset.mask.Count();
        result.push_back(std::move(vote_offset));
    }
    return result;
}

OffsetBounds ComputeOffsetBounds(const std::vector<VoteOffset>& offsets) {
    OffsetBounds bounds;
    if (offsets.empty()) {
        return bounds;
    }

    bounds.min_dx = bounds.max_dx = offsets.front().dx;
    bounds.min_dy = bounds.max_dy = offsets.front().dy;
    bounds.valid = true;
    for (const VoteOffset& offset : offsets) {
        bounds.min_dx = std::min(bounds.min_dx, offset.dx);
        bounds.max_dx = std::max(bounds.max_dx, offset.dx);
        bounds.min_dy = std::min(bounds.min_dy, offset.dy);
        bounds.max_dy = std::max(bounds.max_dy, offset.dy);
    }
    return bounds;
}

void PrepareVoteOffsetCache(LayerTask& task,
                            const FeatureIndex& feature_table,
                            const std::vector<Corner>& pattern_corners) {
    task.vote_offsets_by_signature.clear();
    task.offset_bounds_by_signature.clear();
    task.vote_offsets_by_signature.reserve(pattern_corners.size());
    task.offset_bounds_by_signature.reserve(pattern_corners.size());

    for (const Corner& corner : pattern_corners) {
        if (corner.layer != task.layer) {
            continue;
        }
        const uint64_t signature = FeatureSignature(corner);
        if (task.vote_offsets_by_signature.find(signature) !=
            task.vote_offsets_by_signature.end()) {
            continue;
        }

        const OffsetSpan offsets = feature_table.Query(
                corner.layer, corner.type, corner.len_in, corner.len_out);
        std::vector<VoteOffset> merged_offsets = MergeVoteOffsets(offsets);
        task.offset_bounds_by_signature.emplace(
                signature, ComputeOffsetBounds(merged_offsets));
        task.vote_offsets_by_signature.emplace(signature, std::move(merged_offsets));
    }
}

SeedGhtPlan BuildSingleLayerSeedGhtPlan(
        const LayerTask& task,
        const FeatureIndex& feature_table,
        const std::vector<Corner>& pattern_corners) {
    SeedGhtPlan best;
    std::unordered_map<uint64_t, size_t> layout_counts;
    layout_counts.reserve(task.corners.size() / 8 + 1);
    for (const Corner& corner : task.corners) {
        ++layout_counts[FeatureSignature(corner)];
    }

    std::unordered_set<uint64_t> seen_pattern_signatures;
    seen_pattern_signatures.reserve(pattern_corners.size());
    uint64_t best_score = std::numeric_limits<uint64_t>::max();
    for (const Corner& corner : pattern_corners) {
        if (corner.layer != task.layer) {
            continue;
        }
        const uint64_t signature = FeatureSignature(corner);
        if (!seen_pattern_signatures.insert(signature).second) {
            continue;
        }

        auto count_it = layout_counts.find(signature);
        if (count_it == layout_counts.end() || count_it->second == 0) {
            continue;
        }
        const OffsetSpan span = feature_table.Query(
                corner.layer, corner.type, corner.len_in, corner.len_out);
        if (span.empty()) {
            continue;
        }

        const uint64_t score = static_cast<uint64_t>(count_it->second) * span.count;
        if (score >= best_score) {
            continue;
        }

        best_score = score;
        best.valid = true;
        best.signature = signature;
        best.layout_seed_count = count_it->second;
        best.offsets.assign(span.begin(), span.end());
    }
    return best;
}

std::vector<TransformSeedPlan> BuildPerTransformSeedPlans(
        const LayerTask& task,
        const std::vector<Corner>& pattern_corners,
        const std::vector<PatternOffset>& offset_by_feature_id,
        const std::vector<uint8_t>& has_offset,
        size_t seeds_per_transform,
        bool use_all_required_features) {
    std::vector<TransformSeedPlan> plans(task.required_masks.size());
    struct CandidateSeed {
        uint64_t score = 0;
        uint32_t length_score = 0;
        uint8_t transform_multiplicity = 1;
        uint64_t signature = 0;
        PatternOffset offset{};
    };

    std::unordered_map<uint64_t, uint64_t> signature_transform_masks;
    signature_transform_masks.reserve(pattern_corners.size());
    for (size_t feature_id = 0; feature_id < pattern_corners.size(); ++feature_id) {
        if (has_offset[feature_id] == 0) {
            continue;
        }
        const Corner& corner = pattern_corners[feature_id];
        if (corner.layer != task.layer ||
            corner.reserved >= task.required_masks.size() ||
            !task.required_masks[corner.reserved].Test(static_cast<uint16_t>(feature_id))) {
            continue;
        }
        if (corner.reserved < 64) {
            signature_transform_masks[FeatureSignature(corner)] |=
                    (uint64_t{1} << corner.reserved);
        }
    }

    std::vector<std::vector<CandidateSeed>> candidates_by_transform(
            task.required_masks.size());
    for (size_t feature_id = 0; feature_id < pattern_corners.size(); ++feature_id) {
        if (has_offset[feature_id] == 0) {
            continue;
        }
        const Corner& corner = pattern_corners[feature_id];
        if (corner.layer != task.layer ||
            corner.reserved >= task.required_masks.size() ||
            !task.required_masks[corner.reserved].Test(static_cast<uint16_t>(feature_id))) {
            continue;
        }

        const uint64_t signature = FeatureSignature(corner);
        uint64_t score = 0;
        for (const Corner& other : pattern_corners) {
            if (other.layer == task.layer &&
                other.reserved == corner.reserved &&
                FeatureSignature(other) == signature) {
                ++score;
            }
        }
        const uint32_t length_score =
                static_cast<uint32_t>(corner.len_in) + corner.len_out;
        uint8_t transform_multiplicity = 1;
        auto mask_it = signature_transform_masks.find(signature);
        if (mask_it != signature_transform_masks.end() && mask_it->second != 0) {
            transform_multiplicity = Popcount64(mask_it->second);
        }
        auto& seeds = candidates_by_transform[corner.reserved];
        if (use_all_required_features) {
            seeds.push_back({score, length_score, transform_multiplicity,
                             signature, offset_by_feature_id[feature_id]});
        } else {
            const bool duplicate_signature = std::any_of(
                    seeds.begin(), seeds.end(),
                    [&](const CandidateSeed& seed) {
                        return seed.signature == signature;
                    });
            if (!duplicate_signature) {
                seeds.push_back({score, length_score, transform_multiplicity,
                                 signature, offset_by_feature_id[feature_id]});
            }
        }
    }
    const size_t max_transform_dup =
            RuntimePositiveSizeEnvLocal("MLPM_SEED_MAX_XFORM_DUP", 0);
    for (size_t transform_id = 0; transform_id < candidates_by_transform.size();
         ++transform_id) {
        auto& seeds = candidates_by_transform[transform_id];
        if (seeds.empty()) {
            continue;
        }
        const size_t requested_seed_count = std::min(seeds_per_transform, seeds.size());
        std::vector<CandidateSeed> filtered_seeds;
        if (!use_all_required_features && max_transform_dup > 0) {
            filtered_seeds.reserve(seeds.size());
            for (const CandidateSeed& seed : seeds) {
                if (seed.transform_multiplicity <= max_transform_dup) {
                    filtered_seeds.push_back(seed);
                }
            }
            if (filtered_seeds.size() >= requested_seed_count) {
                seeds = std::move(filtered_seeds);
            }
        }
        std::sort(seeds.begin(), seeds.end(),
                  [](const CandidateSeed& lhs, const CandidateSeed& rhs) {
                      if (lhs.transform_multiplicity != rhs.transform_multiplicity) {
                          return lhs.transform_multiplicity < rhs.transform_multiplicity;
                      }
                      if (lhs.score != rhs.score) return lhs.score < rhs.score;
                      return lhs.length_score > rhs.length_score;
        });
        TransformSeedPlan& plan = plans[transform_id];
        plan.valid = true;
        const size_t seed_count = std::min(seeds_per_transform, seeds.size());
        plan.seed_offsets.reserve(seed_count);
        plan.signatures.reserve(seed_count);
        plan.transform_multiplicities.reserve(seed_count);
        for (size_t i = 0; i < seed_count; ++i) {
            plan.seed_offsets.push_back(seeds[i].offset);
            plan.signatures.push_back(seeds[i].signature);
            plan.transform_multiplicities.push_back(seeds[i].transform_multiplicity);
        }
    }
    return plans;
}

const std::vector<VoteOffset>& GetVoteOffsets(const LayerTask& task,
                                              const Corner& corner) {
    const uint64_t signature = FeatureSignature(corner);
    auto it = task.vote_offsets_by_signature.find(signature);
    if (it != task.vote_offsets_by_signature.end()) {
        return it->second;
    }

    static const std::vector<VoteOffset> empty_offsets;
    return empty_offsets;
}

const OffsetBounds* GetOffsetBounds(const LayerTask& task,
                                    const Corner& corner) {
    const uint64_t signature = FeatureSignature(corner);
    auto it = task.offset_bounds_by_signature.find(signature);
    if (it == task.offset_bounds_by_signature.end() || !it->second.valid) {
        return nullptr;
    }
    return &it->second;
}




StageStat CaptureStage(const std::string& name, double elapsed_sec) {
    return {
            name,
            elapsed_sec,
            ProcessMemory::CurrentRSSBytes(),
            ProcessMemory::PeakRSSBytes()};
}

void PrintStageSummary(const std::vector<StageStat>& stats,
                       const MatchingTiming& matching_timing,
                       bool exact_enabled,
                       const std::vector<Point>& final_results,
                       size_t ght_potential_anchors) {
    std::cout << "\n================ Summary ================\n";
    std::cout << std::left << std::setw(28) << "Stage"
              << std::right << std::setw(12) << "Time(s)"
              << std::setw(16) << "RSS"
              << std::setw(16) << "PeakRSS" << "\n";
    for (const auto& stat : stats) {
        std::cout << std::left << std::setw(28) << stat.name
                  << std::right << std::setw(12) << std::fixed << std::setprecision(3)
                  << stat.elapsed_sec
                  << std::setw(16) << ProcessMemory::ToMiBString(stat.current_rss)
                  << std::setw(16) << ProcessMemory::ToMiBString(stat.peak_rss)
                  << "\n";
    }
    std::cout << "----------------------------------------\n";
    std::cout << std::left << std::setw(28) << "Table build"
              << std::right << std::setw(12) << std::fixed << std::setprecision(6)
              << matching_timing.BuildSec() << "\n";
    std::cout << std::left << std::setw(28) << "  Layout GHT-corner extract"
              << std::right << std::setw(12) << std::fixed << std::setprecision(6)
              << matching_timing.layout_corner_sec << "\n";
    std::cout << std::left << std::setw(28) << "  Exact grid index"
              << std::right << std::setw(12) << std::fixed << std::setprecision(6)
              << matching_timing.exact_index_sec << "\n";
    std::cout << std::left << std::setw(28) << "Layer task prep"
              << std::right << std::setw(12) << std::fixed << std::setprecision(6)
              << matching_timing.layer_task_sec << "\n";
    std::cout << std::left << std::setw(28) << "Matching setup"
              << std::right << std::setw(12) << std::fixed << std::setprecision(6)
              << matching_timing.setup_sec << "\n";
    std::cout << std::left << std::setw(28) << "GHT voting"
              << std::right << std::setw(12) << std::fixed << std::setprecision(6)
              << matching_timing.ght_sec << "\n";
    std::cout << std::left << std::setw(28) << "Anchor handoff/filter"
              << std::right << std::setw(12) << std::fixed << std::setprecision(6)
              << matching_timing.handoff_sec << "\n";
    std::cout << std::left << std::setw(28) << "Result collection"
              << std::right << std::setw(12) << std::fixed << std::setprecision(6)
              << matching_timing.result_sec << "\n";
    if (exact_enabled) {
        std::cout << std::left << std::setw(28) << "Exact verification"
                  << std::right << std::setw(12) << std::fixed << std::setprecision(6)
                  << matching_timing.exact_sec << "\n";
    } else {
        std::cout << std::left << std::setw(28) << "Exact verification"
                  << std::right << std::setw(12) << "--" << "\n";
    }
    std::cout << std::left << std::setw(28) << "Other matching overhead"
              << std::right << std::setw(12) << std::fixed << std::setprecision(6)
              << matching_timing.overhead_sec << "\n";
    std::cout << std::left << std::setw(28) << "Accounted subtotal"
              << std::right << std::setw(12) << std::fixed << std::setprecision(6)
              << matching_timing.AccountedSubtotal() << "\n";
    std::cout << std::left << std::setw(28) << "Matching total"
              << std::right << std::setw(12) << std::fixed << std::setprecision(6)
              << matching_timing.total_sec << "\n";
    std::cout << "----------------------------------------\n";
    std::cout << "Table metrics: build=" << std::fixed << std::setprecision(6)
              << matching_timing.BuildSec()
              << " voting=" << matching_timing.ght_sec
              << " potential=" << ght_potential_anchors
              << " res=" << final_results.size();
    if (exact_enabled) {
        std::cout << " verify=" << matching_timing.exact_sec;
    } else {
        std::cout << " verify=--";
    }
    std::cout << " total=" << matching_timing.total_sec << "\n";
    std::cout << std::left << std::setw(28) << "GHT potential anchors"
              << std::right << std::setw(12) << ght_potential_anchors << "\n";
    std::cout << std::left << std::setw(28) << "Final points"
              << std::right << std::setw(12) << final_results.size() << "\n";
    std::cout << "=========================================\n";
}
void PrintLayerTasks(const std::vector<LayerTask>& tasks) {
    std::cout << "Matching order:\n";
    for (size_t i = 0; i < tasks.size(); ++i) {
        std::cout << "  order " << i
                  << ": layer " << static_cast<int>(tasks[i].layer)
                  << ", layout corners " << tasks[i].corners.size()
                  << ", required votes " << tasks[i].required_votes
                  << ", effective features " << tasks[i].effective_feature_count
                  << ", transform masks " << std::count_if(
                         tasks[i].required_masks.begin(), tasks[i].required_masks.end(),
                         [](const FeatureMask& mask) { return mask.Count() > 0; })
                  << (tasks[i].single_pattern_signature ? ", single pattern signature" : "")
                  << "\n";
    }
}
