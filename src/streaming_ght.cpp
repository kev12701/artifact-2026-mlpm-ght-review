#include "streaming_ght.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdlib>
#include <iomanip>
#include <iostream>
#include <limits>
#include <sstream>
#include <string>
#include <vector>

#include "absl/container/flat_hash_map.h"
#include <omp.h>

#include "layer_task.h"

namespace {

size_t RuntimePositiveSizeEnv(const char* name, size_t fallback) {
    const char* value = std::getenv(name);
    if (value == nullptr || *value == '\0') {
        return fallback;
    }
    char* end = nullptr;
    const long parsed = std::strtol(value, &end, 10);
    if (end == value || parsed <= 0) {
        return fallback;
    }
    return static_cast<size_t>(parsed);
}

uint64_t PackSparseAnchorVote(int32_t x, int32_t y, uint16_t lane) {
    const uint64_t packed_x =
            static_cast<uint64_t>(static_cast<int64_t>(x) + kPackedVoteCoordBias);
    const uint64_t packed_y =
            static_cast<uint64_t>(static_cast<int64_t>(y) + kPackedVoteCoordBias);
    return (packed_x << (kPackedVoteCoordBits + kPackedVoteLaneBits)) |
           (packed_y << kPackedVoteLaneBits) |
           static_cast<uint64_t>(lane);
}

Point DecodeSparseAnchorBits(uint64_t anchor_bits) {
    const int32_t x = static_cast<int32_t>((anchor_bits >> kPackedVoteCoordBits) &
                                           kPackedVoteCoordMask) -
                      kPackedVoteCoordBias;
    const int32_t y = static_cast<int32_t>(anchor_bits & kPackedVoteCoordMask) -
                      kPackedVoteCoordBias;
    return {x, y};
}

uint64_t MixSignatureForSeedTable(uint64_t value) {
    value ^= value >> 33;
    value *= 0xff51afd7ed558ccdULL;
    value ^= value >> 33;
    value *= 0xc4ceb9fe1a85ec53ULL;
    value ^= value >> 33;
    return value;
}

size_t NextPowerOfTwo(size_t value) {
    size_t result = 1;
    while (result < value) {
        result <<= 1;
    }
    return result;
}

void RadixSortPackedAnchorVotes(std::vector<uint64_t>& values, int thread_count) {
    if (values.size() < 4096) {
        std::sort(values.begin(), values.end());
        return;
    }

    constexpr uint32_t kBitsPerPass = 17;
    constexpr int kPassCount = 3;
    constexpr size_t kBucketCount = 1u << kBitsPerPass;
    constexpr uint64_t kBucketMask = kBucketCount - 1;
    std::vector<uint64_t> temp(values.size());

    if (thread_count <= 1 || values.size() < (1u << 20)) {
        std::vector<size_t> counts(kBucketCount);
        for (int pass = 0; pass < kPassCount; ++pass) {
            std::fill(counts.begin(), counts.end(), 0);
            const int shift = kPackedVoteLaneBits + pass * kBitsPerPass;
            for (uint64_t value : values) {
                ++counts[(value >> shift) & kBucketMask];
            }
            size_t offset = 0;
            for (size_t& count : counts) {
                const size_t bucket_size = count;
                count = offset;
                offset += bucket_size;
            }
            for (uint64_t value : values) {
                temp[counts[(value >> shift) & kBucketMask]++] = value;
            }
            values.swap(temp);
        }
        return;
    }

    const int workers = std::max(thread_count, 1);
    std::vector<size_t> counts(static_cast<size_t>(workers) * kBucketCount);
    std::vector<size_t> offsets(static_cast<size_t>(workers) * kBucketCount);

    for (int pass = 0; pass < kPassCount; ++pass) {
        std::fill(counts.begin(), counts.end(), 0);
        const int shift = kPackedVoteLaneBits + pass * kBitsPerPass;

        #pragma omp parallel num_threads(workers)
        {
            const int tid = omp_get_thread_num();
            const size_t begin = values.size() * static_cast<size_t>(tid) / workers;
            const size_t end = values.size() * static_cast<size_t>(tid + 1) / workers;
            size_t* local_counts = counts.data() + static_cast<size_t>(tid) * kBucketCount;
            for (size_t i = begin; i < end; ++i) {
                ++local_counts[(values[i] >> shift) & kBucketMask];
            }
        }

        size_t global_offset = 0;
        for (size_t bucket = 0; bucket < kBucketCount; ++bucket) {
            size_t bucket_offset = global_offset;
            for (int tid = 0; tid < workers; ++tid) {
                const size_t index = static_cast<size_t>(tid) * kBucketCount + bucket;
                offsets[index] = bucket_offset;
                bucket_offset += counts[index];
            }
            global_offset = bucket_offset;
        }

        #pragma omp parallel num_threads(workers)
        {
            const int tid = omp_get_thread_num();
            const size_t begin = values.size() * static_cast<size_t>(tid) / workers;
            const size_t end = values.size() * static_cast<size_t>(tid + 1) / workers;
            size_t* local_offsets = offsets.data() + static_cast<size_t>(tid) * kBucketCount;
            for (size_t i = begin; i < end; ++i) {
                const uint64_t value = values[i];
                temp[local_offsets[(value >> shift) & kBucketMask]++] = value;
            }
        }

        values.swap(temp);
    }
}
std::vector<AnchorCandidate> MergeSparseAnchorVotes(
        std::vector<uint64_t>& candidates,
        const std::array<uint64_t, 8>& seed_required_masks,
        int thread_count) {
    RadixSortPackedAnchorVotes(candidates, thread_count);

    std::vector<AnchorCandidate> merged;
    for (size_t i = 0; i < candidates.size();) {
        const uint64_t anchor_bits = candidates[i] >> kPackedVoteLaneBits;
        uint16_t transform_mask = 0;
        std::array<uint64_t, 8> observed_seed_masks{};
        while (i < candidates.size() &&
               (candidates[i] >> kPackedVoteLaneBits) == anchor_bits) {
            const uint16_t lane =
                    static_cast<uint16_t>(candidates[i] & kPackedVoteLaneMask);
            const uint16_t transform_id =
                    static_cast<uint16_t>(lane >> kPackedVoteSeedBits);
            const uint16_t seed_id =
                    static_cast<uint16_t>(lane & kPackedVoteSeedMask);
            if (transform_id < observed_seed_masks.size()) {
                observed_seed_masks[transform_id] |= (uint64_t{1} << seed_id);
            }
            ++i;
        }
        for (uint16_t transform_id = 0;
             transform_id < seed_required_masks.size();
             ++transform_id) {
            if (seed_required_masks[transform_id] != 0 &&
                (observed_seed_masks[transform_id] & seed_required_masks[transform_id]) ==
                        seed_required_masks[transform_id]) {
                transform_mask |= static_cast<uint16_t>(1u << transform_id);
            }
        }
        if (transform_mask != 0) {
            merged.push_back({DecodeSparseAnchorBits(anchor_bits), transform_mask});
        }
    }
    return merged;
}

}  // namespace

std::vector<AnchorCandidate> RunSingleLayerSeedGht(
        const LayerTask& task,
        const FeatureIndex& feature_table,
        const std::vector<Corner>& pattern_corners,
        bool full_verify_required,
        bool edge_move_enabled,
        int thread_count) {
    std::vector<PatternOffset> offset_by_feature_id(pattern_corners.size());
    std::vector<uint8_t> has_offset(pattern_corners.size(), 0);
    for (const Corner& corner : pattern_corners) {
        if (corner.layer != task.layer) {
            continue;
        }
        const OffsetSpan span = feature_table.Query(
                corner.layer, corner.type, corner.len_in, corner.len_out);
        for (const PatternOffset& offset : span) {
            if (offset.corner_index < pattern_corners.size()) {
                offset_by_feature_id[offset.corner_index] = offset;
                has_offset[offset.corner_index] = 1;
            }
        }
    }

    const bool exact_will_filter = !full_verify_required;
    const bool explicit_exact_match = Config::getInstance().getExactMatch();
    const size_t default_exact_seed_count =
            explicit_exact_match && task.required_votes <= 12
                    ? size_t{4}
                    : pattern_corners.size();
    const size_t exact_seed_count = RuntimePositiveSizeEnv(
            "MLPM_EXACT_SEEDS",
            explicit_exact_match ? default_exact_seed_count : size_t{2});
    const size_t edge_seed_count = RuntimePositiveSizeEnv("MLPM_EDGE_SEEDS", 9);
    const bool use_all_required_features = full_verify_required;
    const size_t seeds_per_transform =
            full_verify_required ? pattern_corners.size()
                                 : (edge_move_enabled ? edge_seed_count
                                                      : (exact_will_filter ? exact_seed_count
                                                                           : pattern_corners.size()));
    const std::vector<TransformSeedPlan> seed_plans =
            BuildPerTransformSeedPlans(
                    task, pattern_corners, offset_by_feature_id, has_offset,
                    seeds_per_transform, use_all_required_features);

    struct SparseSeedVote {
        PatternOffset offset;
        uint16_t lane = 0;
    };
    struct SeedBucket {
        uint64_t signature = 0;
        std::vector<SparseSeedVote> votes;
        bool occupied = false;
    };
    std::vector<SeedBucket> seed_table(
            NextPowerOfTwo(seed_plans.size() * seeds_per_transform * 2 + 16));
    const size_t seed_table_mask = seed_table.size() - 1;
    auto find_seed_bucket = [&](uint64_t signature) -> SeedBucket* {
        size_t slot = MixSignatureForSeedTable(signature) & seed_table_mask;
        while (seed_table[slot].occupied) {
            if (seed_table[slot].signature == signature) {
                return &seed_table[slot];
            }
            slot = (slot + 1) & seed_table_mask;
        }
        return nullptr;
    };
    auto insert_seed_vote = [&](uint64_t signature, SparseSeedVote vote) {
        size_t slot = MixSignatureForSeedTable(signature) & seed_table_mask;
        while (seed_table[slot].occupied && seed_table[slot].signature != signature) {
            slot = (slot + 1) & seed_table_mask;
        }
        if (!seed_table[slot].occupied) {
            seed_table[slot].occupied = true;
            seed_table[slot].signature = signature;
        }
        seed_table[slot].votes.push_back(vote);
    };
    std::array<uint64_t, 8> seed_required_masks{};
    size_t active_seed_transforms = 0;
    size_t total_seed_offsets = 0;
    uint64_t seed_transform_multiplicity_sum = 0;
    size_t repeated_transform_seed_offsets = 0;
    uint8_t max_seed_transform_multiplicity = 0;
    for (uint16_t transform_id = 0;
         transform_id < seed_plans.size() && transform_id < 16;
         ++transform_id) {
        const TransformSeedPlan& plan = seed_plans[transform_id];
        if (!plan.valid || task.required_masks[transform_id].Count() == 0) {
            continue;
        }
        ++active_seed_transforms;
        total_seed_offsets += plan.seed_offsets.size();
        for (size_t i = 0; i < plan.seed_offsets.size(); ++i) {
            const uint8_t transform_multiplicity =
                    i < plan.transform_multiplicities.size()
                            ? plan.transform_multiplicities[i]
                            : 1;
            seed_transform_multiplicity_sum += transform_multiplicity;
            if (transform_multiplicity > 1) {
                ++repeated_transform_seed_offsets;
            }
            max_seed_transform_multiplicity =
                    std::max(max_seed_transform_multiplicity,
                             transform_multiplicity);
            const uint16_t geometry_id = static_cast<uint16_t>(transform_id % 8);
            const uint16_t lane =
                    static_cast<uint16_t>((geometry_id << kPackedVoteSeedBits) | i);
            insert_seed_vote(plan.signatures[i], SparseSeedVote{plan.seed_offsets[i], lane});
            seed_required_masks[geometry_id] |= (uint64_t{1} << i);
        }
    }

    uint64_t checked_anchors = 0;
    std::vector<std::vector<uint64_t>> thread_candidates(
            std::max(thread_count, 1));
    if (thread_count <= 1) {
        thread_candidates.front().reserve(task.corners.size());
    } else {
        const size_t reserve_per_thread =
                task.corners.size() / static_cast<size_t>(thread_count) + 1024;
        for (std::vector<uint64_t>& local_candidates : thread_candidates) {
            local_candidates.reserve(reserve_per_thread);
        }
    }

    #pragma omp parallel for num_threads(thread_count) schedule(static, 4096) \
            reduction(+:checked_anchors)
    for (size_t corner_index = 0; corner_index < task.corners.size(); ++corner_index) {
        const Corner& corner = task.corners[corner_index];
        const uint64_t signature = FeatureSignature(corner);
        const SeedBucket* seed_bucket = find_seed_bucket(signature);
        if (seed_bucket == nullptr) {
            continue;
        }
        std::vector<uint64_t>& local_candidates =
                thread_candidates[omp_get_thread_num()];
        for (const SparseSeedVote& seed_vote : seed_bucket->votes) {
            ++checked_anchors;
            const int32_t anchor_x = corner.x - seed_vote.offset.dx;
            const int32_t anchor_y = corner.y - seed_vote.offset.dy;
            local_candidates.push_back(PackSparseAnchorVote(
                    anchor_x, anchor_y, seed_vote.lane));
        }
    }

    size_t candidate_count = 0;
    for (const auto& local_candidates : thread_candidates) {
        candidate_count += local_candidates.size();
    }
    std::vector<uint64_t> candidates;
    if (thread_candidates.size() == 1) {
        candidates = std::move(thread_candidates.front());
    } else {
        candidates.reserve(candidate_count);
        for (auto& local_candidates : thread_candidates) {
            candidates.insert(candidates.end(),
                              local_candidates.begin(), local_candidates.end());
        }
    }

    RadixSortPackedAnchorVotes(candidates, thread_count);

    std::vector<AnchorCandidate> merged;
    for (size_t i = 0; i < candidates.size();) {
        const uint64_t anchor_bits = candidates[i] >> kPackedVoteLaneBits;
        uint16_t transform_mask = 0;
        std::array<uint64_t, 8> observed_seed_masks{};
        while (i < candidates.size() &&
               (candidates[i] >> kPackedVoteLaneBits) == anchor_bits) {
            const uint16_t lane = static_cast<uint16_t>(candidates[i] & kPackedVoteLaneMask);
            const uint16_t transform_id =
                    static_cast<uint16_t>(lane >> kPackedVoteSeedBits);
            const uint16_t seed_id =
                    static_cast<uint16_t>(lane & kPackedVoteSeedMask);
            if (transform_id < observed_seed_masks.size()) {
                observed_seed_masks[transform_id] |= (uint64_t{1} << seed_id);
            }
            ++i;
        }
        for (uint16_t transform_id = 0; transform_id < seed_required_masks.size(); ++transform_id) {
            if (seed_required_masks[transform_id] != 0 &&
                (observed_seed_masks[transform_id] & seed_required_masks[transform_id]) ==
                        seed_required_masks[transform_id]) {
                transform_mask |= static_cast<uint16_t>(1u << transform_id);
            }
        }
        if (transform_mask != 0) {
            merged.push_back({DecodeSparseAnchorBits(anchor_bits), transform_mask});
        }
    }

    std::cout << "Single-layer sparse GHT used " << active_seed_transforms
              << " transform seed groups with " << total_seed_offsets
              << " pattern-only seed offsets, emitted " << checked_anchors
              << " sparse votes and kept " << merged.size() << " anchors.\n";
    if (total_seed_offsets > 0) {
        const double avg_transform_multiplicity =
                static_cast<double>(seed_transform_multiplicity_sum) /
                static_cast<double>(total_seed_offsets);
        std::ostringstream avg_stream;
        avg_stream << std::fixed << std::setprecision(2)
                   << avg_transform_multiplicity;
        std::cout << "  seed xform multiplicity avg "
                  << avg_stream.str() << ", max "
                  << static_cast<int>(max_seed_transform_multiplicity)
                  << ", repeated " << repeated_transform_seed_offsets
                  << "/" << total_seed_offsets << ".\n";
    }
    return merged;
}
