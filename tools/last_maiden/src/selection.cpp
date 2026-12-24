#include "kadoka/last_maiden/selection.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <vector>

namespace kadoka::shogi::last_maiden {

namespace {

// 金の新規性の下限。未踏の子孫の割合がこれ以上の枝を金として扱う（既定値 #350）
constexpr double kGoldenDownstreamMin = 0.5;

// 被覆状態の優先加点。CoverageDirected で VIRGIN と DEEP_VIRGIN を先に選ぶ（既定値 #350）
constexpr double kCoveragePriorityBonus = 1000.0;

/*
{
  "責務": { "tie_hash": "同点の候補を seed 付きで決めるための 64bit の値を作る" },
  "処理": ["着手キーを FNV-1a で畳み込み、seed を xor してから splitmix64 で混ぜる"],
  "引数": { "move_key": "着手キー", "seed": "乱数の種" },
  "戻り値": { "value": "小さいほど先に選ぶ" }
}
*/
std::uint64_t tie_hash(const std::string& move_key, std::uint64_t seed) {
    std::uint64_t hash = 14695981039346656037ULL;
    for (const unsigned char byte : move_key) {
        hash ^= byte;
        hash *= 1099511628211ULL;
    }
    std::uint64_t value = hash ^ seed;
    value += 0x9e3779b97f4a7c15ULL;
    value = (value ^ (value >> 30U)) * 0xbf58476d1ce4e5b9ULL;
    value = (value ^ (value >> 27U)) * 0x94d049bb133111ebULL;
    return value ^ (value >> 31U);
}

/*
{
  "責務": { "candidate_win_probability": "評価済みの候補の勝率近似を返す" },
  "引数": { "candidate": "候補" },
  "戻り値": { "probability": "勝率近似。未評価は 0" }
}
*/
double candidate_win_probability(const Candidate& candidate) {
    return candidate.evaluated ? win_probability(candidate.score_cp) : 0.0;
}

/*
{
  "責務": { "argmax_by": "候補の添字の中から主指標が最大のものを選ぶ（同点は必要に応じて新規性、勝率、さらに seed 付きハッシュ）" },
  "処理": [
    "主指標が大きい手を優先する",
    "同じで novelty_tie が真なら、opponent 新規性を含む amplification（novelty_amplification）が大きい手を優先する（#350）",
    "同じなら勝率が高い手を優先する",
    "それでも同じなら tie_hash が小さい手を優先する"
  ],
  "引数": {
    "candidates": "根手の候補",
    "pool": "対象の添字",
    "primary": "主指標を返す関数（大きいほど良い）",
    "seed": "同点の決定に使う乱数の種",
    "novelty_tie": "主指標の同点を新規性で決めるかどうか（既定は偽。比較用の規則は偽のまま）"
  },
  "戻り値": { "index": "選んだ添字。対象が空なら空" }
}
*/
template <typename Primary>
std::optional<std::size_t> argmax_by(const std::vector<Candidate>& candidates, const std::vector<std::size_t>& pool,
                                     Primary primary, std::uint64_t seed, bool novelty_tie = false) {
    std::optional<std::size_t> best;
    for (const std::size_t index : pool) {
        if (!best) {
            best = index;
            continue;
        }
        const Candidate& current = candidates[index];
        const Candidate& incumbent = candidates[*best];
        const double lhs = primary(current);
        const double rhs = primary(incumbent);
        if (lhs != rhs) {
            if (lhs > rhs) {
                best = index;
            }
            continue;
        }
        if (novelty_tie) {
            const double lhs_novelty = novelty_amplification(current);
            const double rhs_novelty = novelty_amplification(incumbent);
            if (lhs_novelty != rhs_novelty) {
                if (lhs_novelty > rhs_novelty) {
                    best = index;
                }
                continue;
            }
        }
        const double lhs_win = candidate_win_probability(current);
        const double rhs_win = candidate_win_probability(incumbent);
        if (lhs_win != rhs_win) {
            if (lhs_win > rhs_win) {
                best = index;
            }
            continue;
        }
        if (tie_hash(current.move_key, seed) < tie_hash(incumbent.move_key, seed)) {
            best = index;
        }
    }
    return best;
}

/*
{
  "責務": { "evaluated_indices": "評価済みの候補の添字を集める" },
  "引数": { "candidates": "根手の候補" },
  "戻り値": { "indices": "評価済みの添字" }
}
*/
std::vector<std::size_t> evaluated_indices(const std::vector<Candidate>& candidates) {
    std::vector<std::size_t> indices;
    for (std::size_t index = 0; index < candidates.size(); ++index) {
        if (candidates[index].evaluated) {
            indices.push_back(index);
        }
    }
    return indices;
}

/*
{
  "責務": { "floor_indices": "評価済みかつ品質の床を通る候補の添字を集める" },
  "処理": ["最善評価値を求め、床を通る添字だけを残す"],
  "引数": { "candidates": "根手の候補", "params": "preset の値" },
  "戻り値": { "indices": "床を通る添字。最善が無ければ空" }
}
*/
std::vector<std::size_t> floor_indices(const std::vector<Candidate>& candidates, const PresetParams& params) {
    std::vector<std::size_t> indices;
    const std::optional<int> best = best_score(candidates);
    if (!best) {
        return indices;
    }
    for (std::size_t index = 0; index < candidates.size(); ++index) {
        if (passes_quality_floor(candidates[index], *best, params)) {
            indices.push_back(index);
        }
    }
    return indices;
}

/*
{
  "責務": { "candidate_set": "床を通る候補のうち、勝率の許容幅の中にある添字を返す" },
  "処理": ["床を通る候補の最大勝率を求め、maxP - epsilon_win 以上の手を残す"],
  "引数": { "candidates": "根手の候補", "pool": "床を通る添字", "params": "preset の値" },
  "戻り値": { "indices": "候補集合 C の添字" }
}
*/
std::vector<std::size_t> candidate_set(const std::vector<Candidate>& candidates, const std::vector<std::size_t>& pool,
                                       const PresetParams& params) {
    std::vector<std::size_t> indices;
    if (pool.empty()) {
        return indices;
    }
    double max_win = 0.0;
    for (const std::size_t index : pool) {
        max_win = std::max(max_win, candidate_win_probability(candidates[index]));
    }
    for (const std::size_t index : pool) {
        if (candidate_win_probability(candidates[index]) >= max_win - params.epsilon_win) {
            indices.push_back(index);
        }
    }
    return indices;
}

} // namespace

/*
{
  "責務": { "preset_params": "preset から許容幅と床の値を返す" },
  "処理": [
    "SafeRare は許容幅 0.01、床 50cp（既定値 #350）",
    "Rare は許容幅 0.05、床 150cp（既定値 #350。公式 default）",
    "DeepRare は許容幅 0.10、床 300cp（既定値 #350）",
    "ChaoticDiscovery は許容幅 0.20、床 600cp（既定値 #350）"
  ],
  "引数": { "preset": "preset" },
  "戻り値": { "params": "許容幅と床" }
}
*/
PresetParams preset_params(Preset preset) {
    switch (preset) {
    case Preset::SafeRare:
        return PresetParams{0.01, 50, -800}; // 許容幅・床ともに既定値（#350）
    case Preset::Rare:
        return PresetParams{0.05, 150, -800}; // 公式 default。値は既定値（#350）
    case Preset::DeepRare:
        return PresetParams{0.10, 300, -800}; // 許容幅・床ともに既定値（#350）
    case Preset::ChaoticDiscovery:
        return PresetParams{0.20, 600, -1000}; // 許容幅・床ともに既定値（#350）
    }
    return PresetParams{};
}

/*
{
  "責務": { "preset_name": "preset を保存用の固定名にする" },
  "引数": { "preset": "preset" },
  "戻り値": { "name": "固定名" }
}
*/
const char* preset_name(Preset preset) {
    switch (preset) {
    case Preset::SafeRare:
        return "safe_rare";
    case Preset::Rare:
        return "rare";
    case Preset::DeepRare:
        return "deep_rare";
    case Preset::ChaoticDiscovery:
        return "chaotic_discovery";
    }
    return "unknown";
}

/*
{
  "責務": { "win_probability": "評価値 cp を勝率の近似へ写す" },
  "処理": ["1 / (1 + exp(-cp / 600)) を返す。600 は既定値の尺度（#350）"],
  "引数": { "score_cp": "手番側の評価値（cp）" },
  "戻り値": { "probability": "(0,1) の勝率近似" }
}
*/
double win_probability(int score_cp) {
    constexpr double kWinScaleCp = 600.0; // 既定値 #350
    return 1.0 / (1.0 + std::exp(-static_cast<double>(score_cp) / kWinScaleCp));
}

/*
{
  "責務": { "classification_name": "分類を保存用の固定名にする" },
  "引数": { "classification": "分類" },
  "戻り値": { "name": "固定名" }
}
*/
const char* classification_name(Classification classification) {
    switch (classification) {
    case Classification::Common:
        return "common";
    case Classification::PlayableRare:
        return "playable_rare";
    case Classification::NeutralRare:
        return "neutral_rare";
    case Classification::GoldenNovelty:
        return "golden_novelty";
    case Classification::DeadEnd:
        return "dead_end";
    }
    return "unknown";
}

/*
{
  "責務": { "best_score": "評価済みの候補の最大評価値を返す" },
  "処理": ["evaluated の候補だけを走査して最大の score_cp を返す"],
  "引数": { "candidates": "根手の候補" },
  "戻り値": { "score": "最大評価値。評価済みが無ければ空" }
}
*/
std::optional<int> best_score(const std::vector<Candidate>& candidates) {
    std::optional<int> best;
    for (const Candidate& candidate : candidates) {
        if (candidate.evaluated && (!best || candidate.score_cp > *best)) {
            best = candidate.score_cp;
        }
    }
    return best;
}

/*
{
  "責務": { "passes_quality_floor": "品質の床（合法・詰みの回避・壊滅的損失の回避・評価の床）を通るかを判定する" },
  "処理": [
    "未評価、または mate_loss なら false",
    "評価値が catastrophic_floor_cp 未満なら false",
    "評価値が最善から dropout_cp 以上低ければ false",
    "それ以外は true"
  ],
  "引数": { "candidate": "判定する候補", "best_cp": "最善の評価値", "params": "preset の値" },
  "戻り値": { "passes": "床を通れば true" }
}
*/
bool passes_quality_floor(const Candidate& candidate, int best_cp, const PresetParams& params) {
    if (!candidate.evaluated || candidate.mate_loss) {
        return false;
    }
    if (candidate.score_cp < params.catastrophic_floor_cp) {
        return false;
    }
    return candidate.score_cp > best_cp - params.dropout_cp;
}

/*
{
  "責務": { "classify_candidate": "候補を Common・PlayableRare・NeutralRare・GoldenNovelty・DeadEnd に分類する" },
  "処理": [
    "確率が rare_probability 以上なら COMMON",
    "床を通らなければ DEAD_END（記録として残す）",
    "許容幅の中で子孫の未踏度が 0.5 以上なら GOLDEN_NOVELTY",
    "許容幅の中なら PLAYABLE_RARE、それ以外は NEUTRAL_RARE"
  ],
  "引数": {
    "candidate": "候補",
    "best_cp": "最善の評価値",
    "in_candidate_set": "勝率の許容幅の中か",
    "params": "preset の値",
    "config": "希少度の閾値"
  },
  "戻り値": { "classification": "分類" }
}
*/
Classification classify_candidate(const Candidate& candidate, int best_cp, bool in_candidate_set,
                                  const PresetParams& params, const RarityConfig& config) {
    if (candidate.probability >= config.rare_probability) {
        return Classification::Common;
    }
    if (!passes_quality_floor(candidate, best_cp, params)) {
        return Classification::DeadEnd;
    }
    if (in_candidate_set && candidate.downstream_novelty >= kGoldenDownstreamMin) {
        return Classification::GoldenNovelty;
    }
    return in_candidate_set ? Classification::PlayableRare : Classification::NeutralRare;
}

/*
{
  "責務": { "golden_novelty_score": "金の新規性の指標（Rarity × Quality × DownstreamNovelty）を返す" },
  "処理": [
    "床を通らなければ 0",
    "Quality は最善からの余裕を dropout_cp で割り、0〜1 に切り詰めた値",
    "rarity × Quality × downstream_novelty を返す"
  ],
  "引数": { "candidate": "候補", "best_cp": "最善の評価値", "params": "preset の値" },
  "戻り値": { "score": "0 以上の指標" }
}
*/
double golden_novelty_score(const Candidate& candidate, int best_cp, const PresetParams& params) {
    if (!passes_quality_floor(candidate, best_cp, params)) {
        return 0.0;
    }
    const double margin = static_cast<double>(candidate.score_cp - (best_cp - params.dropout_cp));
    const double quality = std::clamp(margin / static_cast<double>(params.dropout_cp), 0.0, 1.0);
    return candidate.rarity * quality * candidate.downstream_novelty;
}

/*
{
  "責務": { "select_rare_strong": "強い手の許容幅の中で最も珍しい手の添字を選ぶ" },
  "処理": [
    "評価済みの最善評価値を求め、床を通る候補だけを残す",
    "残りの候補の最大勝率から epsilon_win 以内の手を C とする",
    "C の中で rarity 最大の手を選ぶ。同点は novelty_amplification（相手の新規性を含む。#350）、勝率、さらに seed 付きハッシュの小さい手"
  ],
  "引数": { "candidates": "根手の候補", "preset": "preset", "seed": "同点の決定に使う乱数の種" },
  "戻り値": { "index": "選んだ添字。床を通る手が無ければ空" }
}
*/
std::optional<std::size_t> select_rare_strong(const std::vector<Candidate>& candidates, Preset preset,
                                              std::uint64_t seed) {
    const PresetParams params = preset_params(preset);
    const std::vector<std::size_t> pool = floor_indices(candidates, params);
    const std::vector<std::size_t> set = candidate_set(candidates, pool, params);
    return argmax_by(candidates, set, [](const Candidate& candidate) { return candidate.rarity; }, seed, true);
}

/*
{
  "責務": { "pure_reference_name": "比較用規則の登録名を返す" },
  "引数": { "reference": "比較用規則" },
  "戻り値": { "name": "固定名" }
}
*/
const char* pure_reference_name(PureReference reference) {
    switch (reference) {
    case PureReference::InverseFrequencyPolicy:
        return "pure_inverse_frequency_policy_v1";
    case PureReference::RareMoveSelector:
        return "pure_rare_move_selector_v1";
    case PureReference::DownstreamNovelty:
        return "pure_downstream_novelty_v1";
    case PureReference::CoverageDirected:
        return "pure_coverage_directed_exploration_v1";
    case PureReference::GoldenNoveltyFilter:
        return "pure_golden_novelty_filter_v1";
    }
    return "unknown";
}

/*
{
  "責務": { "select_pure_reference": "比較用の純粋な規則で候補を1つ選ぶ" },
  "処理": [
    "InverseFrequencyPolicy は評価済み全体で rarity 最大",
    "RareMoveSelector は床を通る手で rarity 最大",
    "DownstreamNovelty は床を通る手で downstream_novelty 最大",
    "CoverageDirected は床を通る手で VIRGIN・DEEP_VIRGIN を優先し、rarity 最大",
    "GoldenNoveltyFilter は床を通り C に入る金の新規性の手で、指標最大。無ければ空"
  ],
  "引数": {
    "reference": "比較用規則",
    "candidates": "根手の候補",
    "preset": "床と許容幅に使う preset",
    "seed": "同点の決定に使う乱数の種"
  },
  "戻り値": { "index": "選んだ添字。条件を満たす手が無ければ空" }
}
*/
std::optional<std::size_t> select_pure_reference(PureReference reference, const std::vector<Candidate>& candidates,
                                                 Preset preset, std::uint64_t seed) {
    const PresetParams params = preset_params(preset);
    switch (reference) {
    case PureReference::InverseFrequencyPolicy:
        return argmax_by(candidates, evaluated_indices(candidates), [](const Candidate& c) { return c.rarity; }, seed);
    case PureReference::RareMoveSelector:
        return argmax_by(
            candidates, floor_indices(candidates, params), [](const Candidate& c) { return c.rarity; }, seed);
    case PureReference::DownstreamNovelty:
        return argmax_by(
            candidates, floor_indices(candidates, params), [](const Candidate& c) { return c.downstream_novelty; },
            seed);
    case PureReference::CoverageDirected:
        return argmax_by(
            candidates, floor_indices(candidates, params),
            [](const Candidate& c) {
                const bool virgin = c.coverage == CoverageState::Virgin || c.coverage == CoverageState::DeepVirgin;
                return (virgin ? kCoveragePriorityBonus : 0.0) + c.rarity;
            },
            seed);
    case PureReference::GoldenNoveltyFilter: {
        const std::optional<int> best = best_score(candidates);
        if (!best) {
            return std::nullopt;
        }
        const std::vector<std::size_t> pool = floor_indices(candidates, params);
        const std::vector<std::size_t> set = candidate_set(candidates, pool, params);
        std::vector<std::size_t> golden;
        for (const std::size_t index : set) {
            const Candidate& candidate = candidates[index];
            if (candidate.downstream_novelty >= kGoldenDownstreamMin) {
                golden.push_back(index);
            }
        }
        return argmax_by(
            candidates, golden, [&](const Candidate& c) { return golden_novelty_score(c, *best, params); }, seed);
    }
    }
    return std::nullopt;
}

/*
{
  "責務": { "novelty_amplification": "自分の希少度・相手応手の期待希少度・未踏の割合を足し、相手まで未知へ引き込む度合いを返す（#350 の NoveltyAmplification）" },
  "処理": [
    "rarity・opponent_response_rarity・downstream_novelty の各項を、0 未満なら 0 に切り上げる",
    "3 つの項の和を返す"
  ],
  "引数": { "candidate": "候補" },
  "戻り値": { "amplification": "0 以上の指標。単位は希少度と同じ（自然対数）" }
}
*/
double novelty_amplification(const Candidate& candidate) {
    /* 負の寄与で指標が下がらないよう、各項を 0 以上に切り上げてから足す。 */
    const double own = std::max(0.0, candidate.rarity);
    const double opponent = std::max(0.0, candidate.opponent_response_rarity);
    const double downstream = std::max(0.0, candidate.downstream_novelty);
    return own + opponent + downstream;
}

/*
{
  "責務": { "summarize_coverage": "根手の被覆状態を状態ごとに数える（#350 Coverage Map の集約）" },
  "処理": ["各候補の coverage に対応する添字の件数を 1 増やす"],
  "引数": { "candidates": "根手の候補" },
  "戻り値": { "summary": "状態ごとの件数。候補が空なら全て 0" }
}
*/
CoverageSummary summarize_coverage(const std::vector<Candidate>& candidates) {
    CoverageSummary summary;
    for (const Candidate& candidate : candidates) {
        /* CoverageState の値を添字にして件数を増やす。 */
        ++summary.counts[static_cast<std::size_t>(candidate.coverage)];
    }
    return summary;
}

} // namespace kadoka::shogi::last_maiden
