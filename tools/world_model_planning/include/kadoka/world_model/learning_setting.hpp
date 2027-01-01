#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace kadoka::world_model {

/*
{
  "責務": { "kDefaultUnrollLength": "学習時に潜在遷移を先へ展開する既定の長さを定める" },
  "補足": ["#498 の初期比較の値 5 に合わせる。実測後に見直す（#301）"]
}
*/
inline constexpr std::int32_t kDefaultUnrollLength = 5;

/*
{
  "責務": { "LossBreakdown": "policy・value・reward・consistency の損失を、合算せずに別々に保持する" },
  "フィールド": {
    "policy": "policy の損失。有限かつ 0 以上でなければならない（#498 #500 の別計測）",
    "value": "value の損失。有限かつ 0 以上でなければならない（#498 #500 の別計測）",
    "reward": "reward の損失。有限かつ 0 以上でなければならない（#498 #500 の別計測）",
    "consistency": "潜在表現の整合の損失。有限かつ 0 以上でなければならない（#498 #500 の別計測）"
  },
  "補足": [
    "損失の重み付き合計は、重みの仕様が未定のため本構造体に含めない（仕様不足）"
  ]
}
*/
struct LossBreakdown {
    double policy{0.0};
    double value{0.0};
    double reward{0.0};
    double consistency{0.0};
};

/*
{
  "責務": { "validate_learning_setting": "学習の unroll 長と損失の別計測の値が規則を満たすかを検査し、違反の説明を返す" },
  "処理": [
    "unroll_length が 1 以上かを調べる",
    "損失の各項目が有限で 0 以上かを、policy・value・reward・consistency の順に調べる",
    "違反ごとに日本語の説明を errors へ追加する"
  ],
  "引数": {
    "unroll_length": "潜在遷移を展開する長さ",
    "losses": "別々に計測した損失"
  },
  "戻り値": { "errors": "違反ごとの説明の配列。空なら規則を満たす" },
  "副作用": "なし。入力を変更しない",
  "補足": ["学習の実行、checkpoint の読み書き、学習基盤への接続は行わない（依存: 学習基盤）"]
}
*/
[[nodiscard]] std::vector<std::string> validate_learning_setting(std::int32_t unroll_length,
                                                                 const LossBreakdown& losses);

} // namespace kadoka::world_model
