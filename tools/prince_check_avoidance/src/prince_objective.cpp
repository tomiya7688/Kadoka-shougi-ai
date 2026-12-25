#include "kadoka/prince_check_avoidance/prince_objective.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <vector>

namespace kadoka::prince_check {

/* { "責務": { "preset_weights": "プリセットの係数（暫定値）を返す" }, "処理": [ "プリセットごとに係数を返す", "係数は league 実測の後に定義し直す（#410）" ], "引数": { "profile": "プリセット" }, "戻り値": { "weights": "係数と Strength Guard と選択方式" }, "副作用": {}, "エラー": {} } */
PrinceWeights preset_weights(const PrinceProfile profile) {
    PrinceWeights weights;
    switch (profile) {
    case PrinceProfile::Sane:
        weights.lambda_check = 600.0;   /* { "暫定値": "#410" } */
        weights.weight_within1 = 1.0;   /* { "暫定値": "#410" } */
        weights.weight_within3 = 0.5;   /* { "暫定値": "#410" } */
        weights.weight_route = 10.0;    /* { "暫定値": "#410" } */
        weights.base_weight = 1.0;      /* { "暫定値": "#410" } */
        weights.max_base_loss_cp = 300; /* { "暫定値": "#410" } */
        weights.lexicographic = false;
        weights.respect_outcome_floor = true;
        break;
    case PrinceProfile::Strict:
        weights.lambda_check = 1500.0;  /* { "暫定値": "#410" } */
        weights.weight_within1 = 1.0;   /* { "暫定値": "#410" } */
        weights.weight_within3 = 0.5;   /* { "暫定値": "#410" } */
        weights.weight_route = 30.0;    /* { "暫定値": "#410" } */
        weights.base_weight = 1.0;      /* { "暫定値": "#410" } */
        weights.max_base_loss_cp = 100; /* { "暫定値": "#410" } */
        weights.lexicographic = false;
        weights.respect_outcome_floor = true;
        break;
    case PrinceProfile::NeverCheckMe:
        weights.lambda_check = 1.0;   /* { "暫定値": "#410" } */
        weights.weight_within1 = 1.0; /* { "暫定値": "#410" } */
        weights.weight_within3 = 0.5; /* { "暫定値": "#410" } */
        weights.weight_route = 1.0;   /* { "暫定値": "#410" } */
        weights.base_weight = 1.0;    /* { "暫定値": "#410" } */
        weights.max_base_loss_cp = std::nullopt;
        weights.lexicographic = true;
        weights.respect_outcome_floor = true;
        break;
    case PrinceProfile::PureCheckAvoidance:
        weights.lambda_check = 1000.0; /* { "暫定値": "#410" } */
        weights.weight_within1 = 1.0;  /* { "暫定値": "#410" } */
        weights.weight_within3 = 0.5;  /* { "暫定値": "#410" } */
        weights.weight_route = 10.0;   /* { "暫定値": "#410" } */
        weights.base_weight = 0.0;     /* { "暫定値": "#410" } */
        weights.max_base_loss_cp = std::nullopt;
        weights.lexicographic = false;
        weights.respect_outcome_floor = false;
        break;
    }
    return weights;
}

/* { "責務": { "check_aversion": "候補手の王手診断値から CheckAversion を求める" }, "処理": [ "w1*P(Check≤1) + w3*P(Check≤3) + route*経路数 を計算する" ], "引数": { "profile": "候補手の王手診断値", "weights": "係数" }, "戻り値": { "aversion": "CheckAversion（大きいほど王手を受けやすい）" }, "副作用": {}, "エラー": {} } */
double check_aversion(const CandidateCheckProfile& profile, const PrinceWeights& weights) {
    return weights.weight_within1 * profile.within1 + weights.weight_within3 * profile.within3 +
           weights.weight_route * static_cast<double>(profile.route_count_after);
}

/* { "責務": { "prince_score": "候補手のスコア（base_weight*基準評価 - lambda*CheckAversion）を求める" }, "処理": [ "基準評価に base_weight を掛ける", "CheckAversion に lambda を掛けて引く" ], "引数": { "candidate": "候補手", "weights": "係数" }, "戻り値": { "score": "スコア（大きいほど良い）" }, "副作用": {}, "エラー": {} } */
double prince_score(const PrinceCandidate& candidate, const PrinceWeights& weights) {
    return weights.base_weight * static_cast<double>(candidate.base_cp) -
           weights.lambda_check * candidate.check_aversion;
}

/* { "責務": { "select_prince_index": "Outcome Floor と Strength Guard の制約の内で王子様の目的が最良の候補の添字を選ぶ" }, "処理": [ "係数と候補の値が有限かを検査する", "respect_outcome_floor なら、Outcome Floor を破らない候補があればそれだけに絞る", "max_base_loss_cp があれば、絞った候補の基準評価の最大から許す損失の内に残す", "lexicographic なら経路数・CheckAversion の昇順、基準評価の降順、添字の昇順で選ぶ", "そうでなければスコアが最大の候補を選ぶ（同点は添字の小さい方）" ], "引数": { "candidates": "候補の列", "weights": "係数と制約" }, "戻り値": { "index": "選んだ候補の index。候補が空なら nullopt" }, "副作用": {}, "エラー": { "invalid_argument": "CheckAversion または lambda が非有限、または係数が負の場合" } } */
std::optional<std::size_t> select_prince_index(const std::span<const PrinceCandidate> candidates,
                                               const PrinceWeights& weights) {
    if (!std::isfinite(weights.lambda_check) || weights.lambda_check < 0.0 || !std::isfinite(weights.weight_within1) ||
        weights.weight_within1 < 0.0 || !std::isfinite(weights.weight_within3) || weights.weight_within3 < 0.0 ||
        !std::isfinite(weights.weight_route) || weights.weight_route < 0.0 || !std::isfinite(weights.base_weight) ||
        weights.base_weight < 0.0)
        throw std::invalid_argument("prince: weights must be finite and non-negative");
    for (const PrinceCandidate& candidate : candidates) {
        if (!std::isfinite(candidate.check_aversion))
            throw std::invalid_argument("prince: check_aversion must be finite");
    }
    if (candidates.empty())
        return std::nullopt;

    /* { "確認": "Outcome Floor を破らない候補があれば、その候補だけに絞る" } */
    std::vector<PrinceCandidate> pool;
    if (weights.respect_outcome_floor) {
        for (const PrinceCandidate& candidate : candidates) {
            if (!candidate.outcome_floor_violated)
                pool.push_back(candidate);
        }
    }
    if (pool.empty())
        pool.assign(candidates.begin(), candidates.end());

    /* { "確認": "Strength Guard: 基準評価の最大から許す損失の内に残す" } */
    if (weights.max_base_loss_cp.has_value()) {
        int best_base = pool.front().base_cp;
        for (const PrinceCandidate& candidate : pool)
            best_base = std::max(best_base, candidate.base_cp);
        const long long floor_cp =
            static_cast<long long>(best_base) - static_cast<long long>(*weights.max_base_loss_cp);
        std::erase_if(pool, [floor_cp](const PrinceCandidate& candidate) {
            return static_cast<long long>(candidate.base_cp) < floor_cp;
        });
    }

    const PrinceCandidate* chosen = nullptr;
    for (const PrinceCandidate& candidate : pool) {
        if (chosen == nullptr) {
            chosen = &candidate;
            continue;
        }
        bool better = false;
        if (weights.lexicographic) {
            if (candidate.route_count != chosen->route_count)
                better = candidate.route_count < chosen->route_count;
            else if (candidate.check_aversion != chosen->check_aversion)
                better = candidate.check_aversion < chosen->check_aversion;
            else if (candidate.base_cp != chosen->base_cp)
                better = candidate.base_cp > chosen->base_cp;
            else
                better = candidate.index < chosen->index;
        } else {
            const double score = prince_score(candidate, weights);
            const double best = prince_score(*chosen, weights);
            better = score > best || (score == best && candidate.index < chosen->index);
        }
        if (better)
            chosen = &candidate;
    }
    if (chosen == nullptr)
        throw std::logic_error("prince: no candidate survived the selection");
    return chosen->index;
}

/* { "責務": { "summarize_prince_games": "対局群から王手回避率・敗率・1局あたりの王手被弾数を別々に集計する" }, "処理": [ "局数が 0 なら invalid_argument を投げる", "王手被弾が 0 の局・敗けた局・王手被弾の総数を数える", "各指標を局数で割って別々に返す" ], "引数": { "records": "1局ごとの記録の列" }, "戻り値": { "summary": "別々に集計した指標" }, "副作用": {}, "エラー": { "invalid_argument": "records が空の場合" } } */
PrinceGameSummary summarize_prince_games(std::span<const PrinceGameRecord> records) {
    if (records.empty())
        throw std::invalid_argument("prince: no game records to summarize");
    PrinceGameSummary summary;
    summary.games = records.size();
    std::size_t total_checks = 0;
    std::size_t losses = 0;
    for (const PrinceGameRecord& record : records) {
        if (record.checks_received == 0)
            ++summary.games_without_check;
        if (record.result == PrinceGameResult::Loss)
            ++losses;
        total_checks += record.checks_received;
    }
    const auto games = static_cast<double>(summary.games);
    summary.check_avoidance_rate = static_cast<double>(summary.games_without_check) / games;
    summary.loss_rate = static_cast<double>(losses) / games;
    summary.checks_per_game = static_cast<double>(total_checks) / games;
    return summary;
}

} // namespace kadoka::prince_check
