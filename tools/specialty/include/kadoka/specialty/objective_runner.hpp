#pragma once

/* {
  "責務": "候補手の列を SpecialtyObjective で評価し、キャンセルと評価失敗を中立な結果へ落とす実行器を提供する",
  "依存": ["kadoka_shogi_specialty（CandidateContext・SpecialtyObjective・EpisodeState）"]
} */

#include "kadoka/specialty/candidate_context.hpp"
#include "kadoka/specialty/episode_state.hpp"
#include "kadoka/specialty/objective.hpp"

#include <atomic>
#include <cstdint>
#include <string>
#include <vector>

namespace kadoka::specialty {

/* {
  "責務": "EvaluationStatus: 候補1手の評価がどう終わったかを表す",
  "値": {
    "Evaluated": "Objective が範囲内の結果を返した",
    "Fallback": "Objective が例外を投げた、または結果が範囲外だったため中立結果を使う",
    "Cancelled": "キャンセル要求の後だったため評価せず中立結果を使う"
  },
  "副作用": "なし",
  "エラー": "なし"
} */
enum class EvaluationStatus : std::uint8_t {
    Evaluated,
    Fallback,
    Cancelled,
};

/* {
  "責務": "CandidateEvaluation: 候補1手の評価状態・結果・失敗理由をまとめる",
  "フィールド": {
    "status": "評価の終わり方",
    "result": "統合に使う評価結果（Fallback と Cancelled では中立結果）",
    "error_message": "Fallback の失敗理由。無ければ空文字列（ログ用）"
  },
  "副作用": "なし",
  "エラー": "なし"
} */
struct CandidateEvaluation {
    EvaluationStatus status{EvaluationStatus::Evaluated};
    ObjectiveResult result{};
    std::string error_message{};
};

/* {
  "責務": "neutral_objective_result: 評価できなかった候補に使う中立結果（score 0・confidence 0・内訳なし）を返す",
  "処理": ["score を 0 にする", "confidence を 0 にする", "内訳を空にする"],
  "引数": {},
  "戻り値": "統合で specialty 成分の重みが 0 になる中立結果",
  "副作用": "なし",
  "エラー": "なし",
  "補足": "confidence 0 は final_score で specialty 成分を重み 0 として扱われる（基準評価だけで決まる）"
} */
[[nodiscard]] ObjectiveResult neutral_objective_result();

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
    "candidates": "評価する候補の列（before は評価中有効であること）",
    "episode": "対局状態（変更しない）",
    "cancel": "キャンセル要求のフラグ（nullptr なら要求なし）"
  },
  "戻り値": "candidates と同じ長さ・同じ順の CandidateEvaluation の列",
  "副作用": "なし（episode と candidates を変更しない）",
  "エラー": "std::exception 以外は呼び出し側へ伝播する。候補ごとの失敗は Fallback として返す",
  "補足": "同じ入力・同じフラグなら同じ結果になる。キャンセルは未評価の候補にだけ効く"
} */
[[nodiscard]] std::vector<CandidateEvaluation> evaluate_candidates(const SpecialtyObjective& objective,
                                                                   const std::vector<CandidateContext>& candidates,
                                                                   const EpisodeState& episode,
                                                                   const std::atomic<bool>* cancel);

} // namespace kadoka::specialty
