#include <algorithm>
#include <array>
#include <cstdint>
#include <cmath>
#include <cstdlib>
#include <iomanip>
#include <iostream>
#include <limits>
#include <map>
#include <sstream>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include <omp.h>

#include "hash.h"
#include "output.h"
#include "pattern.h"
#include "utils.h"
#include "types.h"
#include "exact_verify.h"
#include "candidate.h"
#include "exact_layout.h"
#include "layout_extract.h"
#include "layer_task.h"
#include "pattern_source.h"
#include "streaming_ght.h"

namespace {

constexpr int kThreadNum = 1;

int RuntimeThreadCount() {
    const char* value = std::getenv("MLPM_THREADS");
    if (value == nullptr || *value == '\0') {
        return kThreadNum;
    }
    char* end = nullptr;
    const long parsed = std::strtol(value, &end, 10);
    if (end == value || parsed <= 0) {
        return kThreadNum;
    }
    return static_cast<int>(std::min<long>(parsed, 64));
}


bool RuntimeBoolEnv(const char* name, bool fallback) {
    const char* value = std::getenv(name);
    if (value == nullptr || *value == '\0') {
        return fallback;
    }
    std::string text(value);
    std::transform(text.begin(), text.end(), text.begin(),
                   [](unsigned char ch) {
                       return static_cast<char>(std::tolower(ch));
                   });
    if (text == "1" || text == "true" || text == "on" || text == "yes") {
        return true;
    }
    if (text == "0" || text == "false" || text == "off" || text == "no") {
        return false;
    }
    return fallback;
}

struct PolygonLayerSummary {
    uint8_t layer = 0;
    uint64_t polygon_count = 0;
    uint64_t vertex_count = 0;
    uint64_t rectangle_count = 0;
    uint64_t compact_corner_count = 0;
    uint64_t extracted_corner_count = 0;
    bool extracted_corner_count_available = false;
};

bool IsGdstkRectanglePolygon(const gdstk::Polygon& polygon) {
    return exact_layout::IsRectangle(polygon);
}

uint64_t CompactCornerCountForGdstkPolygon(const gdstk::Polygon& polygon) {
    if (polygon.point_array.count == 0) {
        return 0;
    }
    return IsGdstkRectanglePolygon(polygon) ? 1 : polygon.point_array.count;
}

uint64_t CompactCornerCountForPatternPolygon(const Polygon& polygon) {
    if (polygon.points.empty()) {
        return 0;
    }
    return PolygonIsRectangleBox(polygon, PolygonBoundingBox(polygon))
                   ? 1
                   : polygon.points.size();
}

std::map<uint8_t, PolygonLayerSummary> BuildLayoutLayerSummaries(
        const std::unordered_map<gdstk::Tag, gdstk::Array<gdstk::Polygon*>>& layout) {
    std::map<uint8_t, PolygonLayerSummary> summaries;
    for (const auto& [tag, polygons] : layout) {
        const uint8_t layer = static_cast<uint8_t>(tag);
        PolygonLayerSummary& summary = summaries[layer];
        summary.layer = layer;
        for (uint64_t i = 0; i < polygons.count; ++i) {
            const gdstk::Polygon* polygon = polygons[i];
            if (polygon == nullptr || polygon->point_array.count == 0) {
                continue;
            }
            ++summary.polygon_count;
            summary.vertex_count += polygon->point_array.count;
            if (IsGdstkRectanglePolygon(*polygon)) {
                ++summary.rectangle_count;
            }
            summary.compact_corner_count += CompactCornerCountForGdstkPolygon(*polygon);
        }
    }
    return summaries;
}

std::map<uint8_t, PolygonLayerSummary> BuildPatternLayerSummaries(
        const std::vector<Polygon>& pattern_polygons) {
    std::map<uint8_t, PolygonLayerSummary> summaries;
    for (const Polygon& polygon : pattern_polygons) {
        PolygonLayerSummary& summary = summaries[polygon.layerIdx];
        summary.layer = polygon.layerIdx;
        if (polygon.points.empty()) {
            continue;
        }
        ++summary.polygon_count;
        summary.vertex_count += polygon.points.size();
        if (PolygonIsRectangleBox(polygon, PolygonBoundingBox(polygon))) {
            ++summary.rectangle_count;
        }
        summary.compact_corner_count += CompactCornerCountForPatternPolygon(polygon);
    }
    return summaries;
}

void UpdateExtractedCornerSummaries(
        const std::vector<LayoutLayerCorners>& layout_corners,
        std::map<uint8_t, PolygonLayerSummary>& summaries) {
    for (auto& [layer, summary] : summaries) {
        (void)layer;
        summary.extracted_corner_count = 0;
        summary.extracted_corner_count_available = true;
    }
    for (const LayoutLayerCorners& layer_corners : layout_corners) {
        if (layer_corners.corners.empty()) {
            continue;
        }
        const uint8_t layer = layer_corners.corners.front().layer;
        PolygonLayerSummary& summary = summaries[layer];
        summary.layer = layer;
        summary.extracted_corner_count = layer_corners.corners.size();
        summary.extracted_corner_count_available = true;
    }
}

std::string PercentString(uint64_t numerator, uint64_t denominator) {
    std::ostringstream oss;
    oss << std::fixed << std::setprecision(2);
    if (denominator == 0) {
        oss << "0.00%";
    } else {
        oss << (100.0 * static_cast<double>(numerator) /
                static_cast<double>(denominator)) << "%";
    }
    return oss.str();
}

std::string AverageString(uint64_t numerator, uint64_t denominator) {
    std::ostringstream oss;
    oss << std::fixed << std::setprecision(2);
    if (denominator == 0) {
        oss << "0.00";
    } else {
        oss << (static_cast<double>(numerator) /
                static_cast<double>(denominator));
    }
    return oss.str();
}

std::string LayerLabel(uint8_t layer,
                       const std::vector<std::string>& configured_layers) {
    const size_t index = static_cast<size_t>(layer);
    if (index >= configured_layers.size()) {
        return std::to_string(static_cast<int>(layer));
    }
    return std::to_string(static_cast<int>(layer)) + "(" +
           configured_layers[index] + ")";
}

std::string TransformLabel(uint16_t transform_id) {
    switch (transform_id) {
        case 0: return "T0/R0";
        case 1: return "T1/R90";
        case 2: return "T2/R180";
        case 3: return "T3/R270";
        case 4: return "T4/MX+R0";
        case 5: return "T5/MX+R90";
        case 6: return "T6/MX+R180";
        case 7: return "T7/MX+R270";
        default: return "T" + std::to_string(transform_id);
    }
}

void PrintPolygonLayerTable(
        const std::string& title,
        const std::map<uint8_t, PolygonLayerSummary>& summaries,
        bool include_extracted_corners,
        const std::string& compact_corner_header = "CompactCorners",
        const std::vector<std::string>& configured_layers = {}) {
    std::cout << "\n" << title << "\n";
    std::cout << std::left
              << std::setw(14) << "Layer"
              << std::right
              << std::setw(14) << "#Polygons"
              << std::setw(14) << "#Vertices"
              << std::setw(12) << "Avg V/P"
              << std::setw(14) << "Rect Ratio"
              << std::setw(18) << compact_corner_header;
    if (include_extracted_corners) {
        std::cout << std::setw(18) << "#ExtractedCorners";
    }
    std::cout << "\n";
    for (const auto& [layer, summary] : summaries) {
        std::cout << std::left
                  << std::setw(14) << LayerLabel(layer, configured_layers)
                  << std::right
                  << std::setw(14) << summary.polygon_count
                  << std::setw(14) << summary.vertex_count
                  << std::setw(12) << AverageString(
                         summary.vertex_count, summary.polygon_count)
                  << std::setw(14) << PercentString(
                         summary.rectangle_count, summary.polygon_count)
                  << std::setw(18) << summary.compact_corner_count;
        if (include_extracted_corners) {
            if (summary.extracted_corner_count_available) {
                std::cout << std::setw(18) << summary.extracted_corner_count;
            } else {
                std::cout << std::setw(18) << "N/A";
            }
        }
        std::cout << "\n";
    }

    PolygonLayerSummary total;
    for (const auto& [layer, summary] : summaries) {
        (void)layer;
        total.polygon_count += summary.polygon_count;
        total.vertex_count += summary.vertex_count;
        total.rectangle_count += summary.rectangle_count;
        total.compact_corner_count += summary.compact_corner_count;
        total.extracted_corner_count += summary.extracted_corner_count;
        total.extracted_corner_count_available =
                total.extracted_corner_count_available ||
                summary.extracted_corner_count_available;
    }
    std::cout << std::left
              << std::setw(14) << "Total"
              << std::right
              << std::setw(14) << total.polygon_count
              << std::setw(14) << total.vertex_count
              << std::setw(12) << AverageString(
                     total.vertex_count, total.polygon_count)
              << std::setw(14) << PercentString(
                     total.rectangle_count, total.polygon_count)
              << std::setw(18) << total.compact_corner_count;
    if (include_extracted_corners) {
        if (total.extracted_corner_count_available) {
            std::cout << std::setw(18) << total.extracted_corner_count;
        } else {
            std::cout << std::setw(18) << "N/A";
        }
    }
    std::cout << "\n";
}

void PrintPatternGhtFeatureStats(const Pattern& pattern) {
    const std::vector<std::string>& configured_layers =
            Config::getInstance().getPatternLayers();
    std::map<uint8_t, uint64_t> features_by_layer;
    for (const Corner& corner : pattern.corners) {
        ++features_by_layer[corner.layer];
    }

    std::cout << "\nPattern GHT feature statistics\n";
    std::cout << "  Total GHT features after transform/filtering: "
              << pattern.corners.size() << "\n";
    std::cout << std::left << std::setw(14) << "Layer"
              << std::right << std::setw(18) << "GHTFeatures" << "\n";
    for (const auto& [layer, count] : features_by_layer) {
        std::cout << std::left
                  << std::setw(14) << LayerLabel(layer, configured_layers)
                  << std::right << std::setw(18) << count << "\n";
    }

    std::cout << "\nPattern transform feature filtering\n";
    std::cout << std::left
              << std::setw(14) << "Transform"
              << std::right
              << std::setw(18) << "PatternCorners"
              << std::setw(20) << "AfterFuzzyFilter"
              << std::setw(18) << "GHTFeatures"
              << "\n";
    for (const PatternTransformFeatureStats& stats :
         pattern.TransformFeatureStats()) {
        std::cout << std::left
                  << std::setw(14) << TransformLabel(stats.transform_id)
                  << std::right
                  << std::setw(18) << stats.extracted_corner_count
                  << std::setw(20) << stats.edge_filtered_corner_count
                  << std::setw(18) << stats.ght_feature_count
                  << "\n";
    }
    std::cout << "  Note: PatternCorners are counted after enabled transforms"
              << " and true-corner clipping; AfterFuzzyFilter removes"
              << " edge-move-excluded corners; GHTFeatures are the actual"
              << " features inserted into the feature table.\n";
}

void PrintMatchingConfiguration(int thread_count,
                                bool true_corner_enabled,
                                bool exact_match_enabled,
                                bool edge_move_enabled,
                                bool run_exact_verification) {
    const Config& config = Config::getInstance();
    std::cout << "\nMatching configuration\n";
    std::cout << "  Threads: " << thread_count << "\n";
    std::cout << "  true_corner: " << (true_corner_enabled ? "on" : "off")
              << ", exact_match: " << (exact_match_enabled ? "on" : "off")
              << ", edge_move: " << (edge_move_enabled ? "on" : "off")
              << ", exact verification: " << (run_exact_verification ? "on" : "off")
              << "\n";
    std::cout << "  Pattern cell: " << config.getPatternCell()
              << ", layout cell: " << config.getTargetCell() << "\n";
    std::cout << "  Pattern layers:";
    for (const std::string& layer : config.getPatternLayers()) {
        std::cout << " " << layer;
    }
    std::cout << "\n  Target layers:";
    for (const std::string& layer : config.getTargetLayers()) {
        std::cout << " " << layer;
    }
    std::cout << "\n";
}

void VoteFilteredLayer(const LayerTask& task,
                       const FeatureIndex& feature_table,
                       DirectHash& candidate_filter,
                       const AnchorRangeIndex* anchor_range_index,
                       int thread_count);

void VoteInitialLayerStandard(
        const LayerTask& task,
        const FeatureIndex& feature_table,
        HashAccumulator& accumulator,
        int thread_count) {
    uint64_t hash_updates = 0;
    uint64_t logical_votes = 0;
    #pragma omp parallel for num_threads(thread_count) schedule(dynamic, 1000) \
            reduction(+:hash_updates, logical_votes)
    for (size_t i = 0; i < task.corners.size(); ++i) {
        const Corner& corner = task.corners[i];
        const std::vector<VoteOffset>& vote_offsets =
                GetVoteOffsets(task, corner);
        for (const VoteOffset& offset : vote_offsets) {
            accumulator.vote(corner.x - offset.dx, corner.y - offset.dy,
                             offset.mask);
            ++hash_updates;
            logical_votes += offset.count;
        }
    }

    std::cout << "Initial standard voting emitted " << hash_updates
              << " hash updates (" << logical_votes << " logical votes).\n";
}

void VoteInitialLayerRepetitionOptimized(
        LayerTask& task,
        const FeatureIndex& feature_table,
        const std::vector<Corner>& pattern_corners,
        HashAccumulator& accumulator,
        int thread_count) {
    const std::vector<RepetitionVariant> variants =
            BuildRepetitionVariants(task, feature_table, pattern_corners);
    if (variants.empty()) {
        std::cout << "Initial repetition-optimized backend found no usable variants.\n";
        return;
    }

    const uint16_t seed_feature_id = variants.front().offsets.front().corner_index;
    if (seed_feature_id >= pattern_corners.size()) {
        std::cout << "Initial repetition-optimized backend found an invalid seed.\n";
        return;
    }
    const uint64_t seed_signature = FeatureSignature(pattern_corners[seed_feature_id]);

    std::vector<Corner> matching_corners;
    matching_corners.reserve(task.corners.size());
    std::unordered_set<uint64_t> coordinate_set;
    coordinate_set.reserve(task.corners.size() * 2 + 1);
    for (const Corner& corner : task.corners) {
        if (FeatureSignature(corner) != seed_signature) {
            continue;
        }
        matching_corners.push_back(corner);
        coordinate_set.insert(HashAccumulator::encode(corner.x, corner.y));
    }

    uint64_t checked_anchors = 0;
    uint64_t accepted_anchors = 0;

    #pragma omp parallel for num_threads(thread_count) schedule(dynamic, 5000) \
            reduction(+:checked_anchors, accepted_anchors)
    for (size_t i = 0; i < matching_corners.size(); ++i) {
        const Corner& corner = matching_corners[i];
        for (const RepetitionVariant& variant : variants) {
            const PatternOffset& anchor_offset = variant.offsets.front();
            const int32_t anchor_x = corner.x - anchor_offset.dx;
            const int32_t anchor_y = corner.y - anchor_offset.dy;
            ++checked_anchors;

            bool all_exist = true;
            for (size_t k = 1; k < variant.offsets.size(); ++k) {
                const PatternOffset& sibling_offset = variant.offsets[k];
                const uint64_t key = HashAccumulator::encode(
                        anchor_x + sibling_offset.dx,
                        anchor_y + sibling_offset.dy);
                if (coordinate_set.find(key) == coordinate_set.end()) {
                    all_exist = false;
                    break;
                }
            }

            if (all_exist) {
                accumulator.vote(anchor_x, anchor_y, variant.required_mask);
                ++accepted_anchors;
            }
        }
    }

    std::cout << "Initial repetition-optimized backend used " << variants.size()
              << " feature variants, checked " << checked_anchors
              << " anchors and accepted " << accepted_anchors << ".\n";
}

void VoteInitialLayer(
        LayerTask& task,
        const FeatureIndex& feature_table,
        const std::vector<Corner>& pattern_corners,
        HashAccumulator& accumulator,
        int thread_count,
        InitialLayerStrategy strategy) {
    std::cout << "Initial layer backend: " << StrategyName(strategy) << "\n";

    if (strategy == InitialLayerStrategy::RepetitionOptimized) {
        VoteInitialLayerRepetitionOptimized(
                task, feature_table, pattern_corners, accumulator, thread_count);
    } else {
        VoteInitialLayerStandard(task, feature_table, accumulator, thread_count);
    }
}

std::vector<Point> CollectAccumulatorMatches(HashAccumulator& accumulator,
                                             uint32_t required_votes) {
    std::vector<Point> results;
    accumulator.collect_matches(required_votes, [&](int x, int y) {
        results.push_back({x, y});
    });
    return results;
}

std::vector<Point> CollectAccumulatorMatches(HashAccumulator& accumulator,
                                             const FeatureMask& required_mask) {
    std::vector<Point> results;
    accumulator.collect_matches(required_mask, [&](int x, int y) {
        results.push_back({x, y});
    });
    return results;
}

std::vector<Point> CollectAccumulatorMatches(HashAccumulator& accumulator,
                                             const std::vector<FeatureMask>& required_masks) {
    std::vector<Point> results;
    accumulator.collect_matches(required_masks, [&](int x, int y) {
        results.push_back({x, y});
    });
    return results;
}

std::vector<AnchorCandidate> CollectAccumulatorCandidates(
        HashAccumulator& accumulator,
        const std::vector<FeatureMask>& required_masks) {
    std::vector<AnchorCandidate> results;
    accumulator.collect_match_candidates(required_masks, [&](Point p, uint16_t transform_mask) {
        results.push_back({p, transform_mask});
    });
    return results;
}

std::vector<AnchorCandidate> CollectAccumulatorCandidates(
        HashAccumulator& accumulator,
        const std::vector<FeatureMask>& required_masks,
        uint16_t allowed_transforms) {
    std::vector<AnchorCandidate> results;
    accumulator.collect_match_candidates(
            required_masks, allowed_transforms,
            [&](Point p, uint16_t transform_mask) {
                results.push_back({p, transform_mask});
            });
    return results;
}

void VoteFilteredLayer(
        const LayerTask& task,
        const FeatureIndex& feature_table,
        DirectHash& candidate_filter,
        const AnchorRangeIndex* anchor_range_index,
        int thread_count) {
    uint64_t hash_checks = 0;
    uint64_t logical_votes = 0;
    uint64_t precheck_skips = 0;

    #pragma omp parallel for num_threads(thread_count) schedule(dynamic, 1000) \
            reduction(+:hash_checks, logical_votes, precheck_skips)
    for (size_t i = 0; i < task.corners.size(); ++i) {
        const Corner& corner = task.corners[i];
        const std::vector<VoteOffset>& vote_offsets =
                GetVoteOffsets(task, corner);
        if (vote_offsets.empty()) {
            continue;
        }

        if (anchor_range_index != nullptr && anchor_range_index->enabled) {
            const OffsetBounds* bounds = GetOffsetBounds(task, corner);
            if (bounds != nullptr) {
                const int32_t min_anchor_x = corner.x - bounds->max_dx;
                const int32_t max_anchor_x = corner.x - bounds->min_dx;
                const int32_t min_anchor_y = corner.y - bounds->max_dy;
                const int32_t max_anchor_y = corner.y - bounds->min_dy;
                if (!anchor_range_index->MayContain(
                            min_anchor_x, max_anchor_x,
                            min_anchor_y, max_anchor_y)) {
                    ++precheck_skips;
                    continue;
                }
            }
        }

        for (const VoteOffset& offset : vote_offsets) {
            const int32_t vote_x = corner.x - offset.dx;
            const int32_t vote_y = corner.y - offset.dy;

            if (task.use_feature_masks) {
                candidate_filter.CheckExist(vote_x, vote_y, offset.mask);
                ++hash_checks;
            } else {
                for (uint32_t i = 0; i < offset.count; ++i) {
                    candidate_filter.CheckExist(vote_x, vote_y, FeatureMask{});
                    ++hash_checks;
                }
            }

            logical_votes += offset.count;
        }
    }

    std::cout << "Filtered layer emitted " << hash_checks
              << " hash checks (" << logical_votes << " logical votes";
    if (anchor_range_index != nullptr && anchor_range_index->enabled) {
        std::cout << ", prechecked " << precheck_skips << " corners";
    }
    std::cout << ").\n";
}

}  // namespace
int main(int argc, char* argv[]) {
    if (argc < 2) {
        std::cerr << "No configuration file specified.\n";
        return 1;
    }

    if (LoadConfig(argv) != 0) {
        return 1;
    }

    const int thread_count = RuntimeThreadCount();
    omp_set_num_threads(thread_count);

    Timer stage_timer;
    std::vector<StageStat> stage_stats;

    std::cout << "Start parsing GDSTK files.\n";
    DataLoader data_loader;
    for (const auto& [layer, polygons] : data_loader.layout) {
        std::cout << "  layer " << layer + 1 << " contains "
                  << polygons.count << " polygons\n";
    }
    std::cout << " == GDSTK parsing elapsed "
              << stage_timer.elapsed_seconds() << " sec\n";
    stage_stats.push_back(CaptureStage("GDSTK parsing", stage_timer.elapsed_seconds()));
    std::cout << "  [RSS] current " << ProcessMemory::ToMiBString(ProcessMemory::CurrentRSSBytes())
              << ", peak " << ProcessMemory::ToMiBString(ProcessMemory::PeakRSSBytes()) << "\n";
    stage_timer.reset();

    Timer dataset_stats_timer;
    std::map<uint8_t, PolygonLayerSummary> layout_layer_summaries =
            BuildLayoutLayerSummaries(data_loader.layout);
    PrintPolygonLayerTable(
            "Layout layer statistics", layout_layer_summaries, false,
            "CompactCorners", Config::getInstance().getTargetLayers());
    std::cout << "Dataset statistics collection elapsed "
              << dataset_stats_timer.elapsed_seconds() << " sec\n";
    std::cout << "  [RSS] current " << ProcessMemory::ToMiBString(ProcessMemory::CurrentRSSBytes())
              << ", peak " << ProcessMemory::ToMiBString(ProcessMemory::PeakRSSBytes()) << "\n";
    stage_timer.reset();

    const bool true_corner_enabled = Config::getInstance().getTrueCorner();
    const bool exact_match_enabled = Config::getInstance().getExactMatch();
    const bool edge_move_enabled = Config::getInstance().getEdgeMoveEnabled();
    EdgeMoveSpec edge_move_spec;
    if (edge_move_enabled) {
        edge_move_spec = LoadEdgeMoveSpec(Config::getInstance().getEdgeMovePath());
        std::cout << "Edge move spec loaded "
                  << edge_move_spec.polygons.size() << " movable polygons from "
                  << Config::getInstance().getEdgeMovePath() << "\n";
        if (edge_move_spec.has_marker) {
            data_loader.marker = edge_move_spec.marker;
            std::cout << "Pattern Size: w="
                      << data_loader.marker.topRight.x - data_loader.marker.bottomLeft.x
                      << " h="
                      << data_loader.marker.topRight.y - data_loader.marker.bottomLeft.y
                      << "\n";
        }
    }
    Pattern pattern;
    pattern.SetMarker(data_loader.marker);
    const std::unique_ptr<PatternSource> pattern_source =
            MakePatternSource(
                    data_loader.pattern,
                    edge_move_spec.Enabled() ? &edge_move_spec : nullptr);
    std::vector<Polygon> pattern_polygons = pattern_source->Polygons();
    std::vector<Polygon> exact_pattern_polygons;
    const bool run_exact_verification =
            exact_match_enabled || true_corner_enabled || edge_move_spec.Enabled();
    if (run_exact_verification) {
        exact_pattern_polygons = pattern_polygons;
    }
    pattern.SetEdgeMoveSpec(edge_move_spec.Enabled() ? &edge_move_spec : nullptr);
    pattern.ExtractPatternCorners(pattern_polygons);
    FeatureIndex feature_table = pattern.ExtractFeatureTable();
    const double pattern_build_sec = stage_timer.elapsed_seconds();
    std::cout << "Pattern feature table construction elapsed "
              << pattern_build_sec << " sec\n";
    stage_stats.push_back(CaptureStage("Pattern build", pattern_build_sec));
    std::cout << "  [RSS] current " << ProcessMemory::ToMiBString(ProcessMemory::CurrentRSSBytes())
              << ", peak " << ProcessMemory::ToMiBString(ProcessMemory::PeakRSSBytes()) << "\n";
    stage_timer.reset();

    Timer pattern_stats_timer;
    const std::map<uint8_t, PolygonLayerSummary> pattern_layer_summaries =
            BuildPatternLayerSummaries(pattern_polygons);
    PrintPolygonLayerTable(
            "Pattern polygon statistics", pattern_layer_summaries, false,
            "#PatternCorners", Config::getInstance().getPatternLayers());
    PrintPatternGhtFeatureStats(pattern);
    std::cout << "Pattern statistics collection elapsed "
              << pattern_stats_timer.elapsed_seconds() << " sec\n";
    std::cout << "  [RSS] current " << ProcessMemory::ToMiBString(ProcessMemory::CurrentRSSBytes())
              << ", peak " << ProcessMemory::ToMiBString(ProcessMemory::PeakRSSBytes()) << "\n";

    PrintMatchingConfiguration(thread_count, true_corner_enabled,
                               exact_match_enabled, edge_move_enabled,
                               run_exact_verification);
    std::vector<LayerTask> layer_tasks;
    std::vector<ExactLayoutPolygon> prebuilt_exact_layout_polygons;
    ExactLayoutSpatialIndex prebuilt_exact_layout_index;
    bool prebuilt_exact_layout_available = false;
    MatchingTiming matching_timing;

    Timer task_timer;
    Timer layout_timer;
    std::vector<ExactLayoutPolygon>* exact_layout_metadata_output =
            run_exact_verification ? &prebuilt_exact_layout_polygons : nullptr;
    std::vector<LayoutLayerCorners> layout_corners =
            ExtractLayoutCorners(
                    data_loader.layout, pattern.corners, thread_count,
                    exact_layout_metadata_output);
    const double layout_extract_sec = layout_timer.elapsed_seconds();
    matching_timing.layout_corner_sec = layout_extract_sec;
    std::cout << "Layout GHT-corner extraction elapsed "
              << layout_extract_sec << " sec\n";
    stage_stats.push_back(CaptureStage("Layout GHT-corner extraction", layout_extract_sec));
    std::cout << "  [RSS] current " << ProcessMemory::ToMiBString(ProcessMemory::CurrentRSSBytes())
              << ", peak " << ProcessMemory::ToMiBString(ProcessMemory::PeakRSSBytes()) << "\n";

    Timer extracted_stats_timer;
    UpdateExtractedCornerSummaries(layout_corners, layout_layer_summaries);
    PrintPolygonLayerTable(
            "Layout layer statistics with extracted GHT corners",
            layout_layer_summaries, true, "CompactCorners",
            Config::getInstance().getTargetLayers());
    std::cout << "Extracted-corner statistics collection elapsed "
              << extracted_stats_timer.elapsed_seconds() << " sec\n";
    std::cout << "  [RSS] current " << ProcessMemory::ToMiBString(ProcessMemory::CurrentRSSBytes())
              << ", peak " << ProcessMemory::ToMiBString(ProcessMemory::PeakRSSBytes()) << "\n";

    if (run_exact_verification && !prebuilt_exact_layout_polygons.empty()) {
        Timer exact_index_timer;
        prebuilt_exact_layout_index =
                exact_layout::BuildSpatialIndex(prebuilt_exact_layout_polygons);
        const double exact_index_sec = exact_index_timer.elapsed_seconds();
        matching_timing.exact_index_sec = exact_index_sec;
        prebuilt_exact_layout_available = prebuilt_exact_layout_index.enabled;
        std::cout << "Exact layout metadata reused from corner extraction: "
                  << prebuilt_exact_layout_polygons.size()
                  << " polygons, spatial index build elapsed "
                  << exact_index_sec << " sec\n";
        stage_stats.push_back(
                CaptureStage("Exact spatial index build", exact_index_sec));
        std::cout << "  [RSS] current "
                  << ProcessMemory::ToMiBString(ProcessMemory::CurrentRSSBytes())
                  << ", peak "
                  << ProcessMemory::ToMiBString(ProcessMemory::PeakRSSBytes())
                  << "\n";
    }

    task_timer.reset();
    layer_tasks = ScheduleLayerTasks(
            BuildLayerTasks(std::move(layout_corners), pattern.corners));
    for (LayerTask& task : layer_tasks) {
        PrepareVoteOffsetCache(task, feature_table, pattern.corners);
    }
    const double layer_task_build_sec = task_timer.elapsed_seconds();
    matching_timing.layer_task_sec = layer_task_build_sec;
    std::cout << "Layer task build elapsed "
              << layer_task_build_sec << " sec\n";
    stage_stats.push_back(CaptureStage("Layer task build", layer_task_build_sec));
    std::cout << "  [RSS] current " << ProcessMemory::ToMiBString(ProcessMemory::CurrentRSSBytes())
              << ", peak " << ProcessMemory::ToMiBString(ProcessMemory::PeakRSSBytes()) << "\n";
    stage_timer.reset();

    PrintLayerTasks(layer_tasks);

    std::vector<Point> final_results;
    std::vector<AnchorCandidate> final_candidates;
    size_t ght_potential_anchors = 0;
    double matching_core_sec = 0.0;
    {
        Timer matching_loop_timer;
        auto run_exact_stage = [&]() {
            if (!run_exact_verification) {
                return;
            }
            Timer exact_verify_timer;
            if (final_candidates.empty() && !final_results.empty()) {
                final_candidates = BuildAnchorCandidates(final_results, layer_tasks);
            }
            ght_potential_anchors = AnchorCandidatePoints(final_candidates).size();
            std::vector<ExactCandidate> exact_candidates =
                    BuildExactCandidates(final_candidates);
            std::vector<ExactLayoutPolygon> owned_exact_layout_polygons;
            const std::vector<ExactLayoutPolygon>* exact_layout_polygons = nullptr;
            const ExactLayoutSpatialIndex* exact_layout_spatial_index = nullptr;
            if (!prebuilt_exact_layout_polygons.empty()) {
                exact_layout_polygons = &prebuilt_exact_layout_polygons;
                exact_layout_spatial_index =
                        prebuilt_exact_layout_available
                                ? &prebuilt_exact_layout_index
                                : nullptr;
            } else {
                owned_exact_layout_polygons =
                        exact_layout::BuildPolygons(data_loader.layout, thread_count);
                exact_layout_polygons = &owned_exact_layout_polygons;
                exact_layout_spatial_index = nullptr;
            }
            final_results = ExactVerifyCandidateWindows(
                    exact_candidates, exact_pattern_polygons, *exact_layout_polygons,
                    exact_layout_spatial_index,
                    data_loader.marker, Config::getInstance().getReverse() == "1",
                    true_corner_enabled || edge_move_spec.Enabled(),
                    edge_move_spec.Enabled() ? &edge_move_spec : nullptr,
                    thread_count);
            final_candidates.clear();
            matching_timing.exact_sec += exact_verify_timer.elapsed_seconds();
        };

        if (layer_tasks.empty()) {
            std::cout << "No matched layer tasks were generated.\n";
        } else {
            Timer setup_timer;
            const InitialLayerStrategy initial_strategy =
                    SelectInitialLayerStrategy(layer_tasks[0]);
            const bool use_single_layer_seed_ght =
                    layer_tasks.size() == 1 && layer_tasks[0].use_feature_masks;
            HashAccumulator first_layer_accumulator;
            first_layer_accumulator.SetMainArea(data_loader.mainArea);
            first_layer_accumulator.Reserve(layer_tasks[0].corners.size());

            DirectHash candidate_filter(data_loader.mainArea, data_loader.marker);
            candidate_filter.Reserve(1024);
            AnchorRangeIndex anchor_range_index;
            matching_timing.setup_sec += setup_timer.elapsed_seconds();

            if (use_single_layer_seed_ght) {
                LayerTask& task = layer_tasks[0];
                std::cout << "\n========= Processing ordered layer 0 (layout layer "
                          << static_cast<int>(task.layer)
                          << ", corners " << task.corners.size()
                          << ", required votes " << task.required_votes << ") =========\n";
                Timer ght_timer;
                final_candidates =
                        RunSingleLayerSeedGht(
                                task, feature_table, pattern.corners,
                                !run_exact_verification,
                                edge_move_spec.Enabled(),
                                thread_count);
                matching_timing.ght_sec += ght_timer.elapsed_seconds();
                Timer result_timer;
                final_results = AnchorCandidatePoints(final_candidates);
                matching_timing.result_sec += result_timer.elapsed_seconds();
            } else {
                for (size_t layer_index = 0; layer_index < layer_tasks.size(); ++layer_index) {
                    LayerTask& task = layer_tasks[layer_index];
                    std::cout << "\n========= Processing ordered layer " << layer_index
                              << " (layout layer " << static_cast<int>(task.layer)
                              << ", corners " << task.corners.size()
                              << ", required votes " << task.required_votes << ") =========\n";

                    if (layer_index == 0) {
                        Timer ght_timer;
                        VoteInitialLayer(task, feature_table, pattern.corners,
                                          first_layer_accumulator, thread_count,
                                         initial_strategy);
                        matching_timing.ght_sec += ght_timer.elapsed_seconds();
                    } else {
                        if (layer_index == 1) {
                            Timer handoff_timer;
                            std::vector<AnchorCandidate> initial_candidates = CollectAccumulatorCandidates(
                                    first_layer_accumulator,
                                    layer_tasks[layer_index - 1].required_masks);
                            std::cout << "Collected " << initial_candidates.size()
                                      << " candidates after the initial layer.\n";
                            candidate_filter.SetVoteMap(initial_candidates);
                            if (initial_candidates.size() > 1024) {
                                anchor_range_index.Build(initial_candidates);
                            } else {
                                anchor_range_index.enabled = false;
                                anchor_range_index.xs_by_y_cell.clear();
                            }
                            matching_timing.handoff_sec += handoff_timer.elapsed_seconds();
                        } else if (layer_tasks[layer_index - 1].use_feature_masks) {
                            Timer handoff_timer;
                            candidate_filter.UpdateMap(layer_tasks[layer_index - 1].required_masks);
                            std::vector<AnchorCandidate> current_candidates =
                                    candidate_filter.GetActiveAnchorCandidates();
                            if (current_candidates.size() > 1024) {
                                anchor_range_index.Build(current_candidates);
                            } else {
                                anchor_range_index.enabled = false;
                                anchor_range_index.xs_by_y_cell.clear();
                            }
                            matching_timing.handoff_sec += handoff_timer.elapsed_seconds();
                        } else {
                            Timer handoff_timer;
                            candidate_filter.UpdateMap(layer_tasks[layer_index - 1].required_votes);
                            std::vector<AnchorCandidate> current_candidates =
                                    candidate_filter.GetActiveAnchorCandidates();
                            if (current_candidates.size() > 1024) {
                                anchor_range_index.Build(current_candidates);
                            } else {
                                anchor_range_index.enabled = false;
                                anchor_range_index.xs_by_y_cell.clear();
                            }
                            matching_timing.handoff_sec += handoff_timer.elapsed_seconds();
                        }

                        Timer ght_timer;
                        VoteFilteredLayer(task, feature_table, candidate_filter,
                                           &anchor_range_index, thread_count);
                        matching_timing.ght_sec += ght_timer.elapsed_seconds();
                    }

                    if (layer_index == layer_tasks.size() - 1) {
                        if (layer_index == 0) {
                            Timer result_timer;
                            final_candidates = CollectAccumulatorCandidates(
                                    first_layer_accumulator, task.required_masks);
                            final_results = AnchorCandidatePoints(final_candidates);
                            matching_timing.result_sec += result_timer.elapsed_seconds();
                        } else if (task.use_feature_masks) {
                            Timer result_timer;
                            final_candidates =
                                    candidate_filter.GetValidAnchorCandidates(task.required_masks);
                            final_results = AnchorCandidatePoints(final_candidates);
                            matching_timing.result_sec += result_timer.elapsed_seconds();
                        } else {
                            Timer result_timer;
                            final_candidates =
                                    candidate_filter.GetValidAnchorCandidates(task.required_votes);
                            final_results = AnchorCandidatePoints(final_candidates);
                            matching_timing.result_sec += result_timer.elapsed_seconds();
                        }
                    }
                }
            }

                run_exact_stage();
        }
        matching_core_sec = matching_loop_timer.elapsed_seconds();
        matching_timing.total_sec =
                matching_timing.BuildSec() + matching_timing.layer_task_sec
                + matching_core_sec;
    }
    if (!final_candidates.empty()) {
        ght_potential_anchors = AnchorCandidatePoints(final_candidates).size();
    } else if (!run_exact_verification) {
        ght_potential_anchors = final_results.size();
    }

    const double classified_match_sec =
            matching_timing.BuildSec() + matching_timing.layer_task_sec
            + matching_timing.setup_sec + matching_timing.ght_sec
            + matching_timing.handoff_sec + matching_timing.result_sec
            + matching_timing.exact_sec;
    matching_timing.overhead_sec = matching_timing.total_sec - classified_match_sec;
    if (matching_timing.overhead_sec < 0.0 && matching_timing.overhead_sec > -1e-6) {
        matching_timing.overhead_sec = 0.0;
    }
    std::cout << std::fixed << std::setprecision(6);
    std::cout << "Table build elapsed: " << matching_timing.BuildSec()
              << " sec (layout GHT-corner extraction "
              << matching_timing.layout_corner_sec
              << " sec, exact grid index "
              << matching_timing.exact_index_sec << " sec)\n";
    std::cout << "GHT voting elapsed: " << matching_timing.ght_sec << " sec\n";
    if (run_exact_verification) {
        std::cout << "Exact verification elapsed: "
                  << matching_timing.exact_sec << " sec\n";
    } else {
        std::cout << "Exact verification elapsed: -- (disabled)\n";
    }
    std::cout << "Matching core elapsed: " << matching_core_sec << " sec\n";
    std::cout << "Matching elapsed: " << matching_timing.total_sec << " sec\n";
    std::cout << "GHT potential anchors: " << ght_potential_anchors << "\n";
    std::cout << "Final results: " << final_results.size() << " points\n";

    stage_stats.push_back({
            "GHT/exact matching",
            matching_core_sec,
            ProcessMemory::CurrentRSSBytes(),
            ProcessMemory::PeakRSSBytes()});

    PrintStageSummary(stage_stats, matching_timing, run_exact_verification,
                      final_results, ght_potential_anchors);

    WriteGDS(data_loader, final_results);
    return 0;
}
