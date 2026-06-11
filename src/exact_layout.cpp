#include "exact_layout.h"

#include <algorithm>
#include <cstdint>

#include <omp.h>

namespace exact_layout {
namespace {

ExactLayoutPolygon MakePolygon(const gdstk::Polygon* polygon, uint8_t layer) {
    ExactLayoutPolygon exact_polygon;
    exact_polygon.polygon = polygon;
    exact_polygon.layer = layer;
    exact_polygon.box = PolygonBoundingBox(*polygon);
    exact_polygon.is_rectangle = IsRectangleBox(*polygon, exact_polygon.box);
    return exact_polygon;
}

}  // namespace

BoundingBox PolygonBoundingBox(const gdstk::Polygon& polygon) {
    BoundingBox box{};
    bool first = true;
    for (uint64_t i = 0; i < polygon.point_array.count; ++i) {
        const int32_t x = static_cast<int32_t>(polygon.point_array[i].x);
        const int32_t y = static_cast<int32_t>(polygon.point_array[i].y);
        if (first) {
            box.bottomLeft = {x, y};
            box.topRight = {x, y};
            first = false;
        } else {
            box.bottomLeft.x = std::min(box.bottomLeft.x, x);
            box.bottomLeft.y = std::min(box.bottomLeft.y, y);
            box.topRight.x = std::max(box.topRight.x, x);
            box.topRight.y = std::max(box.topRight.y, y);
        }
    }
    return box;
}

bool IsRectangleBox(const gdstk::Polygon& polygon, const BoundingBox& box) {
    if (polygon.point_array.count != 4 ||
        box.bottomLeft.x >= box.topRight.x ||
        box.bottomLeft.y >= box.topRight.y) {
        return false;
    }

    bool has_bottom_left = false;
    bool has_bottom_right = false;
    bool has_top_left = false;
    bool has_top_right = false;
    for (uint64_t i = 0; i < polygon.point_array.count; ++i) {
        const int32_t x = static_cast<int32_t>(polygon.point_array[i].x);
        const int32_t y = static_cast<int32_t>(polygon.point_array[i].y);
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

bool IsRectangle(const gdstk::Polygon& polygon) {
    return IsRectangleBox(polygon, PolygonBoundingBox(polygon));
}

std::vector<ExactLayoutPolygon> BuildPolygons(
        const std::unordered_map<gdstk::Tag, gdstk::Array<gdstk::Polygon*>>& layout,
        int thread_count) {
    struct LayerRange {
        gdstk::Tag tag = 0;
        const gdstk::Array<gdstk::Polygon*>* polygons = nullptr;
        size_t offset = 0;
    };

    size_t polygon_count = 0;
    std::vector<LayerRange> ranges;
    ranges.reserve(layout.size());
    for (const auto& [tag, polygons] : layout) {
        ranges.push_back({tag, &polygons, polygon_count});
        polygon_count += polygons.count;
    }

    const int workers = std::max(thread_count, 1);
    std::vector<ExactLayoutPolygon> result(polygon_count);
    for (const LayerRange& range : ranges) {
        const uint8_t layer = static_cast<uint8_t>(range.tag);
        const gdstk::Array<gdstk::Polygon*>& polygons = *range.polygons;
        #pragma omp parallel for num_threads(workers) schedule(static, 512)
        for (uint64_t i = 0; i < polygons.count; ++i) {
            const gdstk::Polygon* polygon = polygons[i];
            if (polygon == nullptr || polygon->point_array.count == 0) {
                continue;
            }
            result[range.offset + i] = MakePolygon(polygon, layer);
        }
    }

    result.erase(std::remove_if(result.begin(), result.end(),
                                [](const ExactLayoutPolygon& polygon) {
                                    return polygon.polygon == nullptr;
                                }),
                 result.end());
    return result;
}

ExactLayoutSpatialIndex BuildSpatialIndex(
        const std::vector<ExactLayoutPolygon>& layout_polygons) {
    ExactLayoutSpatialIndex index;
    if (layout_polygons.empty()) {
        return index;
    }

    bool first = true;
    int32_t min_x_cell = 0;
    int32_t max_x_cell = 0;
    for (const ExactLayoutPolygon& polygon : layout_polygons) {
        const BoundingBox& box = polygon.box;
        if (box.bottomLeft.x >= box.topRight.x ||
            box.bottomLeft.y >= box.topRight.y) {
            continue;
        }
        const int32_t poly_min_x_cell =
                ExactLayoutSpatialIndex::Cell(box.bottomLeft.x);
        const int32_t poly_max_x_cell =
                ExactLayoutSpatialIndex::Cell(box.topRight.x - 1);
        if (first) {
            min_x_cell = poly_min_x_cell;
            max_x_cell = poly_max_x_cell;
            first = false;
        } else {
            min_x_cell = std::min(min_x_cell, poly_min_x_cell);
            max_x_cell = std::max(max_x_cell, poly_max_x_cell);
        }
    }
    if (first || min_x_cell > max_x_cell) {
        return index;
    }

    index.min_x_cell = min_x_cell;
    index.polygon_ids_by_x_cell.resize(
            static_cast<size_t>(max_x_cell - min_x_cell + 1));
    for (uint32_t polygon_id = 0; polygon_id < layout_polygons.size(); ++polygon_id) {
        index.AddPolygonX(polygon_id, layout_polygons[polygon_id].box);
    }
    return index;
}

}  // namespace exact_layout
