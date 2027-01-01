#include "kadoka/specialty/objective_runner.hpp"

#include <exception>
#include <utility>

namespace kadoka::specialty {

/* {
  "責務": "neutral_objective_result: 評価できなかった候補に使う中立結果（score 0・confidence 0・内訳なし）を返す",
  "処理": ["score を 0 にする", "confidence を 0 にする", "内訳を空にする"],
  "引数": {},
  "戻り値": "統合で specialty 成分の重みが 0 になる中立結果",
  "副作用": "なし",
  "エラー": "なし",
  "補足": "confidence 0 は final_score で specialty 成分を重み 0 として扱われる（基準評価だけで決まる）"
} */
ObjectiveResult neutral_objective_result() {
    ObjectiveResult result;
    result.score = 0.0;
    result.confidence = 0.0;
    return result;
}

/* {
  "責務": "evaluate_candidates: 候補手を順に Objective で評価し、各候補の状態と結果の列を返す",
  "処理": [
    "候補を先頭から順に処理する",
    "キャンセル要求が立っていれば、その候補以降を Cancelled にして中立結果を入れる",
    "Objective の evaluate を呼び、結果を validate_objective_result で検査する",
    "std::exception が出た、または検査に失敗した候補は Fallback にして中立結果を入れる",
    "成功した候補は Evaluated にする"
  ],
  "引数": {
    "objective": "評価に使う Objective",
    "candidates": "評価する候補の列",
    "episode": "対局状態（変更しない）",
    "cancel": "キャンセル要求のフラグ（nullptr なら要求なし）"
  },
  "戻り値": "candidates と同じ長さ・同じ順の CandidateEvaluation の列",
  "副作用": "なし（episode と candidates を変更しない）",
  "エラー": "std::exception 以外は呼び出し側へ伝播する。候補ごとの失敗は Fallback として返す",
  "補足": "同じ入力・同じフラグなら同じ結果になる。キャンセルは一度立つと以降の候補すべてに効く"
} */
std::vector<CandidateEvaluation> evaluate_candidates(const SpecialtyObjective& objective,
                                                     const std::vector<CandidateContext>& candidates,
                                                     const EpisodeState& episode, const std::atomic<bool>* cancel) {
    std::vector<CandidateEvaluation> evaluations;
    evaluations.reserve(candidates.size());

    // 一度キャンセルを観測したら、以降の候補もすべて未評価のままにする（途中で再開しない）
    bool cancelled = false;
    for (const CandidateContext& candidate : candidates) {
        if (!cancelled && cancel != nullptr && cancel->load(std::memory_order_acquire))
            cancelled = true;

        CandidateEvaluation evaluation;
        if (cancelled) {
            evaluation.status = EvaluationStatus::Cancelled;
            evaluation.result = neutral_objective_result();
            evaluations.push_back(std::move(evaluation));
            continue;
        }

        try {
            ObjectiveResult result = objective.evaluate(candidate, episode);
            // 範囲外や NaN の結果は採用せず、失敗として中立結果に落とす
            validate_objective_result(result);
            evaluation.status = EvaluationStatus::Evaluated;
            evaluation.result = std::move(result);
        } catch (const std::exception& error) {
            evaluation.status = EvaluationStatus::Fallback;
            evaluation.result = neutral_objective_result();
            evaluation.error_message = error.what();
        }
        evaluations.push_back(std::move(evaluation));
    }
    return evaluations;
}

} // namespace kadoka::specialty
