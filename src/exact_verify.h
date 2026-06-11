#ifndef EXACT_VERIFY_H
#define EXACT_VERIFY_H

#include "types.h"
#include "polygon.h"
#include "utils.h"
#include <vector>

std::vector<ExactSignature> BuildPatternExactSignatures(
    const std::vector<Polygon>& pattern_polygons,
    const BoundingBox& marker,
    bool reverse_pattern);

std::vector<Point> ExactVerifyCandidateWindows(
    const std::vector<ExactCandidate>& candidates,
    const std::vector<Polygon>& pattern_polygons,
    const std::vector<ExactLayoutPolygon>& layout_polygons,
    const ExactLayoutSpatialIndex* layout_spatial_index,
    const BoundingBox& marker,
    bool reverse_pattern,
    bool allow_boundary_connected_extra,
    const EdgeMoveSpec* edge_move_spec,
    int thread_count);

#endif
