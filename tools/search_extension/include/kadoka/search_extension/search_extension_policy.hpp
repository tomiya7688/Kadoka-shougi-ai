#pragma once

/* {
  "責務": "枝ごとに深く読む（延長）か浅く読む（削減）かを決める純粋な規則と、深さの配分・上下限・合計の検査を提供する（Issue #255）",
  "依存": "標準ライブラリのみ。評価関数・局面・探索には依存しない",
  "補足": "判定を学習するNNと、探索（alpha_beta_search）への接続は未実装（依存: 学習基盤 / Core）。本モジュールは固定の閾値による規則だけを扱う"
} */

#include <cstdint>
#include <span>

namespace kadoka::search_extension {

/* {
  "責務": "枝の判定結果の種類（通常・延長・削減）を表す",
  "値": {
    "kNormal": "深さを変えない",
    "kExtend": "深く読む（delta は正）",
    "kReduce": "浅く読む（delta は負）"
  }
} */
enum class BranchAction { kNormal, kExtend, kReduce };

/* {
  "責務": "1つの枝に対する判定結果（種類と深さの増減）を保持する",
  "フィールド": {
    "action": "判定の種類。delta の符号と整合していること",
    "delta": "深さの増減。正なら延長手数、負なら削減手数、0なら変更なし"
  }
} */
struct BranchDecision {
    BranchAction action = BranchAction::kNormal;
    int delta = 0;
};

/* {
  "責務": "延長・削減の閾値と上下限、ノードごとの合計の上限を保持する。既定値は歩の価値100点を単位とする既存の評価値の桁に合わせる",
  "フィールド": {
    "extend_gap_max": "延長する最大のスコア差（手が最善手からこの点数以内なら延長候補。既定50は歩の半分）",
    "extend_depth_max": "延長する残り深さの上限（この深さ以下の葉に近い枝だけ延長。既定1）",
    "reduce_gap_min": "削減するスコア差の下限（最善手からこの点数以上悪い枝が削減候補。既定300は歩3枚分）",
    "reduce_depth_min": "削減する残り深さの下限（削減は深さに余裕がある枝だけ。既定3は SearchOptions の既定の深さと同じ）",
    "extension_amount": "延長量（0以上 max_extension 以下。既定1）",
    "max_extension": "1枝の延長量の上限（既定2）",
    "reduction_amount": "削減量（0以上 max_reduction 以下。既定1）",
    "max_reduction": "1枝の削減量の上限（既定2）",
    "max_net_increase": "1ノードの子の延長量の合計から削減量の合計を引いた値の上限（既定1。増えすぎを防ぐ）"
  },
  "補足": "閾値は extend_gap_max < reduce_gap_min を満たすこと。値の妥当性は validate_config で確かめる"
} */
struct ExtensionPolicyConfig {
    int extend_gap_max = 50;
    int extend_depth_max = 1;
    int reduce_gap_min = 300;
    int reduce_depth_min = 3;
    int extension_amount = 1;
    int max_extension = 2;
    int reduction_amount = 1;
    int max_reduction = 2;
    int max_net_increase = 1;
};

/* {
  "責務": "ノードの子の判定結果の合計が上限内かを表す検査結果",
  "フィールド": {
    "within_budget": "全ての枝の増減が上下限内で、合計が max_net_increase 以下ならtrue",
    "net_delta": "全ての枝の増減の合計（延長量の合計から削減量の合計を引いた値）"
  }
} */
struct BudgetResult {
    bool within_budget = true;
    std::int64_t net_delta = 0;
};

/* {
  "責務": "延長・削減の閾値・上下限・合計上限の組み合わせが規則として成り立つかを確かめる",
  "処理": [
    "1: 閾値の順序（extend_gap_max < reduce_gap_min）と深さの下限（reduce_depth_min は1以上）を検査する",
    "2: 延長量・削減量が上下限の範囲に収まるかを検査する",
    "3: 合計上限（max_net_increase）が0以上かを検査する"
  ],
  "引数": { "config": "検査する設定（変更しない）" },
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "規則に反する値があれば std::invalid_argument を送出する"
} */
void validate_config(const ExtensionPolicyConfig& config);

/* {
  "責務": "スコア差と残り深さから、1つの枝を延長・削減・通常のいずれにするかを決める",
  "処理": [
    "1: 設定と入力を検査する",
    "2: スコア差が extend_gap_max 以下で、残り深さが extend_depth_max 以下なら延長を選ぶ",
    "3: スコア差が reduce_gap_min 以上で、残り深さが reduce_depth_min 以上なら削減を選ぶ",
    "4: それ以外は通常（変更なし）を選ぶ"
  ],
  "引数": {
    "config": "延長・削減の設定（変更しない）",
    "score_gap": "最善手の評価値と、この枝の評価値の差（0以上。手番側の視点で、大きいほどこの枝は悪い）",
    "remaining_depth": "この枝の残り深さ（0以上）"
  },
  "戻り値": "枝の判定結果（種類と深さの増減）",
  "副作用": "なし",
  "エラー": "設定が不正、score_gap が負、remaining_depth が負なら std::invalid_argument を送出する",
  "補足": "延長と削減の条件は重ならない（extend_gap_max < reduce_gap_min のため）。学習したNNによる判定は未実装（依存: 学習基盤）"
} */
BranchDecision decide_branch(const ExtensionPolicyConfig& config, int score_gap, int remaining_depth);

/* {
  "責務": "親の残り深さと枝の増減から、子の残り深さを求める。探索の深さの配分の基本式",
  "処理": [
    "1: 子の残り深さを 親の残り深さ - 1 + 増減 として求める",
    "2: 0未満になったら0に丸める"
  ],
  "引数": {
    "parent_remaining_depth": "親ノードの残り深さ（0以上）",
    "delta": "枝の深さの増減（decide_branch の結果の delta）"
  },
  "戻り値": "子ノードの残り深さ（0以上）",
  "副作用": "なし",
  "エラー": "parent_remaining_depth が負なら std::invalid_argument を送出する"
} */
int child_depth(int parent_remaining_depth, int delta);

/* {
  "責務": "1ノードの子の判定結果が、枝ごとの上下限と合計の上限の内側かを検査する",
  "処理": [
    "1: 設定を検査し、各枝の種類と増減の符号が整合するかを確かめる",
    "2: 各枝の増減が -max_reduction 以上 max_extension 以下かを確かめる",
    "3: 増減の合計を求め、max_net_increase 以下かを確かめる"
  ],
  "引数": {
    "config": "延長・削減の設定（変更しない）",
    "decisions": "ノードの各子の判定結果（変更しない）"
  },
  "戻り値": "検査結果（合計の増減と、上下限内かどうか）",
  "副作用": "なし",
  "エラー": "設定が不正、または action と delta の符号が整合しない枝があれば std::invalid_argument を送出する",
  "補足": "上下限を外れた枝があっても例外にせず within_budget を false にする。呼び出し側がその枝を通常に戻すなどの対応を決める"
} */
BudgetResult check_node_budget(const ExtensionPolicyConfig& config, std::span<const BranchDecision> decisions);

} // namespace kadoka::search_extension
