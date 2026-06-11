#include "candidate.h"
std::vector<Point> AnchorCandidatePoints(
        const std::vector<AnchorCandidate>& candidates) {
    std::vector<Point> points;
    points.reserve(candidates.size());
    for (const AnchorCandidate& candidate : candidates) {
        points.push_back(candidate.p);
    }
    std::sort(points.begin(), points.end(), [](const Point& lhs, const Point& rhs) {
        return lhs.x < rhs.x || (lhs.x == rhs.x && lhs.y < rhs.y);
    });
    points.erase(std::unique(points.begin(), points.end(),
                             [](const Point& lhs, const Point& rhs) {
                                 return lhs.x == rhs.x && lhs.y == rhs.y;
                             }),
                 points.end());
    return points;
}
std::vector<AnchorCandidate> BuildAnchorCandidates(
        const std::vector<Point>& candidates,
        const std::vector<LayerTask>& layer_tasks) {
    const std::vector<ExactCandidate> exact_candidates =
            BuildExactCandidates(candidates, layer_tasks);
    std::vector<AnchorCandidate> anchor_candidates;
    anchor_candidates.reserve(exact_candidates.size());
    for (const ExactCandidate& candidate : exact_candidates) {
        anchor_candidates.push_back({
                candidate.anchor,
                static_cast<uint16_t>(
                        candidate.transform_mask == 0 ? 0x00FFu : candidate.transform_mask)});
    }
    return anchor_candidates;
}
std::vector<ExactCandidate> BuildExactCandidates(
        const std::vector<AnchorCandidate>& candidates) {
    std::vector<ExactCandidate> exact_candidates;
    exact_candidates.reserve(candidates.size());
    for (const AnchorCandidate& candidate : candidates) {
        exact_candidates.push_back({
                candidate.p,
                static_cast<uint16_t>(
                        candidate.transform_mask == 0 ? 0x00FFu : candidate.transform_mask)});
    }
    return exact_candidates;
}

std::vector<ExactCandidate> BuildExactCandidates(
        const std::vector<Point>& candidates,
        const std::vector<LayerTask>& layer_tasks) {
    uint16_t all_transforms = 0;
    if (!layer_tasks.empty()) {
        for (size_t transform_id = 0;
             transform_id < layer_tasks.back().required_masks.size() && transform_id < 16;
             ++transform_id) {
            if (layer_tasks.back().required_masks[transform_id].Count() > 0) {
                all_transforms |= static_cast<uint16_t>(1u << transform_id);
            }
        }
    }
    if (all_transforms == 0) {
        all_transforms = 0x00FF;
    }

    std::vector<ExactCandidate> exact_candidates;
    exact_candidates.reserve(candidates.size());
    for (const Point& candidate : candidates) {
        exact_candidates.push_back({candidate, all_transforms});
    }
    return exact_candidates;
}
