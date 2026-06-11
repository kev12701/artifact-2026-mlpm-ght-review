#ifndef EDGE_MOVE_H
#define EDGE_MOVE_H
#include "pattern.h"

#include "types.h"
#include "utils.h"
#include <vector>

namespace edge_move {

std::vector<ExactTransformFlex> BuildFlexSignatures(
    const EdgeMoveSpec& spec,
    const BoundingBox& marker,
    const std::array<bool, MAX_GEOMETRY_TRANSFORMS>& enabled_transforms);

bool DiffTokensAllowed(
    const std::vector<ExactToken>& diff_tokens,
    const std::vector<ExactTransformFlex>& flex_signatures,
    uint16_t transform_id);

} // namespace edge_move

#endif
