#ifndef HASH_H
#define HASH_H

#include <array>
#include <cstdint>
#include <iostream>
#include <iomanip>
#include <sstream>
#include <unordered_map>
#include "absl/container/flat_hash_map.h"
#include <vector>

#include <omp.h>

#include "polygon.h"

class FeatureMask {
public:
    FeatureMask() = default;
    explicit FeatureMask(uint64_t low_bits) : low_bits_(low_bits) {}

    static FeatureMask Bit(uint16_t feature_id) {
        FeatureMask mask;
        mask.Set(feature_id);
        return mask;
    }

    void Set(uint16_t feature_id) {
        if (feature_id < 64) {
            low_bits_ |= (uint64_t{1} << feature_id);
            return;
        }

        const size_t extra_index = feature_id / 64 - 1;
        if (extra_bits_.size() <= extra_index) {
            extra_bits_.resize(extra_index + 1, 0);
        }
        extra_bits_[extra_index] |= (uint64_t{1} << (feature_id % 64));
    }

    FeatureMask& operator|=(const FeatureMask& other) {
        low_bits_ |= other.low_bits_;
        if (extra_bits_.size() < other.extra_bits_.size()) {
            extra_bits_.resize(other.extra_bits_.size(), 0);
        }
        for (size_t i = 0; i < other.extra_bits_.size(); ++i) {
            extra_bits_[i] |= other.extra_bits_[i];
        }
        return *this;
    }

    bool ContainsAll(const FeatureMask& required) const {
        if ((low_bits_ & required.low_bits_) != required.low_bits_) {
            return false;
        }
        for (size_t i = 0; i < required.extra_bits_.size(); ++i) {
            const uint64_t current = i < extra_bits_.size() ? extra_bits_[i] : 0;
            if ((current & required.extra_bits_[i]) != required.extra_bits_[i]) {
                return false;
            }
        }
        return true;
    }

    bool Test(uint16_t feature_id) const {
        if (feature_id < 64) {
            return (low_bits_ & (uint64_t{1} << feature_id)) != 0;
        }

        const size_t extra_index = feature_id / 64 - 1;
        if (extra_index >= extra_bits_.size()) {
            return false;
        }
        return (extra_bits_[extra_index] & (uint64_t{1} << (feature_id % 64))) != 0;
    }

    uint32_t Count() const {
        uint32_t count = static_cast<uint32_t>(__builtin_popcountll(low_bits_));
        for (uint64_t bits : extra_bits_) {
            count += static_cast<uint32_t>(__builtin_popcountll(bits));
        }
        return count;
    }

    void Clear() {
        low_bits_ = 0;
        extra_bits_.clear();
    }

    std::string ToHexString() const {
        std::ostringstream stream;
        stream << std::hex;

        size_t last_word = extra_bits_.size();
        while (last_word > 0 && extra_bits_[last_word - 1] == 0) {
            --last_word;
        }

        if (last_word == 0) {
            stream << low_bits_;
            return stream.str();
        }

        stream << extra_bits_[last_word - 1];
        for (size_t i = last_word - 1; i > 0; --i) {
            stream << std::setw(16) << std::setfill('0') << extra_bits_[i - 1];
        }
        stream << std::setw(16) << std::setfill('0') << low_bits_;
        return stream.str();
    }

private:
    uint64_t low_bits_ = 0;
    std::vector<uint64_t> extra_bits_;
};

inline FeatureMask FeatureBit(uint16_t feature_id) {
    return FeatureMask::Bit(feature_id);
}

inline std::ostream& operator<<(std::ostream& os, const FeatureMask& mask) {
    os << mask.ToHexString();
    return os;
}

struct AnchorCandidate {
    Point p;
    uint16_t transform_mask = 0;
};

struct DirectHashNode {
    uint32_t valid;
    uint32_t n;
    FeatureMask mask;
    Point p;
    uint16_t transform_mask;
    DirectHashNode(uint32_t valid,
                   uint32_t n,
                   const FeatureMask& mask,
                   Point p,
                   uint16_t transform_mask)
        : valid(valid), n(n), mask(mask), p(p), transform_mask(transform_mask) {}
};

class DirectHash {
public:
    static constexpr int SHARD_BITS = 8;
    static constexpr int SHARD_COUNT = 1 << SHARD_BITS;
    static constexpr int SHARD_MASK = SHARD_COUNT - 1;

    struct Shard {
        absl::flat_hash_map<uint64_t, DirectHashNode> map;
        omp_lock_t lock;
        char padding[64];
    };

    DirectHash(const BoundingBox& area, const BoundingBox& patternArea) {
        (void)area;
        (void)patternArea;
        use_locks_ = omp_get_max_threads() > 1;
        shards.resize(SHARD_COUNT);
        for (int i = 0; i < SHARD_COUNT; ++i) {
            omp_init_lock(&shards[i].lock);
            shards[i].map.reserve(1024);
        }
    }

    ~DirectHash() {
        for (int i = 0; i < SHARD_COUNT; ++i) {
            omp_destroy_lock(&shards[i].lock);
        }
    }

    bool CheckExist_unsafe(int32_t x, int32_t y, const FeatureMask& feature_bit) {
        const uint64_t key = encode(x, y);
        Shard& shard = shards[get_shard_index(key)];
        auto it = shard.map.find(key);
        if (it == shard.map.end() || it->second.valid == 0) {
            return false;
        }
        ++it->second.n;
        it->second.mask |= feature_bit;
        return true;
    }

    void Reserve(size_t estimated_entries) {
        size_t per_shard = estimated_entries / SHARD_COUNT + 1;
        for (auto& shard : shards) {
            shard.map.reserve(per_shard);
        }
    }

    inline static uint64_t encode(int32_t x, int32_t y) {
        return (static_cast<uint64_t>(static_cast<uint32_t>(x)) << 32) |
               static_cast<uint32_t>(y);
    }

    inline static int get_shard_index(uint64_t key) {
        uint64_t hash = key ^ (key >> 32);
        return hash & SHARD_MASK;
    }

    void SetVoteMap(const std::vector<Point>& validAnchor) {
        Clear();
        for (const Point& p : validAnchor) {
            const uint64_t key = encode(p.x, p.y);
            shards[get_shard_index(key)].map.emplace(
                    key, DirectHashNode{1, 0, FeatureMask{}, p, 0xFFFF});
        }
    }

    void SetVoteMap(const std::vector<AnchorCandidate>& validAnchor) {
        Clear();
        for (const AnchorCandidate& candidate : validAnchor) {
            const uint64_t key = encode(candidate.p.x, candidate.p.y);
            shards[get_shard_index(key)].map.emplace(key, DirectHashNode{
                    1, 0, FeatureMask{}, candidate.p, candidate.transform_mask});
        }
    }

    bool CheckExist(int32_t x, int32_t y) {
        return CheckExist(x, y, FeatureMask{});
    }

    bool CheckExist(int32_t x, int32_t y, const FeatureMask& feature_bit) {
        const uint64_t key = encode(x, y);
        Shard& shard = shards[get_shard_index(key)];
        auto it = shard.map.find(key);
        if (it == shard.map.end() || it->second.valid == 0) {
            return false;
        }

        if (!use_locks_) {
            ++it->second.n;
            it->second.mask |= feature_bit;
            return true;
        }

        omp_set_lock(&shard.lock);
        it = shard.map.find(key);
        if (it == shard.map.end() || it->second.valid == 0) {
            omp_unset_lock(&shard.lock);
            return false;
        }
        ++it->second.n;
        it->second.mask |= feature_bit;
        omp_unset_lock(&shard.lock);
        return true;
    }

    void Clear() {
        if (!use_locks_) {
            for (Shard& shard : shards) {
                shard.map.clear();
            }
            return;
        }

        #pragma omp parallel for
        for (int i = 0; i < SHARD_COUNT; ++i) {
            shards[i].map.clear();
        }
    }

    void UpdateMap(int n) {
        if (!use_locks_) {
            for (Shard& shard : shards) {
                auto& map = shard.map;
                for (auto it = map.begin(); it != map.end();) {
                    if (it->second.n >= static_cast<uint32_t>(n)) {
                        it->second.n = 0;
                        ++it;
                    } else {
                        auto to_erase = it++; map.erase(to_erase);
                    }
                }
            }
            return;
        }

        #pragma omp parallel for
        for (int i = 0; i < SHARD_COUNT; ++i) {
            auto& map = shards[i].map;
            for (auto it = map.begin(); it != map.end();) {
                if (it->second.n >= static_cast<uint32_t>(n)) {
                    it->second.n = 0;
                    ++it;
                } else {
                    auto to_erase = it++; map.erase(to_erase);
                }
            }
        }
    }

    void UpdateMap(const FeatureMask& required_mask) {
        if (!use_locks_) {
            for (Shard& shard : shards) {
                auto& map = shard.map;
                for (auto it = map.begin(); it != map.end();) {
                    if (it->second.valid != 0 && it->second.mask.ContainsAll(required_mask)) {
                        it->second.n = 0;
                        it->second.mask.Clear();
                        ++it;
                    } else {
                        auto to_erase = it++; map.erase(to_erase);
                    }
                }
            }
            return;
        }

        #pragma omp parallel for
        for (int i = 0; i < SHARD_COUNT; ++i) {
            auto& map = shards[i].map;
            for (auto it = map.begin(); it != map.end();) {
                if (it->second.valid != 0 && it->second.mask.ContainsAll(required_mask)) {
                    it->second.n = 0;
                    it->second.mask.Clear();
                    ++it;
                } else {
                    auto to_erase = it++; map.erase(to_erase);
                }
            }
        }
    }

    void UpdateMap(const std::vector<FeatureMask>& required_masks) {
        if (!use_locks_) {
            for (Shard& shard : shards) {
                auto& map = shard.map;
                for (auto it = map.begin(); it != map.end();) {
                    const uint16_t matched_transforms = MatchingTransformBits(
                            it->second.mask, required_masks, it->second.transform_mask);
                    if (it->second.valid != 0 && matched_transforms != 0) {
                        it->second.transform_mask = matched_transforms;
                        it->second.n = 0;
                        it->second.mask.Clear();
                        ++it;
                    } else {
                        auto to_erase = it++; map.erase(to_erase);
                    }
                }
            }
            return;
        }

        #pragma omp parallel for
        for (int i = 0; i < SHARD_COUNT; ++i) {
            auto& map = shards[i].map;
            for (auto it = map.begin(); it != map.end();) {
                const uint16_t matched_transforms = MatchingTransformBits(
                        it->second.mask, required_masks, it->second.transform_mask);
                if (it->second.valid != 0 && matched_transforms != 0) {
                    it->second.transform_mask = matched_transforms;
                    it->second.n = 0;
                    it->second.mask.Clear();
                    ++it;
                } else {
                    auto to_erase = it++; map.erase(to_erase);
                }
            }
        }
    }

    std::vector<Point> GetValidAnchor(int n) {
        std::vector<Point> validAnchor;
        if (!use_locks_) {
            for (const Shard& shard : shards) {
                for (const auto& [key, node] : shard.map) {
                    if (node.n >= static_cast<uint32_t>(n)) {
                        validAnchor.push_back(node.p);
                    }
                }
            }
            return validAnchor;
        }

        #pragma omp parallel for
        for (int i = 0; i < SHARD_COUNT; ++i) {
            std::vector<Point> local;
            for (const auto& [key, node] : shards[i].map) {
                if (node.n >= static_cast<uint32_t>(n)) {
                    local.push_back(node.p);
                }
            }
            if (!local.empty()) {
                #pragma omp critical
                {
                    validAnchor.insert(validAnchor.end(), local.begin(), local.end());
                }
            }
        }
        return validAnchor;
    }

    std::vector<Point> GetValidAnchor(const FeatureMask& required_mask) {
        std::vector<Point> validAnchor;
        if (!use_locks_) {
            for (const Shard& shard : shards) {
                for (const auto& [key, node] : shard.map) {
                    if (node.valid != 0 && node.mask.ContainsAll(required_mask)) {
                        validAnchor.push_back(node.p);
                    }
                }
            }
            return validAnchor;
        }

        #pragma omp parallel for
        for (int i = 0; i < SHARD_COUNT; ++i) {
            std::vector<Point> local;
            for (const auto& [key, node] : shards[i].map) {
                if (node.valid != 0 && node.mask.ContainsAll(required_mask)) {
                    local.push_back(node.p);
                }
            }
            if (!local.empty()) {
                #pragma omp critical
                {
                    validAnchor.insert(validAnchor.end(), local.begin(), local.end());
                }
            }
        }
        return validAnchor;
    }

    std::vector<Point> GetValidAnchor(const std::vector<FeatureMask>& required_masks) {
        std::vector<Point> validAnchor;
        if (!use_locks_) {
            for (const Shard& shard : shards) {
                for (const auto& [key, node] : shard.map) {
                    if (node.valid != 0 &&
                        MatchingTransformBits(node.mask, required_masks, node.transform_mask) != 0) {
                        validAnchor.push_back(node.p);
                    }
                }
            }
            return validAnchor;
        }

        #pragma omp parallel for
        for (int i = 0; i < SHARD_COUNT; ++i) {
            std::vector<Point> local;
            for (const auto& [key, node] : shards[i].map) {
                if (node.valid != 0 &&
                    MatchingTransformBits(node.mask, required_masks, node.transform_mask) != 0) {
                    local.push_back(node.p);
                }
            }
            if (!local.empty()) {
                #pragma omp critical
                {
                    validAnchor.insert(validAnchor.end(), local.begin(), local.end());
                }
            }
        }
        return validAnchor;
    }

    std::vector<AnchorCandidate> GetValidAnchorCandidates(int n) {
        std::vector<AnchorCandidate> validAnchor;
        if (!use_locks_) {
            for (const Shard& shard : shards) {
                for (const auto& [key, node] : shard.map) {
                    (void)key;
                    if (node.n >= static_cast<uint32_t>(n)) {
                        validAnchor.push_back({node.p, node.transform_mask});
                    }
                }
            }
            return validAnchor;
        }

        #pragma omp parallel for
        for (int i = 0; i < SHARD_COUNT; ++i) {
            std::vector<AnchorCandidate> local;
            for (const auto& [key, node] : shards[i].map) {
                (void)key;
                if (node.n >= static_cast<uint32_t>(n)) {
                    local.push_back({node.p, node.transform_mask});
                }
            }
            if (!local.empty()) {
                #pragma omp critical
                {
                    validAnchor.insert(validAnchor.end(), local.begin(), local.end());
                }
            }
        }
        return validAnchor;
    }

    std::vector<AnchorCandidate> GetValidAnchorCandidates(
            const std::vector<FeatureMask>& required_masks) {
        std::vector<AnchorCandidate> validAnchor;
        if (!use_locks_) {
            for (const Shard& shard : shards) {
                for (const auto& [key, node] : shard.map) {
                    (void)key;
                    const uint16_t transform_bits = MatchingTransformBits(
                            node.mask, required_masks, node.transform_mask);
                    if (node.valid != 0 && transform_bits != 0) {
                        validAnchor.push_back({node.p, transform_bits});
                    }
                }
            }
            return validAnchor;
        }

        #pragma omp parallel for
        for (int i = 0; i < SHARD_COUNT; ++i) {
            std::vector<AnchorCandidate> local;
            for (const auto& [key, node] : shards[i].map) {
                (void)key;
                const uint16_t transform_bits = MatchingTransformBits(
                        node.mask, required_masks, node.transform_mask);
                if (node.valid != 0 && transform_bits != 0) {
                    local.push_back({node.p, transform_bits});
                }
            }
            if (!local.empty()) {
                #pragma omp critical
                {
                    validAnchor.insert(validAnchor.end(), local.begin(), local.end());
                }
            }
        }
        return validAnchor;
    }

    std::vector<AnchorCandidate> GetActiveAnchorCandidates() const {
        std::vector<AnchorCandidate> candidates;
        for (const Shard& shard : shards) {
            for (const auto& [key, node] : shard.map) {
                (void)key;
                if (node.valid != 0) {
                    candidates.push_back({node.p, node.transform_mask});
                }
            }
        }
        return candidates;
    }

    DirectHash(const DirectHash&) = delete;
    DirectHash& operator=(const DirectHash&) = delete;

private:
    static uint16_t MatchingTransformBits(const FeatureMask& current,
                                          const std::vector<FeatureMask>& required_masks,
                                          uint16_t allowed_transforms) {
        uint16_t matched = 0;
        for (size_t transform_id = 0; transform_id < required_masks.size() &&
                                      transform_id < 16; ++transform_id) {
            const uint16_t geometry_id = static_cast<uint16_t>(transform_id % 8);
            const uint16_t geometry_bit = static_cast<uint16_t>(1u << geometry_id);
            if ((allowed_transforms & geometry_bit) == 0 ||
                required_masks[transform_id].Count() == 0) {
                continue;
            }
            if (current.ContainsAll(required_masks[transform_id])) {
                matched |= geometry_bit;
            }
        }
        return matched;
    }

    static bool ContainsAny(const FeatureMask& current,
                            const std::vector<FeatureMask>& required_masks) {
        for (const FeatureMask& required : required_masks) {
            if (required.Count() > 0 && current.ContainsAll(required)) {
                return true;
            }
        }
        return false;
    }

    std::vector<Shard> shards;
    bool use_locks_ = true;
};

class HashAccumulator {
public:
    static constexpr int SHARD_BITS = 8;
    static constexpr int SHARD_COUNT = 1 << SHARD_BITS;
    static constexpr int SHARD_MASK = SHARD_COUNT - 1;

    struct Shard {
        struct VoteState {
            uint32_t count = 0;
            FeatureMask mask;
        };
        absl::flat_hash_map<uint64_t, VoteState> map;
        omp_lock_t lock;
        char padding[64];
    };

    std::vector<Shard> shards;
    BoundingBox mainArea;

    HashAccumulator() {
        use_locks_ = omp_get_max_threads() > 1;
        shards.resize(SHARD_COUNT);
        for (int i = 0; i < SHARD_COUNT; ++i) {
            omp_init_lock(&shards[i].lock);
            shards[i].map.reserve(1024);
        }
    }

    ~HashAccumulator() {
        for (int i = 0; i < SHARD_COUNT; ++i) {
            omp_destroy_lock(&shards[i].lock);
        }
    }

    void SetMainArea(BoundingBox area) {
        mainArea = area;
    }

    void Reserve(size_t estimated_entries) {
        size_t per_shard = estimated_entries / SHARD_COUNT + 1;
        for (auto& shard : shards) {
            shard.map.reserve(per_shard);
        }
    }

    inline static uint64_t encode(int32_t x, int32_t y) {
        return (static_cast<uint64_t>(static_cast<uint32_t>(x)) << 32) |
               static_cast<uint32_t>(y);
    }

    inline static std::pair<int32_t, int32_t> decode(uint64_t key) {
        return {static_cast<int32_t>(static_cast<uint32_t>(key >> 32)),
                static_cast<int32_t>(static_cast<uint32_t>(key & 0xFFFFFFFF))};
    }

    inline int get_shard_index(uint64_t key) const {
        uint64_t hash = key ^ (key >> 32);
        return hash & SHARD_MASK;
    }

    inline void vote(int32_t x, int32_t y, const FeatureMask& feature_bit) {
        uint64_t key = encode(x, y);
        int idx = get_shard_index(key);

        Shard& shard = shards[idx];
        if (!use_locks_) {
            auto& state = shard.map[key];
            ++state.count;
            state.mask |= feature_bit;
            return;
        }

        omp_set_lock(&shard.lock);
        auto& state = shard.map[key];
        ++state.count;
        state.mask |= feature_bit;
        omp_unset_lock(&shard.lock);
    }

    inline void vote_unsafe(int32_t x, int32_t y, const FeatureMask& feature_bit) {
        uint64_t key = encode(x, y);
        auto& state = shards[get_shard_index(key)].map[key];
        ++state.count;
        state.mask |= feature_bit;
    }

    template <typename Callback>
    inline void collect_matches(uint32_t required_votes, Callback callback) {
        if (!use_locks_) {
            for (const Shard& shard : shards) {
                for (const auto& [key, state] : shard.map) {
                    if (state.count >= required_votes) {
                        auto [x, y] = decode(key);
                        callback(x, y);
                    }
                }
            }
            return;
        }

        #pragma omp parallel for
        for (int i = 0; i < SHARD_COUNT; ++i) {
            for (const auto& [key, state] : shards[i].map) {
                if (state.count >= required_votes) {
                    auto [x, y] = decode(key);
                    #pragma omp critical
                    {
                        callback(x, y);
                    }
                }
            }
        }
    }

    template <typename Callback>
    inline void collect_matches(const FeatureMask& required_mask, Callback callback) {
        if (!use_locks_) {
            for (const Shard& shard : shards) {
                for (const auto& [key, state] : shard.map) {
                    if (state.mask.ContainsAll(required_mask)) {
                        auto [x, y] = decode(key);
                        callback(x, y);
                    }
                }
            }
            return;
        }

        #pragma omp parallel for
        for (int i = 0; i < SHARD_COUNT; ++i) {
            for (const auto& [key, state] : shards[i].map) {
                if (state.mask.ContainsAll(required_mask)) {
                    auto [x, y] = decode(key);
                    #pragma omp critical
                    {
                        callback(x, y);
                    }
                }
            }
        }
    }

    template <typename Callback>
    inline void collect_matches(const std::vector<FeatureMask>& required_masks, Callback callback) {
        if (!use_locks_) {
            for (const Shard& shard : shards) {
                for (const auto& [key, state] : shard.map) {
                    bool matched = false;
                    for (const FeatureMask& required : required_masks) {
                        if (required.Count() > 0 && state.mask.ContainsAll(required)) {
                            matched = true;
                            break;
                        }
                    }
                    if (matched) {
                        auto [x, y] = decode(key);
                        callback(x, y);
                    }
                }
            }
            return;
        }

        #pragma omp parallel for
        for (int i = 0; i < SHARD_COUNT; ++i) {
            for (const auto& [key, state] : shards[i].map) {
                bool matched = false;
                for (const FeatureMask& required : required_masks) {
                    if (required.Count() > 0 && state.mask.ContainsAll(required)) {
                        matched = true;
                        break;
                    }
                }
                if (matched) {
                    auto [x, y] = decode(key);
                    #pragma omp critical
                    {
                        callback(x, y);
                    }
                }
            }
        }
    }

    template <typename Callback>
    inline void collect_match_candidates(const std::vector<FeatureMask>& required_masks,
                                         Callback callback) {
        if (!use_locks_) {
            for (const Shard& shard : shards) {
                for (const auto& [key, state] : shard.map) {
                    const uint16_t transform_bits = MatchingTransformBits(
                            state.mask, required_masks, 0xFFFF);
                    if (transform_bits != 0) {
                        auto [x, y] = decode(key);
                        callback({x, y}, transform_bits);
                    }
                }
            }
            return;
        }

        #pragma omp parallel for
        for (int i = 0; i < SHARD_COUNT; ++i) {
            for (const auto& [key, state] : shards[i].map) {
                const uint16_t transform_bits = MatchingTransformBits(
                        state.mask, required_masks, 0xFFFF);
                if (transform_bits != 0) {
                    auto [x, y] = decode(key);
                    #pragma omp critical
                    {
                        callback({x, y}, transform_bits);
                    }
                }
            }
        }
    }

    template <typename Callback>
    inline void collect_match_candidates(const std::vector<FeatureMask>& required_masks,
                                         uint16_t allowed_transforms,
                                         Callback callback) {
        if (!use_locks_) {
            for (const Shard& shard : shards) {
                for (const auto& [key, state] : shard.map) {
                    const uint16_t transform_bits = MatchingTransformBits(
                            state.mask, required_masks, allowed_transforms);
                    if (transform_bits != 0) {
                        auto [x, y] = decode(key);
                        callback({x, y}, transform_bits);
                    }
                }
            }
            return;
        }

        #pragma omp parallel for
        for (int i = 0; i < SHARD_COUNT; ++i) {
            for (const auto& [key, state] : shards[i].map) {
                const uint16_t transform_bits = MatchingTransformBits(
                        state.mask, required_masks, allowed_transforms);
                if (transform_bits != 0) {
                    auto [x, y] = decode(key);
                    #pragma omp critical
                    {
                        callback({x, y}, transform_bits);
                    }
                }
            }
        }
    }

    void clear() {
        if (!use_locks_) {
            for (Shard& shard : shards) {
                shard.map.clear();
            }
            return;
        }

        #pragma omp parallel for
        for (int i = 0; i < SHARD_COUNT; ++i) {
            shards[i].map.clear();
        }
    }

private:
    static uint16_t MatchingTransformBits(const FeatureMask& current,
                                          const std::vector<FeatureMask>& required_masks,
                                          uint16_t allowed_transforms) {
        uint16_t matched = 0;
        for (size_t transform_id = 0; transform_id < required_masks.size() &&
                                      transform_id < 16; ++transform_id) {
            const uint16_t geometry_id = static_cast<uint16_t>(transform_id % 8);
            const uint16_t geometry_bit = static_cast<uint16_t>(1u << geometry_id);
            if ((allowed_transforms & geometry_bit) == 0 ||
                required_masks[transform_id].Count() == 0) {
                continue;
            }
            if (current.ContainsAll(required_masks[transform_id])) {
                matched |= geometry_bit;
            }
        }
        return matched;
    }

    bool use_locks_ = true;
};

#endif
