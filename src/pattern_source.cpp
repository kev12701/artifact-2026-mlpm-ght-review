#include "pattern_source.h"

#include <cstdint>

namespace {

class GdsPatternSource final : public PatternSource {
public:
    explicit GdsPatternSource(
            const std::unordered_map<gdstk::Tag, gdstk::Array<gdstk::Polygon*>>& pattern)
        : pattern_(pattern) {}

    std::vector<Polygon> Polygons() const override {
        std::vector<Polygon> result;
        for (const auto& [tag, polygons] : pattern_) {
            for (uint64_t i = 0; i < polygons.count; ++i) {
                Polygon polygon;
                polygon.layerIdx = static_cast<uint8_t>(tag);
                polygon.points.reserve(polygons[i]->point_array.count);
                for (uint64_t j = 0; j < polygons[i]->point_array.count; ++j) {
                    polygon.points.push_back({
                            static_cast<int>(polygons[i]->point_array[j].x),
                            static_cast<int>(polygons[i]->point_array[j].y)});
                }
                result.push_back(std::move(polygon));
            }
        }
        return result;
    }

private:
    const std::unordered_map<gdstk::Tag, gdstk::Array<gdstk::Polygon*>>& pattern_;
};

class EdgeMovePatternSource final : public PatternSource {
public:
    explicit EdgeMovePatternSource(const EdgeMoveSpec& spec) : spec_(spec) {}

    std::vector<Polygon> Polygons() const override {
        std::vector<Polygon> result;
        result.reserve(spec_.pattern_polygons.size());
        for (const auto& points : spec_.pattern_polygons) {
            Polygon polygon;
            polygon.layerIdx = 0;
            polygon.points = points;
            result.push_back(std::move(polygon));
        }
        return result;
    }

private:
    const EdgeMoveSpec& spec_;
};

}  // namespace

std::unique_ptr<PatternSource> MakePatternSource(
        const std::unordered_map<gdstk::Tag, gdstk::Array<gdstk::Polygon*>>& pattern,
        const EdgeMoveSpec* edge_move_spec) {
    if (edge_move_spec != nullptr && edge_move_spec->Enabled()) {
        return std::make_unique<EdgeMovePatternSource>(*edge_move_spec);
    }
    return std::make_unique<GdsPatternSource>(pattern);
}
