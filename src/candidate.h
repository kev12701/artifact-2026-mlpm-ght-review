#ifndef CANDIDATE_H
#define CANDIDATE_H

#include "types.h"
#include <vector>

std::vector<Point> AnchorCandidatePoints(const std::vector<AnchorCandidate>& candidates);

std::vector<AnchorCandidate> BuildAnchorCandidates(
    const std::vector<Point>& points,
    const std::vector<LayerTask>& layer_tasks);

std::vector<ExactCandidate> BuildExactCandidates(
    const std::vector<AnchorCandidate>& candidates);


std::vector<ExactCandidate> BuildExactCandidates(
    const std::vector<Point>& candidates,
    const std::vector<LayerTask>& layer_tasks);
#endif
