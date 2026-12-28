#pragma once

// {
//   責務: [SearchEvidence: 既存探索の結果を、Objective・Selector・説明器が共通に読める構造化証拠として表す],
//   依存: [kadoka_shogi_core（Move）]
// }

#include "kadoka/types.hpp"

#include <cstdint>
#include <vector>

namespace kadoka::search_evidence {

using shogi::Move;

/* {
  "責務": { "SearchEvidence": "1局面の探索結果（評価値・深さ・探索量・読み筋・完了の有無・不確実性）を共通の形で保持する" },
  "フィールド": {
    "depth": "探索の深さ（0以上）",
    "score_cp": "先手視点ではなく、局面の手番側から見た評価値（センチポーン）",
    "nodes": "探索したノード数",
    "pv": "読み筋（先頭が探索で選ばれた手）",
    "complete": "探索が途中打ち切りなしで終わったか",
    "uncertainty": "評価値の不確実性（有限かつ0以上）"
  },
  "補足": [
    "探索の実行はこの型の責務ではない。既存探索の結果を詰めるだけで、別の探索器を生成しない",
    "complete=false の場合の uncertainty は、呼び出し側の探索方式が決める"
  ]
} */
struct SearchEvidence {
    int depth = 0;
    int score_cp = 0;
    std::uint64_t nodes = 0;
    std::vector<Move> pv;
    bool complete = false;
    double uncertainty = 0.0;
};

/* {
  "責務": { "validate_search_evidence": "SearchEvidence が共通契約を満たすか検査する" },
  "処理": [
    "depth が負でないことを確かめる",
    "uncertainty が有限かつ0以上であることを確かめる",
    "pv の各手が空の駒打ちでないことを確かめる"
  ],
  "引数": { "evidence": "検査する探索結果" },
  "戻り値": [],
  "副作用": { "なし": "引数を変更しない" },
  "エラー": {
    "std::invalid_argument": "depth が負、uncertainty が NaN・無限大・負、または pv に駒種が無い駒打ちがある場合"
  }
} */
void validate_search_evidence(const SearchEvidence& evidence);

} // namespace kadoka::search_evidence
