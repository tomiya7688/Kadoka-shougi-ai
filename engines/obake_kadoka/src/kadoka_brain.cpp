#include "kadoka/obake_kadoka/kadoka_brain.hpp"

#include <algorithm>
#include <cstdint>
#include <numeric>
#include <stdexcept>

namespace kadoka::shogi::obake_kadoka {
namespace {

// 到達マス数の加点に使う上限。広く動けることを重視しすぎないため
constexpr std::size_t kMobilityCap = 20;

// 前へ進む手に与える小さな好みの点
constexpr std::int64_t kForwardTinyBonus = 2;

/* {
  "責務": { "ScoredCandidate": "候補1つの採点結果を保持する" },
  "フィールド": {
    "base": "基礎点（取れる・到達数・好み・揺れの合計）",
    "total": "基礎点に一局の経験の点を加えた合計点",
    "pref": "一局の経験の好み（-100〜100）",
    "hit": "鍵に経験があったか"
  }
} */
struct ScoredCandidate {
    std::int64_t base{0};
    std::int64_t total{0};
    int pref{0};
    bool hit{false};
};

/* {
  "責務": { "best_in": "指定した添字の集合から合計点が最大の候補を選ぶ" },
  "処理": ["合計点が大きい方を採る", "同点なら添字の小さい方を採る"],
  "引数": { "scored": "全候補の採点結果（添字が候補の添字と一致する）", "pool": "選ぶ対象の添字" },
  "戻り値": { "index": "選ばれた添字" },
  "エラー": { "std::invalid_argument": "pool が空の時" }
} */
std::size_t best_in(const std::vector<ScoredCandidate>& scored, const std::vector<std::size_t>& pool) {
    if (pool.empty()) {
        throw std::invalid_argument("評価対象の候補が空です");
    }
    std::size_t best = pool.front();
    for (const std::size_t index : pool) {
        if (scored[index].total > scored[best].total || (scored[index].total == scored[best].total && index < best)) {
            best = index;
        }
    }
    return best;
}

} // namespace

KadokaDecision KadokaBrain::choose(const std::vector<KadokaCandidate>& candidates, const KadokaEpisodeMemory& memory,
                                   const KadokaConfig& config, KadokaRandom& rng,
                                   const KadokaDistractionOutcome& distraction) const {
    if (candidates.empty()) {
        throw std::invalid_argument("候補が空のため選べません");
    }

    // 無駄な推論の影響。起きた時だけ予算と候補数を減らす
    const std::uint32_t budget_before = config.exploration_budget;
    const std::uint32_t cost = distraction.occurred ? distraction.exploration_cost : 0U;
    const std::uint32_t budget_after = budget_before > cost ? budget_before - cost : 0U;
    const std::uint32_t limit_before = std::max<std::uint32_t>(1U, config.candidate_limit);
    const std::uint32_t cut = distraction.occurred ? distraction.candidate_cut : 0U;
    const std::uint32_t limit_after = limit_before > cut ? std::max<std::uint32_t>(1U, limit_before - cut) : 1U;

    // 候補ごとの採点。乱数は生成順に消費し、同じ入力なら同じ点になる
    std::vector<ScoredCandidate> scored(candidates.size());
    std::uint32_t budget = budget_after;
    for (std::size_t index = 0; index < candidates.size(); ++index) {
        const KadokaCandidate& candidate = candidates[index];
        const auto noise_range = static_cast<std::uint32_t>(std::max(0, config.noise_amplitude)) + 1U;
        const auto noise = static_cast<std::int64_t>(rng.below(noise_range));
        const auto mobility = static_cast<std::int64_t>(std::min(candidate.mobility, kMobilityCap));
        std::int64_t base = static_cast<std::int64_t>(config.mobility_weight) * mobility + noise;
        if (candidate.capture) {
            base += config.capture_weight;
        }
        if (candidate.forward_delta > 0) {
            base += kForwardTinyBonus;
        }
        // 王手の候補は好み、玉が取られうると見える候補は減点する（知覚上の違法の目安）
        if (candidate.gives_check) {
            base += config.check_bonus;
        }
        if (candidate.exposes_king) {
            base -= config.king_exposure_penalty;
        }
        // 打ち歩詰めは違法手なので減点する（Core の合法手判定で見つけた手だけ）
        if (candidate.drop_mate) {
            base -= config.uchifuzume_penalty;
        }
        // 駒損と玉の安全度（#495 の考え方を、かどか自身の知覚の値で使う。既定は 0 で無効）
        base += static_cast<std::int64_t>(config.material_weight) * candidate.captured_value;
        base += static_cast<std::int64_t>(config.king_guard_weight) * candidate.king_guards;

        ScoredCandidate& entry = scored[index];
        entry.base = base;
        if (config.episode_memory_enabled) {
            entry.pref = memory.preference(candidate);
            entry.hit = memory.find(candidate).has_value();
        }
        std::int64_t memory_term = static_cast<std::int64_t>(config.memory_weight) * entry.pref / 100;
        // 減点されている手でも、予算が残っていれば確率で減点を無視して試す
        if (entry.pref < 0 && budget > 0U && rng.roll_per_10000(config.exploration_per_10000)) {
            --budget;
            memory_term = 0;
        }
        entry.total = base + memory_term;
    }

    // 基礎点の順に並べ、上位を評価対象にする。同点は生成順（添字）で決める
    std::vector<std::size_t> order(candidates.size());
    std::iota(order.begin(), order.end(), std::size_t{0});
    std::stable_sort(order.begin(), order.end(),
                     [&scored](std::size_t lhs, std::size_t rhs) { return scored[lhs].base > scored[rhs].base; });
    const std::size_t before_count = std::min<std::size_t>(limit_before, order.size());
    const std::size_t after_count = std::min<std::size_t>(limit_after, order.size());
    const std::vector<std::size_t> eligible_before(order.begin(),
                                                   order.begin() + static_cast<std::ptrdiff_t>(before_count));
    const std::vector<std::size_t> eligible_after(order.begin(),
                                                  order.begin() + static_cast<std::ptrdiff_t>(after_count));

    // 無駄な推論が無ければ選ばれたはずの手と比べて、影響の有無を決める
    const std::size_t best_before = best_in(scored, eligible_before);
    const std::size_t best_after = best_in(scored, eligible_after);

    const KadokaCandidate& chosen = candidates[best_after];
    KadokaDecision decision{};
    decision.candidate_index = best_after;
    decision.candidate = chosen;
    decision.score = static_cast<std::int32_t>(scored[best_after].total);
    decision.eligible_before = before_count;
    decision.eligible_after = after_count;
    decision.limit_before = limit_before;
    decision.limit_after = limit_after;
    decision.budget_before = budget_before;
    decision.budget_after = budget_after;
    decision.distraction_affected = best_before != best_after;
    decision.memory_hit = scored[best_after].hit;
    decision.memory_preference = scored[best_after].pref;

    // 理由の順序は ManyPlaces・CanCapture・SelectedHere に固定する
    if (!chosen.drop && chosen.mobility >= config.mobility_many_threshold) {
        decision.reasons.push_back(KadokaReason::ManyPlaces);
    }
    if (chosen.capture) {
        decision.reasons.push_back(KadokaReason::CanCapture);
    }
    decision.reasons.push_back(KadokaReason::SelectedHere);
    return decision;
}

} // namespace kadoka::shogi::obake_kadoka
