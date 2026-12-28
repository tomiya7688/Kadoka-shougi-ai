#pragma once

#include "kadoka/successor/sf_gpi_engine.hpp"

#include <cstdint>
#include <string>
#include <string_view>

namespace kadoka::shogi::successor {

/*
{
  "責務": { "LearningRecipe": "自己対局による M_i と w の学習条件を固定する" },
  "フィールド": {
    "seed": "探索的な手を選ぶ乱数の seed",
    "games": "自己対局の局数。局番号で学習する policy を順に切り替える",
    "max_plies": "1 局の手数上限。超えた局は勝敗なしとして w の学習に使わない",
    "epsilon_per_mille": "合法手から一様に選ぶ確率（千分率）",
    "gamma": "成功特徴量の割引率。0 以上 1 未満",
    "matrix_rate": "M_i の正規化 LMS の学習率",
    "weight_rate": "w の正規化 LMS の学習率"
  },
  "補足": ["既定値はすべて暫定値（#552）"]
}
*/
struct LearningRecipe {
    std::uint64_t seed{552};
    std::uint32_t games{100};
    std::uint32_t max_plies{200};
    std::uint32_t epsilon_per_mille{100};
    double gamma{0.9};
    double matrix_rate{0.1};
    double weight_rate{0.05};
};

/*
{
  "責務": { "LearningResult": "学習後の設定と、学習に使ったデータ量を保持する" },
  "フィールド": {
    "config": "学習後の policy と重み",
    "transitions": "M_i の更新に使った遷移数",
    "decided_games": "勝敗が付き w の学習に使った局数"
  }
}
*/
struct LearningResult {
    SuccessorFeatureGpiConfig config;
    std::uint64_t transitions{0};
    std::uint32_t decided_games{0};
};

/*
{
  "責務": { "train_successor_features": "自己対局から M_i を TD 学習し、w を勝敗で学習する" },
  "処理": [
    "局ごとに policy i を選び、両者が M_i だけの貪欲方策（探索率つき）で指す",
    "手番側ごとの φ の列で ψ_i(φ_t) を φ_t + γ ψ_i(φ_{t+1}) に近づける",
    "勝敗が付いた局だけ、tanh(w·φ) を勝ち 1・負け -1 に近づけて w を更新する"
  ],
  "引数": { "initial": "学習前の設定", "recipe": "学習条件" },
  "戻り値": { "result": "学習後の設定とデータ量。同じ引数なら同じ結果" },
  "エラー": { "std::invalid_argument": "policy が空、または recipe の範囲外" }
}
*/
[[nodiscard]] LearningResult train_successor_features(const SuccessorFeatureGpiConfig& initial,
                                                      const LearningRecipe& recipe);

/*
{
  "責務": { "serialize_config": "設定を版つきのテキストにする" },
  "引数": { "config": "保存する設定" },
  "戻り値": { "text": "往復しても値が変わらないテキスト" }
}
*/
[[nodiscard]] std::string serialize_config(const SuccessorFeatureGpiConfig& config);

/*
{
  "責務": { "parse_config": "serialize_config の形式を読む。# で始まる行は来歴の注記として読み飛ばす" },
  "引数": { "text": "保存テキスト" },
  "戻り値": { "config": "読み込んだ設定" },
  "エラー": { "std::invalid_argument": "版の不一致・値の欠落や余り・非有限値・policy なし" }
}
*/
[[nodiscard]] SuccessorFeatureGpiConfig parse_config(std::string_view text);

/*
{
  "責務": { "serialize_provenance": "学習条件・初期設定・データ量を注記行にする" },
  "引数": { "initial": "学習前の設定", "recipe": "学習条件", "result": "学習結果" },
  "戻り値": { "text": "# で始まる行だけのテキスト。設定テキストの前に付けて保存できる" }
}
*/
[[nodiscard]] std::string serialize_provenance(const SuccessorFeatureGpiConfig& initial, const LearningRecipe& recipe,
                                               const LearningResult& result);

} // namespace kadoka::shogi::successor
