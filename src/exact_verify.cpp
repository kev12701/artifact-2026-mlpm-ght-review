#include "exact_verify.h"

#include <algorithm>
#include <cstdint>
#include <cmath>
#include <map>
#include <unordered_map>
#include <unordered_set>
#include <vector>
#include <limits>
#include <iostream>

#include "hash.h"
#include "polygon.h"
#include "utils.h"

bool ExactTokenLess(const ExactToken& lhs, const ExactToken& rhs) {
    if (lhs.layer != rhs.layer) return lhs.layer < rhs.layer;
    if (lhs.x0 != rhs.x0) return lhs.x0 < rhs.x0;
    if (lhs.y0 != rhs.y0) return lhs.y0 < rhs.y0;
    if (lhs.x1 != rhs.x1) return lhs.x1 < rhs.x1;
    return lhs.y1 < rhs.y1;
}


int32_t RoundGdsCoord(double value) {
    return static_cast<int32_t>(std::llround(value));
}


uint64_t MixExactToken(uint64_t hash, const ExactToken& token);
bool ExactSignaturesIdentical(const ExactSignature& lhs,
                              const ExactSignature& rhs) {
    return lhs.count == rhs.count &&
           lhs.hash == rhs.hash &&
           lhs.tokens == rhs.tokens;
}

bool ExactTokensIdenticalSorted(const std::vector<ExactToken>& lhs,
                                const std::vector<ExactToken>& rhs) {
    return lhs.size() == rhs.size() &&
           std::equal(lhs.begin(), lhs.end(), rhs.begin());
}

uint64_t HashSortedExactTokens(const std::vector<ExactToken>& tokens,
                               uint16_t transform_id) {
    uint64_t hash = 1469598103934665603ULL;
    hash ^= transform_id;
    hash *= 1099511628211ULL;
    for (const ExactToken& token : tokens) {
        hash = MixExactToken(hash, token);
    }
    return hash;
}

bool ExactTokensContain(const std::vector<ExactToken>& observed,
                        const std::vector<ExactToken>& expected) {
    for (const ExactToken& required : expected) {
        std::vector<int32_t> xs{required.x0, required.x1};
        for (const ExactToken& token : observed) {
            if (token.layer != required.layer ||
                token.x1 <= required.x0 || token.x0 >= required.x1 ||
                token.y1 <= required.y0 || token.y0 >= required.y1) {
                continue;
            }
            xs.push_back(std::max(token.x0, required.x0));
            xs.push_back(std::min(token.x1, required.x1));
        }
        std::sort(xs.begin(), xs.end());
        xs.erase(std::unique(xs.begin(), xs.end()), xs.end());

        for (size_t xi = 0; xi + 1 < xs.size(); ++xi) {
            const int32_t x0 = xs[xi];
            const int32_t x1 = xs[xi + 1];
            if (x0 >= x1) {
                continue;
            }

            std::vector<std::pair<int32_t, int32_t>> intervals;
            for (const ExactToken& token : observed) {
                if (token.layer != required.layer ||
                    token.x0 > x0 || token.x1 < x1 ||
                    token.y1 <= required.y0 || token.y0 >= required.y1) {
                    continue;
                }
                intervals.push_back({
                        std::max(token.y0, required.y0),
                        std::min(token.y1, required.y1)});
            }
            if (intervals.empty()) {
                return false;
            }
            std::sort(intervals.begin(), intervals.end());

            int32_t covered_until = required.y0;
            for (const auto& interval : intervals) {
                if (interval.first > covered_until) {
                    return false;
                }
                covered_until = std::max(covered_until, interval.second);
                if (covered_until >= required.y1) {
                    break;
                }
            }
            if (covered_until < required.y1) {
                return false;
            }
        }
    }
    return true;
}

bool ExactTokensEqualGeometry(const std::vector<ExactToken>& lhs,
                              const std::vector<ExactToken>& rhs) {
    return ExactTokensContain(lhs, rhs) && ExactTokensContain(rhs, lhs);
}

void AppendTokenDifference(const ExactToken& observed,
                           const std::vector<ExactToken>& expected,
                           std::vector<ExactToken>& extra_tokens) {
    std::vector<int32_t> xs{observed.x0, observed.x1};
    for (const ExactToken& token : expected) {
        if (token.layer != observed.layer ||
            token.x1 <= observed.x0 || token.x0 >= observed.x1 ||
            token.y1 <= observed.y0 || token.y0 >= observed.y1) {
            continue;
        }
        xs.push_back(std::max(token.x0, observed.x0));
        xs.push_back(std::min(token.x1, observed.x1));
    }
    std::sort(xs.begin(), xs.end());
    xs.erase(std::unique(xs.begin(), xs.end()), xs.end());

    for (size_t xi = 0; xi + 1 < xs.size(); ++xi) {
        const int32_t x0 = xs[xi];
        const int32_t x1 = xs[xi + 1];
        if (x0 >= x1) {
            continue;
        }

        std::vector<std::pair<int32_t, int32_t>> covered_intervals;
        for (const ExactToken& token : expected) {
            if (token.layer != observed.layer ||
                token.x0 > x0 || token.x1 < x1 ||
                token.y1 <= observed.y0 || token.y0 >= observed.y1) {
                continue;
            }
            covered_intervals.push_back({
                    std::max(token.y0, observed.y0),
                    std::min(token.y1, observed.y1)});
        }
        std::sort(covered_intervals.begin(), covered_intervals.end());

        int32_t y = observed.y0;
        for (const auto& interval : covered_intervals) {
            if (interval.first > y) {
                extra_tokens.push_back({observed.layer, x0, y, x1, interval.first});
            }
            y = std::max(y, interval.second);
            if (y >= observed.y1) {
                break;
            }
        }
        if (y < observed.y1) {
            extra_tokens.push_back({observed.layer, x0, y, x1, observed.y1});
        }
    }
}

std::vector<ExactToken> SubtractExactTokens(
        const std::vector<ExactToken>& tokens,
        const std::vector<ExactToken>& masks) {
    std::vector<ExactToken> result;
    for (const ExactToken& token : tokens) {
        AppendTokenDifference(token, masks, result);
    }
    return result;
}

bool ExactTokenTouchesWindowBoundary(const ExactToken& token,
                                     int32_t window_width,
                                     int32_t window_height) {
    return token.x0 <= 0 || token.y0 <= 0 ||
           token.x1 >= window_width || token.y1 >= window_height;
}

bool ExactTokenContainedByAny(const ExactToken& token,
                              const std::vector<ExactToken>& containers) {
    for (const ExactToken& container : containers) {
        if (container.layer == token.layer &&
            container.x0 <= token.x0 && container.y0 <= token.y0 &&
            container.x1 >= token.x1 && container.y1 >= token.y1) {
            return true;
        }
    }
    return false;
}

bool ExactTokensAdjacent(const ExactToken& lhs, const ExactToken& rhs) {
    if (lhs.layer != rhs.layer) {
        return false;
    }
    const bool x_overlap = std::max(lhs.x0, rhs.x0) < std::min(lhs.x1, rhs.x1);
    const bool y_overlap = std::max(lhs.y0, rhs.y0) < std::min(lhs.y1, rhs.y1);
    if (x_overlap && y_overlap) {
        return true;
    }
    if (x_overlap && (lhs.y1 == rhs.y0 || rhs.y1 == lhs.y0)) {
        return true;
    }
    return y_overlap && (lhs.x1 == rhs.x0 || rhs.x1 == lhs.x0);
}

bool ExtraTokensAreBoundaryConnected(const std::vector<ExactToken>& extra_tokens,
                                     const std::vector<ExactToken>& expected_tokens,
                                     const std::vector<ExactToken>& flexible_tokens,
                                     int32_t window_width,
                                     int32_t window_height) {
    std::vector<ExactToken> tokens;
    tokens.reserve(extra_tokens.size() + expected_tokens.size());
    tokens.insert(tokens.end(), extra_tokens.begin(), extra_tokens.end());
    tokens.insert(tokens.end(), expected_tokens.begin(), expected_tokens.end());

    std::vector<uint8_t> is_extra(tokens.size(), 0);
    std::fill(is_extra.begin(), is_extra.begin() + extra_tokens.size(), 1);

    std::vector<uint8_t> visited(tokens.size(), 0);
    std::vector<size_t> stack;

    for (size_t start = 0; start < tokens.size(); ++start) {
        if (visited[start] != 0) {
            continue;
        }

        bool touches_boundary = false;
        bool contains_extra = false;
        stack.clear();
        stack.push_back(start);
        visited[start] = 1;

        while (!stack.empty()) {
            const size_t current = stack.back();
            stack.pop_back();
            contains_extra = contains_extra || is_extra[current] != 0;
            if (ExactTokenTouchesWindowBoundary(
                        tokens[current], window_width, window_height)) {
                touches_boundary = true;
            }

            for (size_t next = 0; next < tokens.size(); ++next) {
                if (visited[next] != 0 ||
                    !ExactTokensAdjacent(tokens[current], tokens[next])) {
                    continue;
                }
                visited[next] = 1;
                stack.push_back(next);
            }
        }

        if (contains_extra && !touches_boundary) {
            bool flex_covered = true;
            for (size_t i = 0; i < tokens.size(); ++i) {
                if (visited[i] != 0 && is_extra[i] != 0 &&
                    !ExactTokenContainedByAny(tokens[i], flexible_tokens)) {
                    flex_covered = false;
                    break;
                }
            }
            if (!flex_covered) {
                return false;
            }
        }
    }

    return true;
}

bool ExactTokensMatchClipWindow(const std::vector<ExactToken>& observed,
                                const std::vector<ExactToken>& expected,
                                const std::vector<ExactToken>& flexible_tokens,
                                int32_t window_width,
                                int32_t window_height) {
    std::vector<ExactToken> extra_tokens;
    for (const ExactToken& token : observed) {
        AppendTokenDifference(token, expected, extra_tokens);
    }
    if (!ExtraTokensAreBoundaryConnected(
                extra_tokens, expected, flexible_tokens,
                window_width, window_height)) {
        return false;
    }

    std::vector<ExactToken> missing_tokens;
    for (const ExactToken& token : expected) {
        AppendTokenDifference(token, observed, missing_tokens);
    }
    static const std::vector<ExactToken> no_connectors;
    return ExtraTokensAreBoundaryConnected(
            missing_tokens, no_connectors, flexible_tokens,
            window_width, window_height);
}

bool EdgeMoveDiffTokensAllowed(const std::vector<ExactToken>& diff_tokens,
                               const std::vector<ExactToken>& fixed_context,
                               const std::vector<ExactToken>& movable_masks,
                               int32_t window_width,
                               int32_t window_height) {
    std::vector<ExactToken> tokens;
    tokens.reserve(diff_tokens.size() + fixed_context.size());
    tokens.insert(tokens.end(), diff_tokens.begin(), diff_tokens.end());
    tokens.insert(tokens.end(), fixed_context.begin(), fixed_context.end());

    std::vector<uint8_t> is_diff(tokens.size(), 0);
    std::fill(is_diff.begin(), is_diff.begin() + diff_tokens.size(), 1);
    std::vector<uint8_t> visited(tokens.size(), 0);
    std::vector<size_t> stack;
    for (size_t start = 0; start < tokens.size(); ++start) {
        if (visited[start] != 0) {
            continue;
        }

        bool contains_diff = false;
        bool explainable = false;
        stack.clear();
        stack.push_back(start);
        visited[start] = 1;

        while (!stack.empty()) {
            const size_t current = stack.back();
            stack.pop_back();
            const ExactToken& token = tokens[current];
            contains_diff = contains_diff || is_diff[current] != 0;

            if (ExactTokenTouchesWindowBoundary(token, window_width, window_height)) {
                explainable = true;
            }
            for (const ExactToken& mask : movable_masks) {
                if (ExactTokensAdjacent(token, mask)) {
                    explainable = true;
                    break;
                }
            }

            for (size_t next = 0; next < tokens.size(); ++next) {
                if (visited[next] != 0 ||
                    !ExactTokensAdjacent(token, tokens[next])) {
                    continue;
                }
                visited[next] = 1;
                stack.push_back(next);
            }
        }

        if (contains_diff && !explainable) {
            return false;
        }
    }
    return true;
}

bool ExactTokensMatchEdgeMoveWindow(const std::vector<ExactToken>& observed,
                                    const std::vector<ExactToken>& expected,
                                    const std::vector<ExactToken>& movable_masks,
                                    int32_t window_width,
                                    int32_t window_height) {
    const std::vector<ExactToken> observed_fixed =
            SubtractExactTokens(observed, movable_masks);
    const std::vector<ExactToken> expected_fixed =
            SubtractExactTokens(expected, movable_masks);

    std::vector<ExactToken> extra_tokens;
    for (const ExactToken& token : observed_fixed) {
        AppendTokenDifference(token, expected_fixed, extra_tokens);
    }
    if (!EdgeMoveDiffTokensAllowed(
                extra_tokens, expected_fixed,
                movable_masks, window_width, window_height)) {
        return false;
    }

    std::vector<ExactToken> missing_tokens;
    for (const ExactToken& token : expected_fixed) {
        AppendTokenDifference(token, observed_fixed, missing_tokens);
    }
    const bool missing_ok = EdgeMoveDiffTokensAllowed(
            missing_tokens, observed_fixed,
            movable_masks, window_width, window_height);
    return missing_ok;
}

Point TransformExactPoint(const Point& point, const Point& anchor, uint16_t transform_id) {
    int32_t x = point.x - anchor.x;
    int32_t y = point.y - anchor.y;
    if (transform_id >= 4) {
        y = -y;
    }

    const uint16_t rotation = transform_id % 4;
    int32_t tx = x;
    int32_t ty = y;
    if (rotation == 1) {
        tx = -y;
        ty = x;
    } else if (rotation == 2) {
        tx = -x;
        ty = -y;
    } else if (rotation == 3) {
        tx = y;
        ty = -x;
    }
    return {anchor.x + tx, anchor.y + ty};
}

BoundingBox TransformExactBox(const BoundingBox& box,
                              const Point& anchor,
                              uint16_t transform_id) {
    std::array<Point, 4> points = {
            box.bottomLeft,
            Point{box.bottomLeft.x, box.topRight.y},
            box.topRight,
            Point{box.topRight.x, box.bottomLeft.y}};
    BoundingBox result;
    bool first = true;
    for (const Point& point : points) {
        const Point transformed = TransformExactPoint(point, anchor, transform_id);
        if (first) {
            result.bottomLeft = transformed;
            result.topRight = transformed;
            first = false;
        } else {
            result.bottomLeft.x = std::min(result.bottomLeft.x, transformed.x);
            result.bottomLeft.y = std::min(result.bottomLeft.y, transformed.y);
            result.topRight.x = std::max(result.topRight.x, transformed.x);
            result.topRight.y = std::max(result.topRight.y, transformed.y);
        }
    }
    return result;
}

BoundingBox NormalizeBox(BoundingBox box) {
    if (box.bottomLeft.x > box.topRight.x) {
        std::swap(box.bottomLeft.x, box.topRight.x);
    }
    if (box.bottomLeft.y > box.topRight.y) {
        std::swap(box.bottomLeft.y, box.topRight.y);
    }
    return box;
}

BoundingBox IntersectBoxes(const BoundingBox& lhs, const BoundingBox& rhs) {
    return {
            {std::max(lhs.bottomLeft.x, rhs.bottomLeft.x),
             std::max(lhs.bottomLeft.y, rhs.bottomLeft.y)},
            {std::min(lhs.topRight.x, rhs.topRight.x),
             std::min(lhs.topRight.y, rhs.topRight.y)}};
}

bool BoxHasArea(const BoundingBox& box) {
    return box.bottomLeft.x < box.topRight.x &&
           box.bottomLeft.y < box.topRight.y;
}

ExactToken BoxToExactToken(const BoundingBox& box,
                           uint8_t layer,
                           const Point& local_anchor) {
    return {
            layer,
            box.bottomLeft.x - local_anchor.x,
            box.bottomLeft.y - local_anchor.y,
            box.topRight.x - local_anchor.x,
            box.topRight.y - local_anchor.y};
}

std::vector<ExactTransformFlex> BuildEdgeMoveFlexSignatures(
        const EdgeMoveSpec& edge_move_spec,
        const BoundingBox& marker,
        uint8_t layer) {
    std::vector<ExactTransformFlex> flex_signatures(8);
    if (!edge_move_spec.Enabled()) {
        return flex_signatures;
    }

    const Point transform_anchor = marker.bottomLeft;
    for (uint16_t transform_id = 0; transform_id < 8; ++transform_id) {
        const BoundingBox transformed_marker =
                TransformExactBox(marker, transform_anchor, transform_id);
        for (const EdgeMovePolygon& move_polygon : edge_move_spec.polygons) {
            for (const EdgeMoveRegion& region : move_polygon.flexible_regions) {
                BoundingBox transformed_region =
                        NormalizeBox(TransformExactBox(region.box, transform_anchor, transform_id));
                transformed_region = IntersectBoxes(transformed_region, transformed_marker);
                if (!BoxHasArea(transformed_region)) {
                    continue;
                }
                flex_signatures[transform_id].tokens.push_back(
                        BoxToExactToken(
                                transformed_region, layer,
                                transformed_marker.bottomLeft));
            }
        }
    }
    return flex_signatures;
}

uint64_t MixExactToken(uint64_t hash, const ExactToken& token) {
    auto mix_value = [&hash](uint64_t value) {
        hash ^= value;
        hash *= 1099511628211ULL;
    };
    mix_value(token.layer);
    mix_value(static_cast<uint32_t>(token.x0));
    mix_value(static_cast<uint32_t>(token.y0));
    mix_value(static_cast<uint32_t>(token.x1));
    mix_value(static_cast<uint32_t>(token.y1));
    return hash;
}

ExactSignature BuildExactSignature(std::vector<ExactToken>&& tokens) {
    std::vector<ExactToken> canonical;
    std::unordered_set<uint8_t> layers;
    for (const ExactToken& token : tokens) {
        if (token.x0 < token.x1 && token.y0 < token.y1) {
            layers.insert(token.layer);
        }
    }

    for (uint8_t layer : layers) {
        std::vector<int32_t> xs;
        for (const ExactToken& token : tokens) {
            if (token.layer == layer && token.x0 < token.x1 && token.y0 < token.y1) {
                xs.push_back(token.x0);
                xs.push_back(token.x1);
            }
        }
        std::sort(xs.begin(), xs.end());
        xs.erase(std::unique(xs.begin(), xs.end()), xs.end());

        for (size_t xi = 0; xi + 1 < xs.size(); ++xi) {
            const int32_t x0 = xs[xi];
            const int32_t x1 = xs[xi + 1];
            if (x0 >= x1) {
                continue;
            }

            std::vector<std::pair<int32_t, int32_t>> intervals;
            for (const ExactToken& token : tokens) {
                if (token.layer != layer || token.x0 > x0 || token.x1 < x1) {
                    continue;
                }
                intervals.push_back({token.y0, token.y1});
            }
            if (intervals.empty()) {
                continue;
            }
            std::sort(intervals.begin(), intervals.end());

            int32_t current_y0 = intervals.front().first;
            int32_t current_y1 = intervals.front().second;
            for (size_t i = 1; i < intervals.size(); ++i) {
                if (intervals[i].first <= current_y1) {
                    current_y1 = std::max(current_y1, intervals[i].second);
                    continue;
                }
                if (current_y0 < current_y1) {
                    canonical.push_back({layer, x0, current_y0, x1, current_y1});
                }
                current_y0 = intervals[i].first;
                current_y1 = intervals[i].second;
            }
            if (current_y0 < current_y1) {
                canonical.push_back({layer, x0, current_y0, x1, current_y1});
            }
        }
    }

    tokens = std::move(canonical);
    std::sort(tokens.begin(), tokens.end(), ExactTokenLess);

    ExactSignature signature;
    signature.count = tokens.size();
    for (const ExactToken& token : tokens) {
        signature.hash = MixExactToken(signature.hash, token);
    }
    signature.tokens = std::move(tokens);
    return signature;
}

void AddClippedEdgeToken(const Point& a,
                         const Point& b,
                         uint8_t layer,
                         const BoundingBox& clip_box,
                         const Point& local_anchor,
                         std::vector<ExactToken>& tokens) {
    if (a.x != b.x && a.y != b.y) {
        return;
    }

    int32_t x0 = a.x;
    int32_t y0 = a.y;
    int32_t x1 = b.x;
    int32_t y1 = b.y;
    if (x0 == x1) {
        if (x0 < clip_box.bottomLeft.x || x0 > clip_box.topRight.x) {
            return;
        }
        if (y0 > y1) std::swap(y0, y1);
        y0 = std::max(y0, clip_box.bottomLeft.y);
        y1 = std::min(y1, clip_box.topRight.y);
        if (y0 >= y1) {
            return;
        }
    } else {
        if (y0 < clip_box.bottomLeft.y || y0 > clip_box.topRight.y) {
            return;
        }
        if (x0 > x1) std::swap(x0, x1);
        x0 = std::max(x0, clip_box.bottomLeft.x);
        x1 = std::min(x1, clip_box.topRight.x);
        if (x0 >= x1) {
            return;
        }
    }

    ExactToken token;
    token.layer = layer;
    token.x0 = x0 - local_anchor.x;
    token.y0 = y0 - local_anchor.y;
    token.x1 = x1 - local_anchor.x;
    token.y1 = y1 - local_anchor.y;
    if (token.x0 > token.x1 || (token.x0 == token.x1 && token.y0 > token.y1)) {
        std::swap(token.x0, token.x1);
        std::swap(token.y0, token.y1);
    }
    tokens.push_back(token);
}

std::vector<ExactToken> PolygonToSlabTokens(const Polygon& polygon,
                                            const BoundingBox& clip_box,
                                            const Point& local_anchor) {
    std::vector<int32_t> xs;
    xs.push_back(clip_box.bottomLeft.x);
    xs.push_back(clip_box.topRight.x);
    for (const Point& point : polygon.points) {
        if (point.x > clip_box.bottomLeft.x && point.x < clip_box.topRight.x) {
            xs.push_back(point.x);
        }
    }
    std::sort(xs.begin(), xs.end());
    xs.erase(std::unique(xs.begin(), xs.end()), xs.end());

    std::vector<ExactToken> tokens;
    const size_t n = polygon.points.size();
    for (size_t xi = 0; xi + 1 < xs.size(); ++xi) {
        const int32_t x0 = xs[xi];
        const int32_t x1 = xs[xi + 1];
        if (x0 >= x1) {
            continue;
        }
        const double x_mid = (static_cast<double>(x0) + static_cast<double>(x1)) * 0.5;
        std::vector<std::pair<int32_t, int32_t>> events;
        for (size_t i = 0; i < n; ++i) {
            const Point& a = polygon.points[i];
            const Point& b = polygon.points[(i + 1) % n];
            if (a.x == b.x) {
                continue;
            }
            const int32_t edge_min_x = std::min(a.x, b.x);
            const int32_t edge_max_x = std::max(a.x, b.x);
            if (x_mid < edge_min_x || x_mid >= edge_max_x) {
                continue;
            }
            const double t = (x_mid - static_cast<double>(a.x)) /
                             (static_cast<double>(b.x) - static_cast<double>(a.x));
            const double y = static_cast<double>(a.y) +
                             t * (static_cast<double>(b.y) - static_cast<double>(a.y));
            events.push_back({
                    static_cast<int32_t>(std::llround(y)),
                    b.x > a.x ? 1 : -1});
        }
        if (events.empty()) {
            continue;
        }
        std::sort(events.begin(), events.end());

        int32_t previous_y = events.front().first;
        int winding = 0;
        size_t event_index = 0;
        while (event_index < events.size()) {
            const int32_t current_y = events[event_index].first;
            if (winding != 0) {
                int32_t y0 = std::max(previous_y, clip_box.bottomLeft.y);
                int32_t y1 = std::min(current_y, clip_box.topRight.y);
                if (y0 < y1) {
                    tokens.push_back({
                            polygon.layerIdx,
                            x0 - local_anchor.x,
                            y0 - local_anchor.y,
                            x1 - local_anchor.x,
                            y1 - local_anchor.y});
                }
            }

            int delta = 0;
            while (event_index < events.size() &&
                   events[event_index].first == current_y) {
                delta += events[event_index].second;
                ++event_index;
            }
            winding += delta;
            previous_y = current_y;

            if (previous_y >= clip_box.topRight.y) {
                break;
            }
        }
        if (winding != 0) {
            int32_t y0 = std::max(previous_y, clip_box.bottomLeft.y);
            int32_t y1 = clip_box.topRight.y;
            if (y0 >= y1) {
                continue;
            }
            tokens.push_back({
                    polygon.layerIdx,
                    x0 - local_anchor.x,
                    y0 - local_anchor.y,
                    x1 - local_anchor.x,
                    y1 - local_anchor.y});
        }
    }
    return tokens;
}

std::vector<ExactSignature> BuildPatternExactSignatures(
        const std::vector<Polygon>& pattern_polygons,
        const BoundingBox& marker,
        bool reverse_pattern) {
    std::vector<ExactSignature> signatures(8);
    const Point transform_anchor = marker.bottomLeft;

    for (uint16_t transform_id = 0; transform_id < 8; ++transform_id) {
        const BoundingBox transformed_marker =
                TransformExactBox(marker, transform_anchor, transform_id);
        std::vector<ExactToken> tokens;
        for (Polygon polygon : pattern_polygons) {
            if (reverse_pattern) {
                std::reverse(polygon.points.begin(), polygon.points.end());
            }
            for (Point& point : polygon.points) {
                point = TransformExactPoint(point, transform_anchor, transform_id);
            }
            if (transform_id >= 4) {
                std::reverse(polygon.points.begin(), polygon.points.end());
            }

            std::vector<ExactToken> polygon_tokens =
                    PolygonToSlabTokens(polygon, transformed_marker,
                                        transformed_marker.bottomLeft);
            tokens.insert(tokens.end(), polygon_tokens.begin(), polygon_tokens.end());
        }
        signatures[transform_id] = BuildExactSignature(std::move(tokens));
    }
    return signatures;
}

bool BoundingBoxesIntersect(const BoundingBox& lhs, const BoundingBox& rhs);
inline void AppendClippedRectangleToken(const ExactLayoutPolygon& layout_polygon,
                                        const BoundingBox& clip_box,
                                        const Point& local_anchor,
                                        std::vector<ExactToken>& tokens);
std::vector<ExactToken> GdstkPolygonToSlabTokens(const gdstk::Polygon& polygon,
                                                 uint8_t layer,
                                                 const BoundingBox& clip_box,
                                                 const Point& local_anchor);

bool BoundingBoxesIntersect(const BoundingBox& lhs, const BoundingBox& rhs) {
    return lhs.bottomLeft.x < rhs.topRight.x && lhs.topRight.x > rhs.bottomLeft.x &&
           lhs.bottomLeft.y < rhs.topRight.y && lhs.topRight.y > rhs.bottomLeft.y;
}


inline void AppendClippedRectangleToken(const ExactLayoutPolygon& layout_polygon,
                                        const BoundingBox& clip_box,
                                        const Point& local_anchor,
                                        std::vector<ExactToken>& tokens) {
    const BoundingBox clipped = IntersectBoxes(layout_polygon.box, clip_box);
    if (!BoxHasArea(clipped)) {
        return;
    }
    tokens.push_back(BoxToExactToken(
            clipped, layout_polygon.layer, local_anchor));
}


std::vector<ExactToken> GdstkPolygonToSlabTokens(const gdstk::Polygon& polygon,
                                                 uint8_t layer,
                                                 const BoundingBox& clip_box,
                                                 const Point& local_anchor) {
    std::vector<int32_t> xs;
    xs.push_back(clip_box.bottomLeft.x);
    xs.push_back(clip_box.topRight.x);
    for (uint64_t i = 0; i < polygon.point_array.count; ++i) {
        const int32_t x = RoundGdsCoord(polygon.point_array[i].x);
        if (x > clip_box.bottomLeft.x && x < clip_box.topRight.x) {
            xs.push_back(x);
        }
    }
    std::sort(xs.begin(), xs.end());
    xs.erase(std::unique(xs.begin(), xs.end()), xs.end());

    std::vector<ExactToken> tokens;
    const uint64_t n = polygon.point_array.count;
    for (size_t xi = 0; xi + 1 < xs.size(); ++xi) {
        const int32_t x0 = xs[xi];
        const int32_t x1 = xs[xi + 1];
        if (x0 >= x1) {
            continue;
        }
        const double x_mid = (static_cast<double>(x0) + static_cast<double>(x1)) * 0.5;
        std::vector<std::pair<int32_t, int32_t>> events;
        for (uint64_t i = 0; i < n; ++i) {
            const gdstk::Vec2& a = polygon.point_array[i];
            const gdstk::Vec2& b = polygon.point_array[(i + 1) % n];
            if (a.x == b.x) {
                continue;
            }
            const int32_t ax = RoundGdsCoord(a.x);
            const int32_t ay = RoundGdsCoord(a.y);
            const int32_t bx = RoundGdsCoord(b.x);
            const int32_t by = RoundGdsCoord(b.y);
            const int32_t edge_min_x = std::min(ax, bx);
            const int32_t edge_max_x = std::max(ax, bx);
            if (x_mid < edge_min_x || x_mid >= edge_max_x) {
                continue;
            }
            const double t = (x_mid - static_cast<double>(ax)) /
                             (static_cast<double>(bx) - static_cast<double>(ax));
            const double y = static_cast<double>(ay) +
                             t * (static_cast<double>(by) - static_cast<double>(ay));
            events.push_back({
                    static_cast<int32_t>(std::llround(y)),
                    bx > ax ? 1 : -1});
        }
        if (events.empty()) {
            continue;
        }
        std::sort(events.begin(), events.end());

        int32_t previous_y = events.front().first;
        int winding = 0;
        size_t event_index = 0;
        while (event_index < events.size()) {
            const int32_t current_y = events[event_index].first;
            if (winding != 0) {
                int32_t y0 = std::max(previous_y, clip_box.bottomLeft.y);
                int32_t y1 = std::min(current_y, clip_box.topRight.y);
                if (y0 < y1) {
                    tokens.push_back({
                            layer,
                            x0 - local_anchor.x,
                            y0 - local_anchor.y,
                            x1 - local_anchor.x,
                            y1 - local_anchor.y});
                }
            }

            int delta = 0;
            while (event_index < events.size() &&
                   events[event_index].first == current_y) {
                delta += events[event_index].second;
                ++event_index;
            }
            winding += delta;
            previous_y = current_y;

            if (previous_y >= clip_box.topRight.y) {
                break;
            }
        }
        if (winding != 0) {
            int32_t y0 = std::max(previous_y, clip_box.bottomLeft.y);
            int32_t y1 = clip_box.topRight.y;
            if (y0 < y1) {
                tokens.push_back({
                        layer,
                        x0 - local_anchor.x,
                        y0 - local_anchor.y,
                        x1 - local_anchor.x,
                        y1 - local_anchor.y});
            }
        }
    }
    return tokens;
}




std::vector<Point> ExactVerifyCandidateWindows(
        const std::vector<ExactCandidate>& candidates,
        const std::vector<Polygon>& pattern_polygons,
        const std::vector<ExactLayoutPolygon>& layout_polygons,
        const ExactLayoutSpatialIndex* layout_spatial_index,
        const BoundingBox& marker,
        bool reverse_pattern,
        bool allow_boundary_connected_extra,
        const EdgeMoveSpec* edge_move_spec,
        int thread_count) {
    if (candidates.empty()) {
        return {};
    }

    Timer exact_timer;
    const std::vector<ExactSignature> pattern_signatures =
            BuildPatternExactSignatures(pattern_polygons, marker, reverse_pattern);
    const uint8_t pattern_layer =
            pattern_polygons.empty() ? 0 : pattern_polygons.front().layerIdx;
    const std::vector<ExactTransformFlex> flex_signatures =
            edge_move_spec == nullptr
                    ? std::vector<ExactTransformFlex>(8)
                    : BuildEdgeMoveFlexSignatures(
                            *edge_move_spec, marker, pattern_layer);
    std::array<int32_t, 8> transform_widths{};
    std::array<int32_t, 8> transform_heights{};
    const Point marker_anchor = marker.bottomLeft;
    for (uint16_t transform_id = 0; transform_id < 8; ++transform_id) {
        const BoundingBox transformed_marker =
                TransformExactBox(marker, marker_anchor, transform_id);
        const int32_t width = transformed_marker.topRight.x - transformed_marker.bottomLeft.x;
        const int32_t height = transformed_marker.topRight.y - transformed_marker.bottomLeft.y;
        transform_widths[transform_id] = width;
        transform_heights[transform_id] = height;
    }

    std::vector<ExactCandidateWindow> windows;
    windows.reserve(candidates.size() * 8);
    for (size_t i = 0; i < candidates.size(); ++i) {
        const uint16_t transform_mask =
                candidates[i].transform_mask == 0 ? 0x00FFu : candidates[i].transform_mask;
        for (uint16_t transform_id = 0; transform_id < 8; ++transform_id) {
            if ((transform_mask & static_cast<uint16_t>(1u << transform_id)) == 0) {
                continue;
            }
            windows.push_back({
                    i,
                    transform_id,
                    BoundingBox{
                            candidates[i].anchor,
                            Point{
                                    candidates[i].anchor.x + transform_widths[transform_id],
                                    candidates[i].anchor.y + transform_heights[transform_id]}}});
        }
    }
    if (windows.empty()) {
        return {};
    }

    constexpr size_t kTwoDimensionalIndexWindowThreshold = 4096;
    ExactLayoutSpatialIndex upgraded_layout_index;
    const ExactLayoutSpatialIndex* active_layout_spatial_index =
            layout_spatial_index;
    if (layout_spatial_index != nullptr &&
        layout_spatial_index->enabled &&
        !layout_spatial_index->two_dimensional &&
        windows.size() >= kTwoDimensionalIndexWindowThreshold) {
        BoundingBox window_union = windows.front().box;
        for (const ExactCandidateWindow& window : windows) {
            window_union.bottomLeft.x = std::min(
                    window_union.bottomLeft.x, window.box.bottomLeft.x);
            window_union.bottomLeft.y = std::min(
                    window_union.bottomLeft.y, window.box.bottomLeft.y);
            window_union.topRight.x = std::max(
                    window_union.topRight.x, window.box.topRight.x);
            window_union.topRight.y = std::max(
                    window_union.topRight.y, window.box.topRight.y);
        }
        upgraded_layout_index.polygon_ids_by_cell.reserve(
                std::min<size_t>(layout_polygons.size(), 1u << 20));
        for (uint32_t polygon_id = 0; polygon_id < layout_polygons.size(); ++polygon_id) {
            const BoundingBox& poly_box = layout_polygons[polygon_id].box;
            if (!BoundingBoxesIntersect(poly_box, window_union)) {
                continue;
            }
            upgraded_layout_index.AddPolygon2D(polygon_id, poly_box);
        }
        active_layout_spatial_index = &upgraded_layout_index;
    }
    const bool use_layout_spatial_index =
            active_layout_spatial_index != nullptr &&
            active_layout_spatial_index->enabled;
    ExactWindowIndex window_index;
    if (!use_layout_spatial_index) {
        window_index.Build(windows);
    }
    std::vector<std::vector<std::vector<ExactToken>>> thread_window_tokens(
            thread_count, std::vector<std::vector<ExactToken>>(windows.size()));
    uint64_t bbox_tests = 0;
    uint64_t bbox_hits = 0;
    uint64_t scanned_polygons = layout_polygons.size();

    auto process_polygon_window = [&](const ExactLayoutPolygon& layout_polygon,
                                      uint32_t current_window_id,
                                      std::vector<ExactToken>& destination,
                                      uint64_t& local_bbox_tests,
                                      uint64_t& local_bbox_hits) {
        ++local_bbox_tests;
        const BoundingBox& candidate_box = windows[current_window_id].box;
        if (!BoundingBoxesIntersect(layout_polygon.box, candidate_box)) {
            return;
        }
        ++local_bbox_hits;

        if (layout_polygon.is_rectangle) {
            AppendClippedRectangleToken(
                    layout_polygon, candidate_box,
                    candidate_box.bottomLeft, destination);
            return;
        }

        std::vector<ExactToken> local_tokens =
                GdstkPolygonToSlabTokens(
                        *layout_polygon.polygon,
                        layout_polygon.layer,
                        candidate_box,
                        candidate_box.bottomLeft);
        if (local_tokens.empty()) {
            return;
        }

        destination.insert(
                destination.end(), local_tokens.begin(), local_tokens.end());
    };

    if (use_layout_spatial_index) {
        std::vector<uint32_t> window_order(windows.size());
        for (uint32_t i = 0; i < windows.size(); ++i) {
            window_order[i] = i;
        }
        scanned_polygons = 0;

        #pragma omp parallel num_threads(thread_count) reduction(+:bbox_tests, bbox_hits, scanned_polygons)
        {
            const int thread_id = omp_get_thread_num();
            auto& local_window_tokens = thread_window_tokens[thread_id];
            std::vector<uint32_t> seen_polygon(layout_polygons.size(), 0);
            uint32_t seen_stamp = 1;

            #pragma omp for schedule(dynamic, 16)
            for (size_t order_index = 0; order_index < window_order.size(); ++order_index) {
                const uint32_t window_id = window_order[order_index];
                const BoundingBox& candidate_box = windows[window_id].box;
                const int32_t min_x_cell =
                        ExactLayoutSpatialIndex::Cell(candidate_box.bottomLeft.x);
                const int32_t max_x_cell =
                        ExactLayoutSpatialIndex::Cell(candidate_box.topRight.x - 1);
                const int32_t min_y_cell =
                        ExactLayoutSpatialIndex::Cell(candidate_box.bottomLeft.y);
                const int32_t max_y_cell =
                        ExactLayoutSpatialIndex::Cell(candidate_box.topRight.y - 1);

                ++seen_stamp;
                if (seen_stamp == 0) {
                    std::fill(seen_polygon.begin(), seen_polygon.end(), 0);
                    seen_stamp = 1;
                }

                if (active_layout_spatial_index->two_dimensional) {
                    for (int32_t y_cell = min_y_cell; y_cell <= max_y_cell; ++y_cell) {
                        for (int32_t x_cell = min_x_cell;
                             x_cell <= max_x_cell;
                             ++x_cell) {
                            const std::vector<uint32_t>* bucket =
                                    active_layout_spatial_index->Bucket(
                                            x_cell, y_cell);
                            if (bucket == nullptr) {
                                continue;
                            }
                            for (uint32_t poly_id : *bucket) {
                                if (poly_id >= layout_polygons.size() ||
                                    seen_polygon[poly_id] == seen_stamp) {
                                    continue;
                                }
                                seen_polygon[poly_id] = seen_stamp;
                                ++scanned_polygons;
                                process_polygon_window(
                                        layout_polygons[poly_id], window_id,
                                        local_window_tokens[window_id],
                                        bbox_tests, bbox_hits);
                            }
                        }
                    }
                    for (uint32_t poly_id :
                         active_layout_spatial_index->large_polygon_ids) {
                        if (poly_id >= layout_polygons.size() ||
                            seen_polygon[poly_id] == seen_stamp) {
                            continue;
                        }
                        seen_polygon[poly_id] = seen_stamp;
                        ++scanned_polygons;
                        process_polygon_window(
                                layout_polygons[poly_id], window_id,
                                local_window_tokens[window_id],
                                bbox_tests, bbox_hits);
                    }
                } else {
                    for (int32_t x_cell = min_x_cell;
                         x_cell <= max_x_cell;
                         ++x_cell) {
                        const std::vector<uint32_t>* bucket =
                                active_layout_spatial_index->XBucket(x_cell);
                        if (bucket == nullptr) {
                            continue;
                        }
                        for (uint32_t poly_id : *bucket) {
                            if (poly_id >= layout_polygons.size() ||
                                seen_polygon[poly_id] == seen_stamp) {
                                continue;
                            }
                            seen_polygon[poly_id] = seen_stamp;
                            ++scanned_polygons;
                            process_polygon_window(
                                    layout_polygons[poly_id], window_id,
                                    local_window_tokens[window_id],
                                    bbox_tests, bbox_hits);
                        }
                    }
                }
            }
        }
    } else {
        #pragma omp parallel num_threads(thread_count) reduction(+:bbox_tests, bbox_hits)
        {
            const int thread_id = omp_get_thread_num();
            auto& local_window_tokens = thread_window_tokens[thread_id];
            std::vector<uint32_t> seen_window(windows.size(), 0);
            uint32_t seen_stamp = 1;

            #pragma omp for schedule(dynamic, 64)
            for (size_t poly_index = 0; poly_index < layout_polygons.size(); ++poly_index) {
                const ExactLayoutPolygon& layout_polygon = layout_polygons[poly_index];
                const BoundingBox poly_box = layout_polygon.box;
                if (poly_box.bottomLeft.x >= poly_box.topRight.x ||
                    poly_box.bottomLeft.y >= poly_box.topRight.y) {
                    continue;
                }

                ++seen_stamp;
                if (seen_stamp == 0) {
                    std::fill(seen_window.begin(), seen_window.end(), 0);
                    seen_stamp = 1;
                }

                const int32_t min_x_cell = ExactWindowIndex::Cell(poly_box.bottomLeft.x);
                const int32_t max_x_cell = ExactWindowIndex::Cell(poly_box.topRight.x - 1);
                const int32_t min_y_cell = ExactWindowIndex::Cell(poly_box.bottomLeft.y);
                const int32_t max_y_cell = ExactWindowIndex::Cell(poly_box.topRight.y - 1);
                for (int32_t y_cell = min_y_cell; y_cell <= max_y_cell; ++y_cell) {
                    for (int32_t x_cell = min_x_cell; x_cell <= max_x_cell; ++x_cell) {
                        const auto cell_it = window_index.window_ids_by_cell.find(
                                ExactWindowIndex::Key(x_cell, y_cell));
                        if (cell_it == window_index.window_ids_by_cell.end()) {
                            continue;
                        }

                        for (uint32_t current_window_id : cell_it->second) {
                            if (seen_window[current_window_id] == seen_stamp) {
                                continue;
                            }
                            seen_window[current_window_id] = seen_stamp;
                            process_polygon_window(
                                    layout_polygon, current_window_id,
                                    local_window_tokens[current_window_id],
                                    bbox_tests, bbox_hits);
                        }
                    }
                }
            }
        }
    }

    std::vector<std::vector<ExactToken>> window_tokens(windows.size());
    for (auto& local_window_tokens : thread_window_tokens) {
        for (size_t window_id = 0; window_id < windows.size(); ++window_id) {
            auto& source = local_window_tokens[window_id];
            if (source.empty()) {
                continue;
            }
            auto& destination = window_tokens[window_id];
            destination.insert(destination.end(), source.begin(), source.end());
        }
    }

    std::vector<uint64_t> window_hashes(windows.size(), 0);
    #pragma omp parallel for num_threads(thread_count) schedule(dynamic, 64)
    for (size_t window_index = 0; window_index < windows.size(); ++window_index) {
        std::vector<ExactToken>& tokens = window_tokens[window_index];
        std::sort(tokens.begin(), tokens.end(), ExactTokenLess);
        window_hashes[window_index] =
                HashSortedExactTokens(tokens, windows[window_index].transform_id);
    }

    std::unordered_map<uint64_t, std::vector<size_t>> group_buckets;
    group_buckets.reserve(windows.size() * 2 + 1);
    std::vector<ExactWindowGroup> window_groups;
    window_groups.reserve(windows.size());
    for (size_t window_index = 0; window_index < windows.size(); ++window_index) {
        const uint64_t hash = window_hashes[window_index];
        std::vector<size_t>& bucket = group_buckets[hash];
        size_t matched_group = std::numeric_limits<size_t>::max();
        for (size_t group_id : bucket) {
            const size_t representative = window_groups[group_id].representative;
            if (windows[representative].transform_id ==
                        windows[window_index].transform_id &&
                ExactTokensIdenticalSorted(
                        window_tokens[representative],
                        window_tokens[window_index])) {
                matched_group = group_id;
                break;
            }
        }
        if (matched_group == std::numeric_limits<size_t>::max()) {
            matched_group = window_groups.size();
            bucket.push_back(matched_group);
            window_groups.push_back({window_index, {}});
        }
        window_groups[matched_group].windows.push_back(window_index);
    }

    std::vector<uint8_t> group_matched(window_groups.size(), 0);
    #pragma omp parallel num_threads(thread_count)
    {
        #pragma omp for schedule(dynamic, 64)
        for (size_t group_index = 0; group_index < window_groups.size(); ++group_index) {
            const size_t window_index = window_groups[group_index].representative;
            const ExactSignature& expected =
                    pattern_signatures[windows[window_index].transform_id];
            std::vector<ExactToken>& tokens = window_tokens[window_index];
            if (ExactTokensIdenticalSorted(tokens, expected.tokens)) {
                group_matched[group_index] = 1;
                continue;
            }

            ExactSignature observed =
                    BuildExactSignature(std::move(tokens));

            const ExactCandidateWindow& window = windows[window_index];
            const int32_t window_width =
                    window.box.topRight.x - window.box.bottomLeft.x;
            const int32_t window_height =
                    window.box.topRight.y - window.box.bottomLeft.y;
            bool matched = false;
            if (edge_move_spec != nullptr && edge_move_spec->Enabled()) {
                matched = ExactTokensMatchEdgeMoveWindow(
                        observed.tokens,
                        expected.tokens,
                        flex_signatures[window.transform_id].tokens,
                        window_width, window_height);
            } else if (allow_boundary_connected_extra) {
                matched = ExactSignaturesIdentical(observed, expected) ||
                          ExactTokensMatchClipWindow(
                                  observed.tokens, expected.tokens,
                                  flex_signatures[window.transform_id].tokens,
                                  window_width, window_height);
            } else {
                matched = ExactSignaturesIdentical(observed, expected) ||
                          ExactTokensEqualGeometry(observed.tokens, expected.tokens);
            }
            if (matched) {
                group_matched[group_index] = 1;
            }
        }

    }

    std::vector<Point> verified;
    for (size_t group_index = 0; group_index < window_groups.size(); ++group_index) {
        if (group_matched[group_index] == 0) {
            continue;
        }
        for (size_t window_index : window_groups[group_index].windows) {
            verified.push_back(candidates[windows[window_index].candidate_index].anchor);
        }
    }

    std::sort(verified.begin(), verified.end(), [](const Point& lhs, const Point& rhs) {
        return lhs.x < rhs.x || (lhs.x == rhs.x && lhs.y < rhs.y);
    });
    verified.erase(std::unique(verified.begin(), verified.end(),
                               [](const Point& lhs, const Point& rhs) {
                                   return lhs.x == rhs.x && lhs.y == rhs.y;
                               }),
                   verified.end());

    std::cout << "Exact candidate-window verification scanned "
              << scanned_polygons << " layout polygons, tested "
              << bbox_tests << " polygon-candidate boxes, hit "
              << bbox_hits << " overlaps across " << windows.size()
              << " transform windows in "
              << exact_timer.elapsed_seconds() << " sec.\n";
    return verified;
}
