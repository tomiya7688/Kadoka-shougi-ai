#pragma once

#include "kadoka/doors/doors_network.hpp"
#include "kadoka/engine.hpp"

#include <cstdint>
#include <string>

namespace kadoka::shogi::doors {

// 価値 1.0 を評価値何 cp に写すか（表示用の換算。探索の判断には使わない）
inline constexpr std::int32_t kDoorsScoreScaleCp = 1000;

// 既定の探索予算（順伝播の回数）。既存の pure 系 Search の既定 20000 と同じ桁（#320）
inline constexpr std::uint64_t kDoorsDefaultNodeLimit = 20000;

/*
{
  "責務": { "DirectPolicyEngine": "探索をせず、ネットワークの 1 回の順伝播の方策で合法手を 1 つ選ぶ Direct Policy Mode の Engine" },
  "処理": [
    "合法手を Core で列挙し、終端なら指さずに終える",
    "低水準入力を 1 回だけ順伝播し、合法手の中で方策 logit が最大の手を返す",
    "同点は合法手の列挙順で先のものを選ぶ"
  ],
  "フィールド": { "network_": "使うネットワーク（Engine が所有する）" },
  "補足": [
    "node_limit・time_limit・depth_limit は使わない。探索は 1 回の順伝播だけ",
    "合法手の判定と終局は Core を使い、NN に任せない（Issue #320 の境界）"
  ]
}
*/
class DirectPolicyEngine final : public Engine {
  public:
    /*
    {
      "責務": { "DirectPolicyEngine": "ネットワークを受け取って Engine を作る" },
      "引数": { "network": "使う未学習または学習済みのネットワーク" }
    }
    */
    explicit DirectPolicyEngine(DoorsNetwork network);

    /*
    {
      "責務": { "name": "Registry ID と同じ個体名を返す" },
      "戻り値": { "name": "doors_direct_policy" }
    }
    */
    [[nodiscard]] std::string name() const override;

    /*
    {
      "責務": { "search": "1 回の順伝播の方策で合法手を 1 つ選ぶ" },
      "処理": [
        "根が終端なら指さずに info へ理由を書く",
        "合法手が無ければ指さずに info へ理由を書く",
        "低水準入力を作り、順伝播して合法手の方策 logit の最大を選ぶ"
      ],
      "引数": {
        "position": "探索対象の局面",
        "limits": "使わない（探索は 1 回の順伝播だけ）"
      },
      "戻り値": {
        "result": "best_move は合法手。nodes は 1。score_cp は根の価値を cp へ換算した値。info は停止理由"
      },
      "副作用": { "状態": "なし" }
    }
    */
    [[nodiscard]] SearchResult search(const Position& position, const SearchLimits& limits) override;

    using Engine::search;

  private:
    DoorsNetwork network_;
};

/*
{
  "責務": { "PolicyValueSearchEngine": "固定予算のもとで、方策で候補を絞り、子局面の価値を 1 手先まで比べる Search Mode の Engine" },
  "処理": [
    "合法手を Core で列挙し、終端なら指さずに終える",
    "根を 1 回順伝播し、方策 logit の高い順に候補を並べる",
    "予算の残り（node_limit − 1）の数だけ候補を子局面へ進め、子の価値を順伝播で求める（子が終端なら Core の判定を使う）",
    "子の手番から見た価値を反転した値が最大の候補を返す。同点は方策の順で先のもの"
  ],
  "フィールド": {
    "network_": "使うネットワーク（Engine が所有する）",
    "default_node_limit_": "node_limit が無いときの予算（順伝播の回数の上限）"
  },
  "補足": [
    "予算 1 の場合は子を評価せず、方策の最大を返す",
    "千日手の判定は履歴を持たない search では行わない（履歴つき search は後続の段階で扱う）",
    "time_limit と depth_limit は使わない（#320）"
  ]
}
*/
class PolicyValueSearchEngine final : public Engine {
  public:
    /*
    {
      "責務": { "PolicyValueSearchEngine": "ネットワークと既定の予算を受け取って Engine を作る" },
      "引数": {
        "network": "使うネットワーク",
        "default_node_limit": "node_limit が無いときの予算。1 以上（初期値、#320）"
      },
      "エラー": { "std::invalid_argument": "default_node_limit が 0" }
    }
    */
    explicit PolicyValueSearchEngine(DoorsNetwork network, std::uint64_t default_node_limit = kDoorsDefaultNodeLimit);

    /*
    {
      "責務": { "name": "Registry ID と同じ個体名を返す" },
      "戻り値": { "name": "doors_policy_value_search" }
    }
    */
    [[nodiscard]] std::string name() const override;

    /*
    {
      "責務": { "search": "固定予算の方策と価値の探索で合法手を 1 つ選ぶ" },
      "処理": [
        "根が終端、または合法手が無ければ指さずに理由を info へ書く",
        "予算 = limits.node_limit、無ければ既定の予算。順伝播の回数の上限",
        "根の順伝播で方策を得て、候補を方策の順に並べる",
        "候補の子局面を予算の残りの数だけ評価し、子の価値を反転した値を候補の点とする",
        "点が最大の候補を返す"
      ],
      "引数": {
        "position": "探索対象の局面",
        "limits": "node_limit は順伝播の回数の上限。time_limit と depth_limit は使わない"
      },
      "戻り値": {
        "result": "best_move は合法手。nodes は使った順伝播の回数（予算以下）。score_cp は根の価値の換算。info は停止理由と予算"
      },
      "副作用": { "状態": "なし" }
    }
    */
    [[nodiscard]] SearchResult search(const Position& position, const SearchLimits& limits) override;

    using Engine::search;

  private:
    DoorsNetwork network_;
    std::uint64_t default_node_limit_{kDoorsDefaultNodeLimit};
};

} // namespace kadoka::shogi::doors
