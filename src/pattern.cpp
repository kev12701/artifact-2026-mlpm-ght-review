#include "pattern.h"
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <limits>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>

namespace {

std::string NormalizeOption(std::string value) {
    std::transform(value.begin(), value.end(), value.begin(),
                   [](unsigned char ch) {
                       return static_cast<char>(std::tolower(ch));
                   });
    return value;
}

std::array<bool, MAX_GEOMETRY_TRANSFORMS> BuildEnabledTransforms() {
    Config& config = Config::getInstance();
    std::array<bool, 4> rotations{false, false, false, false};

    const auto& rotation_options = config.getRotation();
    if (rotation_options.empty()) {
        rotations[0] = true;
    } else {
        for (std::string option : rotation_options) {
            option = NormalizeOption(std::move(option));
            if (option == "all") {
                rotations = {true, true, true, true};
            } else if (option == "0" || option == "r0") {
                rotations[0] = true;
            } else if (option == "90" || option == "r90") {
                rotations[1] = true;
            } else if (option == "180" || option == "r180") {
                rotations[2] = true;
            } else if (option == "270" || option == "r270") {
                rotations[3] = true;
            }
        }
    }

    bool mirror_horizontal = false;
    bool mirror_vertical = false;
    for (std::string option : config.getMirror()) {
        option = NormalizeOption(std::move(option));
        if (option == "all" || option == "mirror") {
            mirror_horizontal = true;
            mirror_vertical = true;
        } else if (option == "horizontal" || option == "x") {
            mirror_horizontal = true;
        } else if (option == "vertical" || option == "y") {
            mirror_vertical = true;
        }
    }

    std::array<bool, MAX_GEOMETRY_TRANSFORMS> enabled{false, false, false, false,
                                                      false, false, false, false};
    for (int rotation = 0; rotation < 4; ++rotation) {
        if (!rotations[rotation]) {
            continue;
        }
        enabled[rotation] = true;
        if (mirror_horizontal) {
            enabled[rotation + 4] = true;
        }
        if (mirror_vertical) {
            enabled[((rotation + 2) % 4) + 4] = true;
        }
    }

    if (std::none_of(enabled.begin(), enabled.end(), [](bool value) { return value; })) {
        enabled[0] = true;
    }

    const char* transform_override = std::getenv("MLPM_TRANSFORM");
    if (transform_override != nullptr && *transform_override != '\0') {
        std::string option = NormalizeOption(transform_override);
        std::array<bool, MAX_GEOMETRY_TRANSFORMS> override_enabled{
                false, false, false, false, false, false, false, false};
        if (option == "0" || option == "t0" || option == "r0") {
            override_enabled[0] = true;
        } else if (option == "1" || option == "t1" || option == "r90") {
            override_enabled[1] = true;
        } else if (option == "2" || option == "t2" || option == "r180") {
            override_enabled[2] = true;
        } else if (option == "3" || option == "t3" || option == "r270") {
            override_enabled[3] = true;
        } else if (option == "4" || option == "t4" || option == "mx" ||
                   option == "mx+r0") {
            override_enabled[4] = true;
        } else if (option == "5" || option == "t5" || option == "mx+r90") {
            override_enabled[5] = true;
        } else if (option == "6" || option == "t6" || option == "mx+r180") {
            override_enabled[6] = true;
        } else if (option == "7" || option == "t7" || option == "mx+r270") {
            override_enabled[7] = true;
        }
        if (std::any_of(override_enabled.begin(), override_enabled.end(),
                        [](bool value) { return value; })) {
            enabled = override_enabled;
        }
    }

    return enabled;
}

Point TransformPoint(const Point& point, const Point& anchor, int transform_id) {
    int32_t x = point.x - anchor.x;
    int32_t y = point.y - anchor.y;

    if (transform_id >= 4) {
        y = -y;
    }

    const int rotation = transform_id % 4;
    int32_t tx = x;
    int32_t ty = y;
    switch (rotation) {
        case 1:
            tx = -y;
            ty = x;
            break;
        case 2:
            tx = -x;
            ty = -y;
            break;
        case 3:
            tx = y;
            ty = -x;
            break;
        default:
            break;
    }

    return {anchor.x + tx, anchor.y + ty};
}

std::vector<Polygon> TransformPolygons(const std::vector<Polygon>& polys,
                                       const Point& anchor,
                                       int transform_id) {
    std::vector<Polygon> transformed;
    transformed.reserve(polys.size());
    for (const Polygon& poly : polys) {
        Polygon next;
        next.layerIdx = poly.layerIdx;
        next.points.reserve(poly.points.size());
        for (const Point& point : poly.points) {
            next.points.push_back(TransformPoint(point, anchor, transform_id));
        }
        if (transform_id >= 4) {
            std::reverse(next.points.begin(), next.points.end());
        }
        transformed.push_back(std::move(next));
    }
    return transformed;
}

BoundingBox TransformBox(const BoundingBox& box, const Point& anchor, int transform_id) {
    std::array<Point, 4> points = {
            box.bottomLeft,
            Point{box.bottomLeft.x, box.topRight.y},
            box.topRight,
            Point{box.topRight.x, box.bottomLeft.y}};

    BoundingBox result;
    bool first = true;
    for (const Point& point : points) {
        const Point transformed = TransformPoint(point, anchor, transform_id);
        if (first) {
            result.bottomLeft = transformed;
            result.topRight = transformed;
            first = false;
            continue;
        }
        result.bottomLeft.x = std::min(result.bottomLeft.x, transformed.x);
        result.bottomLeft.y = std::min(result.bottomLeft.y, transformed.y);
        result.topRight.x = std::max(result.topRight.x, transformed.x);
        result.topRight.y = std::max(result.topRight.y, transformed.y);
    }
    return result;
}

bool SamePoint(const Point& lhs, const Point& rhs) {
    return lhs.x == rhs.x && lhs.y == rhs.y;
}

uint64_t CornerFeatureSignature(const Corner& corner) {
    return (static_cast<uint64_t>(corner.layer) << 56) |
           (static_cast<uint64_t>(corner.type) << 48) |
           (static_cast<uint64_t>(corner.len_in) << 24) |
           static_cast<uint64_t>(corner.len_out);
}

std::vector<Point> TransformEdgeMoveExcludedPoints(
        const EdgeMovePolygon& move_polygon,
        const Point& anchor,
        int transform_id) {
    std::vector<Point> points;
    points.reserve(move_polygon.excluded_corner_points.size());
    for (const Point& point : move_polygon.excluded_corner_points) {
        points.push_back(TransformPoint(point, anchor, transform_id));
    }
    return points;
}

struct EdgeMoveGhtFilter {
    std::vector<Point> excluded_points;
};

EdgeMoveGhtFilter BuildTransformedEdgeMoveFilter(
        const EdgeMoveSpec* spec,
        const Point& anchor,
        int transform_id) {
    EdgeMoveGhtFilter filter;
    if (spec == nullptr || !spec->Enabled()) {
        return filter;
    }

    for (const EdgeMovePolygon& move_polygon : spec->polygons) {
        std::vector<Point> transformed =
                TransformEdgeMoveExcludedPoints(move_polygon, anchor, transform_id);
        filter.excluded_points.insert(filter.excluded_points.end(),
                                      transformed.begin(), transformed.end());
    }
    return filter;
}

bool ShouldSkipCorner(const Corner& corner,
                      const std::vector<Point>& excluded_points) {
    const Point point{corner.x, corner.y};
    return std::any_of(excluded_points.begin(), excluded_points.end(),
                       [&](const Point& excluded) {
                           return SamePoint(point, excluded);
                       });
}

}  // namespace

FeatureIndex::FeatureIndex() {
    tables.resize(MAX_LAYERS * 16);
    temp_buffers.resize(MAX_LAYERS * 16);
}

void FeatureIndex::AddCorner(const Corner& corner, const Point& anchor, uint16_t feature_id) {
    int idx = (corner.layer * 16) + corner.type; 
    int32_t dx = corner.x - anchor.x; 
    int32_t dy = corner.y - anchor.y;

    uint32_t key = static_cast<uint32_t>((corner.len_in) << 16) | 
                   (static_cast<uint16_t>(corner.len_out));

    if (idx < temp_buffers.size()) {
        temp_buffers[idx].push_back({key, {dx, dy, feature_id}});
    }
}

void FeatureIndex::Build() {
    size_t total_offsets = 0;
    for (const auto& buf : temp_buffers) {
        total_offsets += buf.size();
    }
    offset_pool.reserve(total_offsets);

    for (size_t i = 0; i < temp_buffers.size(); ++i) {
        auto& buffer = temp_buffers[i];
        if (buffer.empty()) continue;

        std::sort(buffer.begin(), buffer.end(), 
            [](const TempData& a, const TempData& b) {
                return a.key < b.key;
            });

        size_t unique_keys = 0;
        if (!buffer.empty()) {
            unique_keys = 1;
            for (size_t k = 1; k < buffer.size(); ++k) {
                if (buffer[k].key != buffer[k-1].key) unique_keys++;
            }
        }

        size_t capacity = 16;
        while (capacity < unique_keys * 2) capacity *= 2;
        
        auto& table = tables[i];
        table.buckets.assign(capacity, {0, 0, 0, 0});
        table.mask = capacity - 1;

        size_t start = 0;
        while (start < buffer.size()) {

            uint32_t current_key = buffer[start].key;
            uint32_t pool_start_idx = static_cast<uint32_t>(offset_pool.size());

            size_t end = start;
            while (end < buffer.size() && buffer[end].key == current_key) {
                offset_pool.push_back(buffer[end].offset);
                end++;
            }
            
            uint32_t count = static_cast<uint32_t>(end - start);
            uint32_t h = (current_key * 0x9E3779B9) & table.mask;
            
            while (table.buckets[h].count != 0) {
                h = (h + 1) & table.mask;
            }

            table.buckets[h] = {current_key, pool_start_idx, count, 0};
            
            start = end;
        }
       std::vector<TempData>().swap(buffer);
    }
}

void Pattern::ExtractPatternCorners(std::vector<Polygon>& polys) {
    corners.clear();
    featureTableCorners.clear();
    featureTableAnchors.clear();
    featureTableFeatureIds.clear();
    transformFeatureStats.clear();
    enabledTransforms = BuildEnabledTransforms();
    Config& config = Config::getInstance();
    const bool true_corner_enabled = config.getTrueCorner();

    std::vector<Polygon> base_polys = polys;
    if (config.getReverse() == "1") {
        for (auto& polygon : base_polys) {
            std::reverse(polygon.points.begin(), polygon.points.end());
        }
    }

    for (int transform_id = 0; transform_id < MAX_GEOMETRY_TRANSFORMS; ++transform_id) {
        if (!enabledTransforms[transform_id]) {
            continue;
        }

        BoundingBox transformed_marker = TransformBox(marker, anchor, transform_id);
        const BoundingBox* true_corner_box = nullptr;
        if (true_corner_enabled) {
            true_corner_box = &transformed_marker;
        }

        std::vector<Polygon> transformed =
                TransformPolygons(base_polys, anchor, transform_id);
        const EdgeMoveGhtFilter edge_move_filter =
                BuildTransformedEdgeMoveFilter(edgeMoveSpec, anchor, transform_id);

        std::vector<Corner> transform_corners;
        PatternTransformFeatureStats transform_stats;
        transform_stats.transform_id = static_cast<uint16_t>(transform_id);
        for (auto& polygon : transformed) {
            std::vector<Corner> polygon_corners;
            polygon.ExtractCorners(polygon_corners, true_corner_box);
            transform_stats.extracted_corner_count += polygon_corners.size();
            if (edge_move_filter.excluded_points.empty()) {
                transform_corners.insert(transform_corners.end(),
                                         polygon_corners.begin(), polygon_corners.end());
                continue;
            }

            for (const Corner& corner : polygon_corners) {
                if (!ShouldSkipCorner(corner, edge_move_filter.excluded_points)) {
                    transform_corners.push_back(corner);
                }
            }
        }
        transform_stats.edge_filtered_corner_count = transform_corners.size();

        if (true_corner_enabled || edgeMoveSpec != nullptr) {
            std::unordered_map<uint64_t, uint32_t> signature_counts;
            signature_counts.reserve(transform_corners.size() * 2 + 1);
            for (const Corner& corner : transform_corners) {
                ++signature_counts[CornerFeatureSignature(corner)];
            }
            transform_corners.erase(
                    std::remove_if(
                            transform_corners.begin(), transform_corners.end(),
                            [&](const Corner& corner) {
                                const auto it = signature_counts.find(
                                        CornerFeatureSignature(corner));
                                return it != signature_counts.end() && it->second > 1;
                            }),
                    transform_corners.end());
        }
        transform_stats.ght_feature_count = transform_corners.size();
        transformFeatureStats.push_back(transform_stats);

        for (Corner corner : transform_corners) {
            if (corners.size() >= std::numeric_limits<uint16_t>::max()) {
                std::cerr << "Warning: too many pattern features; feature id overflow.\n";
                break;
            }
            corner.reserved = static_cast<uint16_t>(transform_id);
            corners.push_back(corner);
            const uint16_t feature_id = static_cast<uint16_t>(corners.size() - 1);
            featureTableCorners.push_back(corner);
            featureTableAnchors.push_back(transformed_marker.bottomLeft);
            featureTableFeatureIds.push_back(feature_id);
        }
    }
}

void Pattern::SetMarker(BoundingBox& box) {
    marker = box;
    anchor = marker.bottomLeft;
}

void Pattern::SetEdgeMoveSpec(const EdgeMoveSpec* spec) {
    edgeMoveSpec = spec;
}

FeatureIndex Pattern::ExtractFeatureTable() {
    FeatureIndex table;
    for (size_t i = 0; i < featureTableCorners.size(); ++i) {
        if (i >= featureTableAnchors.size() || i >= featureTableFeatureIds.size()) {
            break;
        }
        table.AddCorner(featureTableCorners[i], featureTableAnchors[i], featureTableFeatureIds[i]);
    }
    table.Build(); 
    return table; 
}
