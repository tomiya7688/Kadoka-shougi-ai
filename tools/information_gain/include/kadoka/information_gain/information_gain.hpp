#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace kadoka::information_gain {

/* {
  "責務": "[BranchEstimate: 1つの探索枝の評価値・評価の散らばり・訪問回数を保持する]",
  "フィールド": "[evaluation: 評価値の平均（有限値）] [stddev: 1回の評価のばらつき（0以上の有限値）] [visits: これまでに調べた回数]"
} */
struct BranchEstimate {
    double evaluation = 0.0;
    double stddev = 0.0;
    std::uint64_t visits = 0;
};

/* {
  "責務": "[InformationGainPolicy: 事前の不確かさと、評価値・情報価値の重みを設定する]",
  "フィールド": "[prior_visits: 事前の知識を訪問回数に換算した想定回数（有限かつ0より大きい値）] [evaluation_weight: 評価値の重み（0以上の有限値）] [information_weight: 情報価値の重み（0以上の有限値）]",
  "補足": "[重みの初期値 1.0 は既存の重み付き集計（tools/priority_sampler）と同じく相対比較のための値で、調整は #285 の後続評価で行う]"
} */
struct InformationGainPolicy {
    double prior_visits = 1.0;
    double evaluation_weight = 1.0;
    double information_weight = 1.0;
};

/* {
  "責務": "[BranchScore: 枝ごとの情報価値と、評価値と情報価値の重み付き和を保持する]",
  "フィールド": "[information: 1回調べたときの不確かさの減少量（0以上）] [score: evaluation_weight * 評価値 + information_weight * 情報価値]"
} */
struct BranchScore {
    double information = 0.0;
    double score = 0.0;
};

/* {
  "責務": "[information_value: 枝を1回調べたときに減る不確かさ（標準誤差）の量を返す]",
  "処理": [
    "1: 標準誤差 stddev / sqrt(visits + prior_visits) を、現在と1回後について求める",
    "2: 現在の値から1回後の値を引き、0以上の減少量として返す"
  ],
  "引数": "[branch: 評価値・ばらつき・訪問回数] [prior_visits: 事前の想定訪問数（有限かつ0より大きい）]",
  "戻り値": "[information: 不確かさの減少量（0以上の有限値）]",
  "エラー": "[prior_visits が0以下または非有限、stddev が負または非有限なら invalid_argument]",
  "副作用": "[引数を変更しない]",
  "補足": "[訪問回数が増えるほど減少量は小さくなる。評価値には依存しない]"
} */
[[nodiscard]] double information_value(const BranchEstimate& branch, double prior_visits);

/* {
  "責務": "[score_branches: 各枝の情報価値と重み付き和の得点を、入力順に求める]",
  "処理": [
    "1: 設定と全枝の値を検証する",
    "2: 各枝の情報価値を information_value で求める",
    "3: evaluation_weight * 評価値 + information_weight * 情報価値 を得点として求める"
  ],
  "引数": "[branches: 探索枝の一覧] [policy: 事前想定と重み]",
  "戻り値": "[scores: 入力と同じ順の得点一覧。空入力なら空]",
  "エラー": "[設定や枝の値が不正なら invalid_argument] [得点が非有限になる場合は overflow_error]",
  "副作用": "[入力を変更しない]",
  "補足": "[評価値と情報価値は同じ評価値の単位で比べるため、正規化はしない]"
} */
[[nodiscard]] std::vector<BranchScore> score_branches(std::span<const BranchEstimate> branches,
                                                      const InformationGainPolicy& policy = {});

/* {
  "責務": "[select_branch: 評価値と情報価値の重み付き和が最大の枝の添字を返す]",
  "処理": [
    "1: score_branches で全枝の得点を求める",
    "2: 添字の小さい順に走査し、厳密に大きい得点だけで置き換える",
    "3: 同点は枝番号の小さい方を選ぶ"
  ],
  "引数": "[branches: 探索枝の一覧（1つ以上）] [policy: 事前想定と重み]",
  "戻り値": "[index: 選ばれた枝の添字]",
  "エラー": "[枝が空なら invalid_argument] [その他の不正値は score_branches と同じ]",
  "副作用": "[入力を変更しない]",
  "補足": "[探索木への接続（子選択戦略としての利用）は未実装（依存: Core / 探索）。#285 の後続作業で行う]"
} */
[[nodiscard]] std::size_t select_branch(std::span<const BranchEstimate> branches,
                                        const InformationGainPolicy& policy = {});

} // namespace kadoka::information_gain
