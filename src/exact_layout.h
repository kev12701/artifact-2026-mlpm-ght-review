#ifndef EXACT_LAYOUT_H
#define EXACT_LAYOUT_H

#include <unordered_map>
#include <vector>

#include "gdstk/gdstk.hpp"
#include "types.h"

namespace exact_layout {

BoundingBox PolygonBoundingBox(const gdstk::Polygon& polygon);
bool IsRectangleBox(const gdstk::Polygon& polygon, const BoundingBox& box);
bool IsRectangle(const gdstk::Polygon& polygon);

std::vector<ExactLayoutPolygon> BuildPolygons(
        const std::unordered_map<gdstk::Tag, gdstk::Array<gdstk::Polygon*>>& layout,
        int thread_count);

ExactLayoutSpatialIndex BuildSpatialIndex(
        const std::vector<ExactLayoutPolygon>& layout_polygons);

}  // namespace exact_layout

#endif
