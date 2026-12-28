#include "kadoka/ai_package/self_consistency_deliberation.hpp"

#include <algorithm>
#include <cmath>
#include <map>
#include <string>
#include <utility>
#include <vector>

namespace kadoka::shogi::ai_package {

namespace {

/*
{
  "責務": {
    "Moments": "評価値の平均と母分散を逐次計算する（Welford法）"
  },
  "フィールド": {
    "count": "件数",
    "mean": "平均",
    "m2": "偏差2乗和"
  }
}
*/
struct Moments {
    std::size_t count{0};
    double mean{0.0};
    double m2{0.0};

    /* {"責務": {"add()": "値を1件加える"}, "引数": {"value": "有限の評価値"}} */
    void add(double value) noexcept {
        ++count;
        const double delta = value - mean;
        mean += delta / static_cast<double>(count);
        m2 += delta * (value - mean);
    }

    /* {"責務": {"variance()": "母分散を返す"}, "戻り値": {"variance": "0件なら0"}} */
    [[nodiscard]] double variance() const noexcept {
        return count == 0 ? 0.0 : m2 / static_cast<double>(count);
    }
};

/*
{
  "責務": {
    "require_finite": "非有限の値を構造化された例外で拒否する"
  },
  "引数": {
    "value": "検査する値"
  },
  "エラー": {
    "NonFiniteValue": "NaNまたは無限大"
  }
}
*/
void require_finite(double value) {
    if (!std::isfinite(value)) {
        throw SelfConsistencyVoteError(SelfConsistencyVoteErrorCode::NonFiniteValue, "評価値が有限ではありません");
    }
}

} // namespace

/*
{
  "責務": {
    "derive_sample_seed": "元のseedと生成番号から決定的なseedを作る"
  },
  "処理": [
    "1: SplitMix64の混合関数に base_seed + (index + 1) * 定数 を通す"
  ],
  "引数": {
    "base_seed": "元の値",
    "index": "生成番号"
  },
  "戻り値": {
    "seed": "導出したseed"
  }
}
*/
std::uint64_t derive_sample_seed(std::uint64_t base_seed, std::size_t index) noexcept {
    std::uint64_t z = base_seed + (static_cast<std::uint64_t>(index) + 1U) * 0x9E3779B97F4A7C15ULL;
    z = (z ^ (z >> 30U)) * 0xBF58476D1CE4E5B9ULL;
    z = (z ^ (z >> 27U)) * 0x94D049BB133111EBULL;
    return z ^ (z >> 31U);
}

/*
{
  "責務": {
    "deliberate": "候補を複数生成し、全候補を再評価して順位を付ける"
  },
  "処理": [
    "1: 接続口と設定を検査する",
    "2: 生成して評価値を集計する",
    "3: 得票を数え、候補ごとに再評価する",
    "4: 再評価値の降順に安定ソートする（同値は得票順が残る）"
  ],
  "引数": {
    "config": "生成回数、seed、稀な手の境界",
    "sampler": "候補の生成口",
    "reevaluator": "再評価口"
  },
  "戻り値": {
    "result": "順位つき候補とconfidenceの材料"
  },
  "副作用": {
    "接続口": "samplerをsample_count回、reevaluatorを候補の種類数だけ呼ぶ"
  },
  "エラー": {
    "SelfConsistencyVoteError": "接続口の欠落、不正な設定、空の候補手、非有限の値"
  }
}
*/
DeliberationResult deliberate(const DeliberationConfig& config, const CandidateSampler& sampler,
                              const MoveReevaluator& reevaluator) {
    if (!sampler) {
        throw SelfConsistencyVoteError(SelfConsistencyVoteErrorCode::MissingSampler, "候補の生成口がありません");
    }
    if (!reevaluator) {
        throw SelfConsistencyVoteError(SelfConsistencyVoteErrorCode::MissingReevaluator, "再評価口がありません");
    }
    if (config.sample_count == 0) {
        throw SelfConsistencyVoteError(SelfConsistencyVoteErrorCode::InvalidSampleCount, "生成回数は1以上です");
    }
    if (!(config.rare_max_ratio >= 0.0 && config.rare_max_ratio <= 1.0)) {
        throw SelfConsistencyVoteError(SelfConsistencyVoteErrorCode::InvalidRareRatio,
                                       "稀な手の境界は0以上1以下にしてください");
    }

    std::vector<std::string> moves;
    std::map<std::string, Moments> per_move;
    Moments all;
    for (std::size_t index = 0; index < config.sample_count; ++index) {
        TrajectorySample sample = sampler(index, derive_sample_seed(config.base_seed, index));
        require_finite(sample.value);
        all.add(sample.value);
        per_move[sample.move].add(sample.value);
        moves.push_back(std::move(sample.move));
    }

    const std::vector<VoteTally> tallies = count_votes(moves);
    DeliberationResult result;
    result.total = moves.size();
    result.agreement = agreement_ratio(tallies);
    result.value_variance = all.variance();
    require_finite(result.value_variance);

    double squared_sum = 0.0;
    for (const VoteTally& tally : tallies) {
        const Moments& moments = per_move.at(tally.move);
        DeliberatedCandidate candidate;
        candidate.move = tally.move;
        candidate.votes = tally.votes;
        candidate.vote_ratio = static_cast<double>(tally.votes) / static_cast<double>(result.total);
        candidate.value_mean = moments.mean;
        candidate.value_variance = moments.variance();
        candidate.rare = tally.votes < tallies.front().votes && candidate.vote_ratio <= config.rare_max_ratio;
        candidate.reevaluated_value = reevaluator(candidate.move);
        require_finite(candidate.reevaluated_value);
        squared_sum += candidate.vote_ratio * candidate.vote_ratio;
        result.candidates.push_back(std::move(candidate));
    }
    // 丸め誤差で全員一致が負にならないようにする。
    result.vote_dispersion = std::max(0.0, 1.0 - squared_sum);

    std::stable_sort(result.candidates.begin(), result.candidates.end(),
                     [](const DeliberatedCandidate& left, const DeliberatedCandidate& right) {
                         return left.reevaluated_value > right.reevaluated_value;
                     });
    return result;
}

/*
{
  "責務": {
    "search_seeds": "順位順に最大max_count件の手を取り出す"
  },
  "引数": {
    "result": "deliberateの結果",
    "max_count": "最大件数"
  },
  "戻り値": {
    "moves": "順位順の候補手"
  }
}
*/
std::vector<std::string> search_seeds(const DeliberationResult& result, std::size_t max_count) {
    std::vector<std::string> seeds;
    for (const DeliberatedCandidate& candidate : result.candidates) {
        if (seeds.size() >= max_count) {
            break;
        }
        seeds.push_back(candidate.move);
    }
    return seeds;
}

} // namespace kadoka::shogi::ai_package
