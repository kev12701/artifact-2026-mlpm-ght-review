#ifndef PATTERN_SOURCE_H
#define PATTERN_SOURCE_H

#include <memory>
#include <unordered_map>
#include <vector>

#include "gdstk/gdstk.hpp"
#include "polygon.h"
#include "utils.h"

class PatternSource {
public:
    virtual ~PatternSource() = default;
    virtual std::vector<Polygon> Polygons() const = 0;
};

std::unique_ptr<PatternSource> MakePatternSource(
        const std::unordered_map<gdstk::Tag, gdstk::Array<gdstk::Polygon*>>& pattern,
        const EdgeMoveSpec* edge_move_spec);

#endif
