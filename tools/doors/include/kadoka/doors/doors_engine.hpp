#pragma once

#include "kadoka/doors/doors_network.hpp"
#include "kadoka/engine.hpp"
#include "kadoka/position.hpp"

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace kadoka::shogi::doors {

/*
{
  "責務": { "DoorsMode": "Doors の着手方式を表す" },
  "値": {
    "DirectPolicy": "方策 logit の最大の合法手を、探索なしで指す（Position -> Giant NN -> Policy -> Move）",
    "FixedBudgetSearch": "方策の高い順に最大 node_budget 手を 1 手先読みし、子局面の価値で選ぶ"
  }
}
*/
enum class DoorsMode : std::uint8_t {
    DirectPolicy,
    FixedBudgetSearch,
};

/*
{
  "責務": { "DoorsConfig": "Doors 個体の方式・網の形状・重みの出どころ・予算を保持する" },
  "フィールド": {
    "preset_name": "個体の識別子（pure_end_to_end_policy_value_v1 など）",
    "mode": "着手方式",
    "hidden_sizes": "隠れ層の幅の列。重みファイルを使うときは、ファイルの形状が優先される",
    "seed": "重みを seed で初期化するときの乱数の種",
    "node_budget": "FixedBudgetSearch の既定の予算（子局面の評価数）。limits.node_limit があればそちらを使う（#320 本文に具体値が無いため暫定）",
    "weights_path": "重みファイルのパス。空なら seed で初期化する",
    "score_scale_cp": "価値 [-1,1] を cp へ写す倍率"
  },
  "補足": ["学習の結果は重みファイルへ人が書き出して差し替える。この型は自動で重みを変えない"]
}
*/
struct DoorsConfig {
    std::string preset_name{};
    DoorsMode mode{DoorsMode::DirectPolicy};
    std::vector<std::size_t> hidden_sizes{32};
    std::uint64_t seed{1};
    std::uint64_t node_budget{32};
    std::string weights_path{};
    std::int32_t score_scale_cp{1000};
};

/*
{
  "責務": { "make_preset_config": "公式の名前付き preset の設定を返す" },
  "処理": [
    "pure_end_to_end_policy_value_v1 は DirectPolicy、隠れ層 32、seed 1",
    "pure_giant_neural_evaluator_v1 は FixedBudgetSearch、隠れ層 32、予算 32（#320 の本文に具体値が無いため暫定）",
    "それ以外の名前は未知として拒否する"
  ],
  "引数": { "preset": "preset 名" },
  "戻り値": { "config": "preset の設定" },
  "エラー": { "std::invalid_argument": "未知の preset 名" }
}
*/
[[nodiscard]] DoorsConfig make_preset_config(std::string_view preset);

/*
{
  "責務": { "build_network": "設定から網を作る。重みファイルがあればそれを読み、無ければ seed で初期化する" },
  "処理": [
    "weights_path が空なら DoorsNetwork::seeded(hidden_sizes, seed) を使う",
    "空でなければ DoorsNetwork::load(weights_path) を使う"
  ],
  "引数": { "config": "Doors の設定" },
  "戻り値": { "network": "作った網" },
  "エラー": { "std::invalid_argument": "hidden_sizes が不正", "std::runtime_error": "重みファイルが読めない・形状が違う" }
}
*/
[[nodiscard]] DoorsNetwork build_network(const DoorsConfig& config);

/*
{
  "責務": { "DoorsEngine": "低水準の入力から Policy / Value 網を引き、直接方策または固定予算の 1 手先読みで手を選ぶ名前付き Engine" },
  "処理": [
    "合法手は Core の列挙だけを使い、独自の合法手生成をしない",
    "方策 logit は合法手だけに使い、softmax の事前確率で候補の順を決める",
    "DirectPolicy は順の先頭（最大の事前確率）を指す",
    "FixedBudgetSearch は順に予算の数だけ子局面を評価し、子局面の価値（手番側から見た負）が最大の手を選ぶ"
  ],
  "フィールド": { "config_": "Doors の設定", "network_": "Policy / Value 網" },
  "補足": [
    "履歴による千日手は判定しない（Engine の既定の search を使う。後続の実装で扱う。#320）",
    "終局の子局面は Core の終端判定だけで価値を決める"
  ]
}
*/
class DoorsEngine final : public Engine {
  public:
    /*
    {
      "責務": { "DoorsEngine": "設定を受けて網を作り、Engine を用意する" },
      "引数": { "config": "Doors の設定" },
      "副作用": { "network_": "設定に従って作られる" },
      "エラー": { "std::invalid_argument": "node_budget が 0、または隠れ層の指定が不正" }
    }
    */
    explicit DoorsEngine(DoorsConfig config);

    /*
    {
      "責務": { "name": "個体の識別子（preset 名）を返す" },
      "戻り値": { "name": "preset 名" }
    }
    */
    [[nodiscard]] std::string name() const override;

    /*
    {
      "責務": { "search": "局面から 1 手を選ぶ。方式は設定に従う" },
      "処理": [
        "合法手が無ければ、指さずに終える（info に no_legal_moves）",
        "網の順伝播で方策と価値を求め、合法手の事前確率を作る",
        "DirectPolicy は先頭の手を返す",
        "FixedBudgetSearch は予算（limits.node_limit、無ければ node_budget）と時間上限の内で子局面を評価する"
      ],
      "引数": {
        "position": "探索対象の局面",
        "limits": "node_limit は評価数の上限、time_limit は時間上限（最低 1 手は評価する）。depth_limit は使わない"
      },
      "戻り値": { "result": "選んだ手、スコア（cp）、評価数、深さ（DirectPolicy は 0、探索は 1）、info" },
      "副作用": { "なし": "局面と網の状態は変更しない" },
      "エラー": { "std::invalid_argument": "node_limit が 0" }
    }
    */
    [[nodiscard]] SearchResult search(const Position& position, const SearchLimits& limits) override;

    /*
    {
      "責務": { "config": "設定を読み取り専用で返す（報告と試験に使う）" },
      "戻り値": { "config": "Doors の設定" }
    }
    */
    [[nodiscard]] const DoorsConfig& config() const noexcept;

    /*
    {
      "責務": { "network": "網を読み取り専用で返す（計測に使う）" },
      "戻り値": { "network": "Policy / Value 網" }
    }
    */
    [[nodiscard]] const DoorsNetwork& network() const noexcept;

  private:
    DoorsConfig config_;
    DoorsNetwork network_;
};

} // namespace kadoka::shogi::doors
