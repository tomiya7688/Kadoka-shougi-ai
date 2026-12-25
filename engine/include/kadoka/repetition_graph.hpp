#pragma once

#include "kadoka/types.hpp"

#include <cstddef>
#include <cstdint>
#include <span>
#include <unordered_map>
#include <vector>

namespace kadoka::shogi {

// 千日手グラフの 1 本の辺。from から to へ move の着手で進む。
/*
{
  "責務": { "GraphEdge": "千日手グラフの辺を表す" },
  "フィールド": {
    "from": "着手元の局面の鍵",
    "to": "着手先の局面の鍵",
    "move": "着手の識別子（呼び出し側が割り当てる）"
  },
  "補足": ["鍵と着手の識別子は呼び出し側が決める。このグラフは局面の中身を持たない"]
}
*/
struct GraphEdge {
    std::uint64_t from{0};
    std::uint64_t to{0};
    std::uint32_t move{0};
};

// 局面を節点、着手を辺とする千日手グラフ。探索の局面の鍵から組み立て、サイクルの脱出辺を調べる。
/*
{
  "責務": { "RepetitionGraph": "局面の鍵と着手から千日手サイクルの構造（入口・脱出）を調べる" },
  "処理": [
    "節点は局面の鍵と手番を持つ。同じ鍵で手番が違う登録は拒否する",
    "辺は着手元と着手先の両方が登録済みのときだけ追加する。同じ辺の重複は拒否する",
    "サイクルは節点の並びで表し、各節点から次の節点へ辺があるときだけ閉じたサイクルとみなす"
  ],
  "補足": [
    "千日手の判定そのものは含まない（判定の正本は adjudicate_repetition）",
    "探索の局面グラフの生成は別の作業（依存: 探索）"
  ]
}
*/
class RepetitionGraph {
  public:
    // 局面の節点を登録する。同じ鍵の再登録は同じ手番なら無視する。
    /*
    {
      "責務": { "add_node": "局面の節点を登録する" },
      "引数": {
        "key": "局面の鍵",
        "side_to_move": "その局面の手番"
      },
      "エラー": { "std::invalid_argument": "同じ鍵で手番が異なるとき" }
    }
    */
    void add_node(std::uint64_t key, Color side_to_move);

    // 着手の辺を登録する。両端の節点は登録済みである必要がある。
    /*
    {
      "責務": { "add_edge": "着手の辺を登録する" },
      "引数": {
        "from": "着手元の局面の鍵",
        "to": "着手先の局面の鍵",
        "move": "着手の識別子"
      },
      "エラー": {
        "std::invalid_argument": "どちらかの節点が未登録のとき、または同じ辺が既にあるとき"
      }
    }
    */
    void add_edge(std::uint64_t from, std::uint64_t to, std::uint32_t move);

    // 鍵の節点が登録されているかを返す。
    /*
    {
      "責務": { "contains": "節点が登録されているかを調べる" },
      "引数": { "key": "局面の鍵" },
      "戻り値": { "found": "登録済みなら true" }
    }
    */
    [[nodiscard]] bool contains(std::uint64_t key) const;

    // 登録されている節点の数を返す。
    /*
    {
      "責務": { "node_count": "節点の数を返す" },
      "戻り値": { "count": "節点の数" }
    }
    */
    [[nodiscard]] std::size_t node_count() const;

    // 登録されている辺の数を返す。
    /*
    {
      "責務": { "edge_count": "辺の数を返す" },
      "戻り値": { "count": "辺の数" }
    }
    */
    [[nodiscard]] std::size_t edge_count() const;

    // 節点の並びが閉じたサイクルかを返す。
    /*
    {
      "責務": { "is_closed_cycle": "節点の並びが閉じたサイクルかを調べる" },
      "処理": [
        "節点数が 2 以上で、同じ鍵が重複しないことを確かめる",
        "すべての節点が登録済みで、cycle[i] から cycle[i+1]（最後は先頭）へ辺があることを確かめる"
      ],
      "引数": { "cycle": "サイクルを成す局面の鍵の並び" },
      "戻り値": { "closed": "閉じたサイクルなら true" }
    }
    */
    [[nodiscard]] bool is_closed_cycle(std::span<const std::uint64_t> cycle) const;

    // サイクルから相手が抜けられる辺（脱出辺）を返す。相手は keeper の反対の手番とする。
    /*
    {
      "責務": { "escape_edges": "サイクルから相手が抜ける辺を列挙する" },
      "処理": [
        "サイクルが閉じていることを確かめる",
        "手番が keeper でない節点からの辺のうち、着手先がサイクルの外にあるものを集める"
      ],
      "引数": {
        "cycle": "サイクルを成す局面の鍵の並び",
        "keeper": "サイクルを維持したい側（後手）"
      },
      "戻り値": { "edges": "脱出辺の一覧。空なら相手は抜けられない" },
      "エラー": { "std::invalid_argument": "サイクルが閉じていないとき" },
      "補足": ["CycleMetrics::opponent_can_escape の入力に使える"]
    }
    */
    [[nodiscard]] std::vector<GraphEdge> escape_edges(std::span<const std::uint64_t> cycle, Color keeper) const;

    // サイクルへ外から入る辺（入口辺）を返す。
    /*
    {
      "責務": { "entry_edges": "サイクルへ外から入る辺を列挙する" },
      "処理": [
        "サイクルが閉じていることを確かめる",
        "着手先がサイクル内にあり、着手元がサイクル外にある辺を集める"
      ],
      "引数": { "cycle": "サイクルを成す局面の鍵の並び" },
      "戻り値": { "edges": "入口辺の一覧" },
      "エラー": { "std::invalid_argument": "サイクルが閉じていないとき" }
    }
    */
    [[nodiscard]] std::vector<GraphEdge> entry_edges(std::span<const std::uint64_t> cycle) const;

  private:
    // 鍵から手番への対応。節点の登録に使う。
    std::unordered_map<std::uint64_t, Color> nodes_;
    // 着手元の鍵から出る辺の一覧。
    std::unordered_map<std::uint64_t, std::vector<GraphEdge>> out_edges_;
};

} // namespace kadoka::shogi
