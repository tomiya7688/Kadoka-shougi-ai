#include "kadoka/path_aware/candidate_evaluator.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <string>
#include <utility>

namespace kadoka::path_aware {

namespace {

/*
{
  "責務": {
    "require_finite": "係数が有限値であることを検査する"
  },
  "引数": {
    "value": "検査する係数"
  },
  "戻り値": [],
  "副作用": "なし",
  "エラー": "NaNまたは無限大ならstd::invalid_argument"
}
*/
void require_finite(double value) {
    if (!std::isfinite(value)) {
        throw std::invalid_argument("path-aware weight must be finite");
    }
}

/*
{
  "責務": {
    "require_candidate": "候補手が空でないことを検査する"
  },
  "引数": {
    "move_usi": "検査する候補手"
  },
  "戻り値": [],
  "副作用": "なし",
  "エラー": "空ならstd::invalid_argument"
}
*/
void require_candidate(std::string_view move_usi) {
    if (move_usi.empty()) {
        throw std::invalid_argument("candidate move must not be empty");
    }
}

} // namespace

/*
{
  "責務": {
    "extract_path_features": "経路履歴から候補手の特徴量を取り出す"
  },
  "処理": [
    "候補手を検査する",
    "保持着手列で候補手の出現回数を数える",
    "末尾の着手と一致するか調べる"
  ],
  "引数": {
    "history": "現在局面と着手経路",
    "move_usi": "候補手のUSI"
  },
  "戻り値": {
    "PathFeatures": "候補手の特徴量"
  },
  "副作用": "なし",
  "エラー": "move_usiが空ならstd::invalid_argument"
}
*/
PathFeatures extract_path_features(const kadoka::shogi::ai_package::PathHistory& history, std::string_view move_usi) {
    require_candidate(move_usi);
    const std::vector<std::string>& moves = history.moves_usi();
    const std::string move(move_usi);

    PathFeatures features{};
    features.repeat_count = static_cast<std::size_t>(std::count(moves.begin(), moves.end(), move));
    features.is_last_move = !moves.empty() && moves.back() == move;
    return features;
}

/*
{
  "責務": {
    "PathAwareEvaluator": "係数の有無を指定して評価器を作る"
  },
  "処理": [
    "係数が有限値か検査する",
    "係数を保存する"
  ],
  "引数": {
    "weights": "線形モデルの係数。std::nulloptなら空モデル"
  },
  "戻り値": [],
  "副作用": "なし",
  "エラー": "係数に非有限値があればstd::invalid_argument"
}
*/
PathAwareEvaluator::PathAwareEvaluator(std::optional<LinearWeights> weights) : weights_(std::move(weights)) {
    if (weights_.has_value()) {
        require_finite(weights_->bias);
        require_finite(weights_->repeat_weight);
        require_finite(weights_->last_move_weight);
    }
}

/*
{
  "責務": {
    "has_model": "学習モデルの係数を持つかを返す"
  },
  "処理": [
    "係数の有無を参照する"
  ],
  "戻り値": "係数を持つならtrue、fallbackならfalse",
  "副作用": "なし"
}
*/
bool PathAwareEvaluator::has_model() const noexcept {
    return weights_.has_value();
}

/*
{
  "責務": {
    "evaluate": "経路特徴量から候補手ごとの評価値を作る"
  },
  "処理": [
    "候補手を検査する",
    "モデルがあれば係数で線形結合する",
    "線形結合の和が有限か検査する",
    "無ければ0.0を入れる"
  ],
  "引数": {
    "history": "現在局面と着手経路",
    "candidates_usi": "評価する候補手のUSI一覧"
  },
  "戻り値": "候補手ごとのCandidateScore（入力と同じ順序）",
  "副作用": "なし",
  "エラー": "空の候補手、または和が無限大・NaNになる場合はstd::invalid_argument"
}
*/
std::vector<CandidateScore> PathAwareEvaluator::evaluate(const kadoka::shogi::ai_package::PathHistory& history,
                                                         const std::vector<std::string>& candidates_usi) const {
    std::vector<CandidateScore> result;
    result.reserve(candidates_usi.size());

    for (const std::string& move : candidates_usi) {
        require_candidate(move);
        if (!weights_.has_value()) {
            /* 空モデルでは局面・経路に依らず中立値0.0を返す（fallback）。 */
            result.push_back(CandidateScore{move, 0.0, false});
            continue;
        }

        const PathFeatures features = extract_path_features(history, move);
        const double score = weights_->bias + weights_->repeat_weight * static_cast<double>(features.repeat_count) +
                             weights_->last_move_weight * (features.is_last_move ? 1.0 : 0.0);
        /* 有限な係数でも和が無限大・NaNになり得るため、評価値を保存する前に検査する。 */
        if (!std::isfinite(score)) {
            throw std::invalid_argument("path-aware score must be finite");
        }
        result.push_back(CandidateScore{move, score, true});
    }
    return result;
}

/*
{
  "責務": {
    "rank_candidates": "評価値の高い順に候補手を並べる"
  },
  "処理": [
    "評価器で候補ごとの評価値を作る",
    "評価値の降順へ安定ソートする（同点は入力順）"
  ],
  "引数": {
    "evaluator": "使う評価器",
    "history": "現在局面と着手経路",
    "candidates_usi": "並べる候補手のUSI一覧"
  },
  "戻り値": "評価値の高い順のCandidateScore一覧",
  "副作用": "なし",
  "エラー": "評価器が投げた std::invalid_argument をそのまま送出する"
}
*/
std::vector<CandidateScore> rank_candidates(const CandidateEvaluator& evaluator,
                                            const kadoka::shogi::ai_package::PathHistory& history,
                                            const std::vector<std::string>& candidates_usi) {
    std::vector<CandidateScore> ranked = evaluator.evaluate(history, candidates_usi);
    std::stable_sort(ranked.begin(), ranked.end(),
                     [](const CandidateScore& lhs, const CandidateScore& rhs) { return lhs.score > rhs.score; });
    return ranked;
}

} // namespace kadoka::path_aware
