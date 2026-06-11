#ifndef LAYER_TASK_H
#define LAYER_TASK_H

#include "types.h"
#include "pattern.h"
#include "gdstk/gdstk.hpp"
#include <unordered_map>
#include <vector>

std::vector<VoteOffset> MergeVoteOffsets(const OffsetSpan& offsets);
void PrepareVoteOffsetCache(LayerTask& task,
                            const FeatureIndex& feature_table,
                            const std::vector<Corner>& pattern_corners);

std::vector<LayerTask> BuildLayerTasks(
    std::vector<LayoutLayerCorners>&& layout_corners,
    const std::vector<Corner>& pattern_corners);

std::vector<LayerTask> ScheduleLayerTasks(std::vector<LayerTask>&& tasks);

std::vector<uint64_t> CountMatchingLayoutCorners(
    const std::unordered_map<gdstk::Tag, gdstk::Array<gdstk::Polygon*>>& polygon_layers,
    const std::vector<Corner>& pattern_corners,
    int thread_count);

void PrintLayerTasks(const std::vector<LayerTask>& tasks);
void PrintStageSummary(const std::vector<StageStat>& stats,
                       const MatchingTiming& matching_timing,
                       bool exact_enabled,
                       const std::vector<Point>& final_results,
                       size_t ght_potential_anchors);
InitialLayerStrategy SelectInitialLayerStrategy(const LayerTask& task);
StageStat CaptureStage(const std::string& name, double elapsed_sec);
const std::vector<VoteOffset>& GetVoteOffsets(const LayerTask& task, const Corner& corner);
const OffsetBounds* GetOffsetBounds(const LayerTask& task, const Corner& corner);
std::vector<RepetitionVariant> BuildRepetitionVariants(
    const LayerTask& task,
    const FeatureIndex& feature_table,
    const std::vector<Corner>& pattern_corners);
std::vector<TransformSeedPlan> BuildPerTransformSeedPlans(
    const LayerTask& task,
    const std::vector<Corner>& pattern_corners,
    const std::vector<PatternOffset>& offset_by_feature_id,
    const std::vector<uint8_t>& has_offset,
    size_t seeds_per_transform,
    bool use_all_required_features);
#endif
