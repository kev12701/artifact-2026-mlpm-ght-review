#ifndef LAYOUT_EXTRACT_H
#define LAYOUT_EXTRACT_H

#include "types.h"
#include "utils.h"
#include <vector>

std::vector<LayoutLayerCorners> ExtractLayoutCorners(
    const std::unordered_map<gdstk::Tag, gdstk::Array<gdstk::Polygon*>>& layout,
    const std::vector<Corner>& pattern_corners,
    int thread_count,
    std::vector<ExactLayoutPolygon>* exact_layout_polygons = nullptr);

std::vector<ExactToken> PolygonToSlabTokens(const Polygon& polygon,
                                            const BoundingBox& clip_box,
                                            bool reverse);

BoundingBox PolygonBoundingBox(const Polygon& polygon);
bool PolygonIsRectangleBox(const Polygon& polygon, const BoundingBox& box);

#endif

BoundingBox NormalizeBox(BoundingBox box);
BoundingBox IntersectBoxes(const BoundingBox& lhs, const BoundingBox& rhs);
bool BoxHasArea(const BoundingBox& box);
ExactToken BoxToExactToken(const BoundingBox& box,
                           uint8_t layer,
                           const Point& local_anchor);

Point TransformExactPoint(const Point& point, const Point& anchor, uint16_t transform_id);
BoundingBox TransformExactBox(const BoundingBox& box,
                              const Point& anchor,
                              uint16_t transform_id);
