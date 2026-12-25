#include "kadoka/search_extension/search_extension_policy.hpp"

#include <algorithm>
#include <stdexcept>

namespace kadoka::search_extension {
namespace {

/* {
  "責務": "条件が偽なら、規則違反の理由を添えて invalid_argument を送出する",
  "処理": [ "1: 条件が偽なら例外を送出する" ],
  "引数": { "condition": "成り立つべき条件", "message": "失敗理由" },
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "条件が偽なら std::invalid_argument"
} */
void require(const bool condition, const char* message) {
    if (!condition)
        throw std::invalid_argument(message);
}

/* {
  "責務": "decide_branch の判定で使う増減の符号と種類が一致するかを、1枝ぶん確かめる",
  "処理": [ "1: 種類ごとに増減の符号（正・負・0）が一致するかを調べる" ],
  "引数": { "decision": "検査する枝の判定結果" },
  "戻り値": "整合していれば true",
  "副作用": "なし",
  "エラー": "なし"
} */
bool is_consistent(const BranchDecision& decision) {
    switch (decision.action) {
    case BranchAction::kExtend:
        return decision.delta > 0;
    case BranchAction::kReduce:
        return decision.delta < 0;
    case BranchAction::kNormal:
        return decision.delta == 0;
    }
    return false;
}

} // namespace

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
void validate_config(const ExtensionPolicyConfig& config) {
    // 延長と削減の閾値が重ならないように、延長側の上限は削減側の下限より小さくする。
    require(config.extend_gap_max >= 0, "extend_gap_max must be non-negative");
    require(config.reduce_gap_min > config.extend_gap_max, "reduce_gap_min must be greater than extend_gap_max");
    require(config.extend_depth_max >= 0, "extend_depth_max must be non-negative");
    require(config.reduce_depth_min >= 1, "reduce_depth_min must be at least 1");
    require(config.max_extension >= 0, "max_extension must be non-negative");
    require(config.max_reduction >= 0, "max_reduction must be non-negative");
    require(config.extension_amount >= 0 && config.extension_amount <= config.max_extension,
            "extension_amount must be within [0, max_extension]");
    require(config.reduction_amount >= 0 && config.reduction_amount <= config.max_reduction,
            "reduction_amount must be within [0, max_reduction]");
    require(config.max_net_increase >= 0, "max_net_increase must be non-negative");
}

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
    "score_gap": "最善手の評価値と、この枝の評価値の差（0以上）",
    "remaining_depth": "この枝の残り深さ（0以上）"
  },
  "戻り値": "枝の判定結果（種類と深さの増減）",
  "副作用": "なし",
  "エラー": "設定が不正、score_gap が負、remaining_depth が負なら std::invalid_argument を送出する",
  "補足": "延長と削減の条件は重ならない。学習したNNによる判定は未実装（依存: 学習基盤）"
} */
BranchDecision decide_branch(const ExtensionPolicyConfig& config, const int score_gap, const int remaining_depth) {
    validate_config(config);
    require(score_gap >= 0, "score_gap must be non-negative");
    require(remaining_depth >= 0, "remaining_depth must be non-negative");

    // 最善手に近く、葉に近い枝は、延長して深く読む。
    if (score_gap <= config.extend_gap_max && remaining_depth <= config.extend_depth_max &&
        config.extension_amount > 0) {
        return BranchDecision{BranchAction::kExtend, config.extension_amount};
    }
    // 明らかに悪く、深さに余裕がある枝は、削減して浅く読む。
    if (score_gap >= config.reduce_gap_min && remaining_depth >= config.reduce_depth_min &&
        config.reduction_amount > 0) {
        return BranchDecision{BranchAction::kReduce, -config.reduction_amount};
    }
    return BranchDecision{BranchAction::kNormal, 0};
}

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
int child_depth(const int parent_remaining_depth, const int delta) {
    require(parent_remaining_depth >= 0, "parent_remaining_depth must be non-negative");
    // 親の残り深さは1手分減り、枝の増減を足す。結果が負なら葉（0）として扱う。
    return std::max(0, parent_remaining_depth - 1 + delta);
}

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
  "補足": "上下限を外れた枝があっても例外にせず within_budget を false にする"
} */
BudgetResult check_node_budget(const ExtensionPolicyConfig& config, const std::span<const BranchDecision> decisions) {
    validate_config(config);

    BudgetResult result{};
    bool within = true;
    for (const BranchDecision& decision : decisions) {
        require(is_consistent(decision), "branch action must match the sign of delta");
        // 1枝の増減が上下限の外なら、合計に関係なく範囲外とする。
        if (decision.delta > config.max_extension || decision.delta < -config.max_reduction)
            within = false;
        result.net_delta += decision.delta;
    }
    // 合計が上限を超えると、ノード全体で探索が増えすぎるため範囲外とする。
    if (result.net_delta > config.max_net_increase)
        within = false;
    result.within_budget = within;
    return result;
}

} // namespace kadoka::search_extension
