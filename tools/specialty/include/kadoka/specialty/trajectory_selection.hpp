#pragma once

/*
{
  "責務": "軌跡（手の並び）の候補から、評価の高い軌跡を決定的に1つ選ぶ純粋な比較と選択を提供する（Trajectory Transformer の生成モデルと Core 接続は含まない）",
  "依存": "標準ライブラリのみ",
  "補足": "生成モデル（学習本体）は未実装（依存: 学習基盤）。Core 接続は未実装（依存: Core）。Issue #247"
}
*/

#include <cstddef>
#include <span>
#include <string>
#include <vector>

namespace kadoka::specialty {

// 候補数の上限（#247: 仕様未確定の値。桁は探索候補数の数十に合わせた）
inline constexpr std::size_t kTrajectoryMaxCandidates = 64;

// 軌跡の手数の上限（#247: 仕様未確定の値。桁は計画長の数十手に合わせた）
inline constexpr std::size_t kTrajectoryMaxLength = 32;

/*
{
  "責務": "1つの候補軌跡（手の並びと評価値）を表す",
  "フィールド": {
    "moves": "手の並び（手の文字列の列。先頭が初手）",
    "score": "評価値（有限な実数。大きいほど良い）"
  },
  "補足": "moves は合法性を検査しない。合法手の強制は Game Adapter の責務（Issue #247 の注意）"
}
*/
struct TrajectoryCandidate {
    std::vector<std::string> moves;
    double score = 0.0;
};

/*
{
  "責務": "候補数と軌跡の手数の上限を保持する",
  "フィールド": {
    "max_candidates": "比較する候補数の上限（入力順の先頭から数える。0 は不可）",
    "max_length": "軌跡の手数の上限（超えた手は切り捨てる。0 は不可）"
  }
}
*/
struct TrajectoryLimits {
    std::size_t max_candidates = kTrajectoryMaxCandidates;
    std::size_t max_length = kTrajectoryMaxLength;
};

/*
{
  "責務": "軌跡の選択結果を表す",
  "フィールド": {
    "found": "候補が1つ以上あり選択できたか",
    "index": "選ばれた候補の入力内の位置（found が false の時は 0）",
    "moves": "選ばれた軌跡の手の並び（max_length で切り捨て済み）",
    "score": "選ばれた軌跡の評価値（found が false の時は 0）"
  }
}
*/
struct TrajectorySelection {
    bool found = false;
    std::size_t index = 0;
    std::vector<std::string> moves;
    double score = 0.0;
};

/*
{
  "責務": "候補軌跡の中から評価値が最大の軌跡を決定的に選ぶ",
  "処理": [
    "1: limits の max_candidates と max_length が 0 なら拒否する",
    "2: 入力順の先頭から max_candidates 個までを比較対象にする（超えた候補は見ない）",
    "3: 比較対象の score が有限でなければ拒否する",
    "4: 各候補の moves を max_length 手で切り捨てた列を作る",
    "5: score が大きい候補を優先する",
    "6: score が同じなら切り捨て後の moves を辞書順で比べ、小さい方を優先する",
    "7: それも同じなら入力内の位置が小さい方を優先する",
    "8: 比較対象が無ければ found が false の結果を返す"
  ],
  "引数": {
    "candidates": "候補軌跡の列（入力順が同点解消の最後の規則になる）",
    "limits": "候補数と手数の上限"
  },
  "戻り値": "選ばれた軌跡の TrajectorySelection。候補が空なら found が false",
  "副作用": "なし",
  "エラー": "max_candidates または max_length が 0 なら invalid_argument。比較対象の score が非有限なら invalid_argument"
}
*/
[[nodiscard]] TrajectorySelection select_best_trajectory(std::span<const TrajectoryCandidate> candidates,
                                                         TrajectoryLimits limits);

} // namespace kadoka::specialty
