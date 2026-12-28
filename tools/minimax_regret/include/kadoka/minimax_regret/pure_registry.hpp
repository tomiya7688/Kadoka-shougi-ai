#pragma once

/* {
  "責務": {
    "PureRegretRegistry": "後悔の手法を Pure/Reference の機械名で登録し、機械名から集約方式を作る（#374 の Pure/Reference 登録）"
  },
  "依存": [
    "kadoka_shogi_minimax_regret（RegretCriterion と各方式）"
  ]
} */

#include "kadoka/minimax_regret/minimax_regret.hpp"

#include <memory>
#include <span>
#include <string_view>

namespace kadoka::minimax_regret {

/* {
  "責務": {
    "kReferenceCvarAlpha": "参照の CVaR 方式で使う後悔の大きい側の割合の初期値（設定化は #374 の後続）"
  },
  "補足": [
    "0より大きく1以下であること"
  ]
} */
inline constexpr double kReferenceCvarAlpha = 0.2;

/* {
  "責務": {
    "PureRegretEntry": "1つの Pure/Reference 登録（機械名・表示名・集約方式の名前・主担当かどうか）を保持する"
  },
  "フィールド": {
    "id": "機械名（pure_ で始まる識別子）",
    "display_name": "表示名（Tomiya pure <手法名> AI）",
    "criterion": "集約方式の name()",
    "primary": "主担当なら true、参照なら false"
  }
} */
struct PureRegretEntry {
    std::string_view id;
    std::string_view display_name;
    std::string_view criterion;
    bool primary;
};

/* {
  "責務": {
    "pure_regret_entries": "登録済みの Pure/Reference の一覧を返す"
  },
  "処理": [
    "静的な登録表を返す"
  ],
  "引数": [],
  "戻り値": {
    "entries": "登録の一覧（先頭が主担当 pure_minimax_regret_v1）"
  },
  "副作用": [],
  "エラー": [
    "なし"
  ]
} */
[[nodiscard]] std::span<const PureRegretEntry> pure_regret_entries();

/* {
  "責務": {
    "make_pure_regret_criterion": "機械名から集約方式を作る（未登録の名前は拒否する）"
  },
  "処理": [
    "登録表から機械名を探す",
    "方式の種類に応じて既定の値で方式を作る"
  ],
  "引数": {
    "id": "登録の機械名"
  },
  "戻り値": {
    "criterion": "作った集約方式"
  },
  "副作用": [],
  "エラー": [
    "未登録の機械名は invalid_argument"
  ]
} */
[[nodiscard]] std::unique_ptr<RegretCriterion> make_pure_regret_criterion(std::string_view id);

} // namespace kadoka::minimax_regret
