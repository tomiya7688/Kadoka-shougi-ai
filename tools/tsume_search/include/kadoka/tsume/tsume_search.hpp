#pragma once

// 詰み証明探索（王手限定の AND/OR 探索）の純粋な参照実装を提供する。
// 証明数探索（PNS）と df-pn を同じ木の上で動かし、詰み証明・不詰証明・予算切れ（unknown）を区別する。
// 依存: 標準ライブラリのみ（Core の合法手には依存しない。合法手と王手の判定は Graph の辺として呼び出し側が与える）

#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <string>
#include <vector>

namespace kadoka::tsume {

/* 既定の「辺なし」の値。ProofNode の根の edge に使う。 */
inline constexpr std::size_t kNoEdge = std::numeric_limits<std::size_t>::max();

/*
{
  "責務": { "Side": "節点の手番を表す。攻め側は王手をかける側（OR 節点）、受け側は全合法応手を調べる側（AND 節点）" },
  "値": { "kAttacker": "攻め側の手番", "kDefender": "受け側の手番" }
}
*/
enum class Side : std::uint8_t {
    kAttacker,
    kDefender,
};

/*
{
  "責務": { "Edge": "節点から出る1手の辺。合法手と王手の判定は呼び出し側が与える" },
  "フィールド": {
    "to": "着手後の節点の添字",
    "legal": "合法手なら true。違法手（false）は探索で無視する",
    "check": "王手なら true。攻め側は王手の辺だけを候補にする（王手限定）"
  }
}
*/
struct Edge {
    std::size_t to{0};
    bool legal{true};
    bool check{false};
};

/*
{
  "責務": { "Cut": "節点を規則や履歴の理由で打ち切る種別。打ち切った節点は詰みの証明に使わない" },
  "値": {
    "kNone": "打ち切らない",
    "kRepetition": "経路または対局履歴の局面へ戻った。結果は limit_free を false にする（無制限の不詰とは言わない）",
    "kRuleEnd": "千日手などの裁定で対局が終わる。規則による不成立なので limit_free は変えない"
  }
}
*/
enum class Cut : std::uint8_t {
    kNone,
    kRepetition,
    kRuleEnd,
};

/*
{
  "責務": { "Node": "1局面の手番と、そこから出る辺の列を表す" },
  "フィールド": {
    "side": "この局面の手番",
    "edges": "この局面から出る辺の列（同じ並びが証明木の子の並びになる）",
    "cut": "規則や履歴で打ち切る場合の種別（kNone 以外は辺を使わない）"
  }
}
*/
struct Node {
    Side side{Side::kAttacker};
    std::vector<Edge> edges;
    Cut cut{Cut::kNone};
};

/*
{
  "責務": { "Graph": "探索対象の局面グラフを表す。nodes[0] が根（攻め側の手番）" },
  "補足": {
    "循環": "辺の先が根から現在の節点までの経路上にある場合は循環とみなし、その辺を証明に使わない（結果は limit_free を false にする）"
  }
}
*/
struct Graph {
    std::vector<Node> nodes;
};

/*
{
  "責務": { "Verdict": "探索の判定。詰み証明、不詰、予算切れによる判定不能を区別する" },
  "値": {
    "kProven": "根から攻め側の詰み証明が得られた",
    "kDisproven": "証明が得られないと判定した。limit_free が true のときだけ無制限の不詰",
    "kUnknownBudget": "節点数の予算を使い切り、判定できなかった"
  }
}
*/
enum class Verdict : std::uint8_t {
    kProven,
    kDisproven,
    kUnknownBudget,
};

/*
{
  "責務": { "SearchOptions": "探索の上限を表す。既定値は持たず、呼び出し側が必ず与える" },
  "フィールド": {
    "max_plies": "探索する深さの上限（半手単位。この深さの節点は展開せず、証明不能の葉として扱う）",
    "node_budget": "展開する節点数の上限（超えたら kUnknownBudget を返す）"
  }
}
*/
struct SearchOptions {
    std::size_t max_plies{0};
    std::size_t node_budget{0};
};

/*
{
  "責務": { "ProofNode": "証明木の1節点を表す。攻め側の節点は採用した1手だけを子に持ち、受け側の節点は全合法応手を子に持つ" },
  "フィールド": {
    "node": "グラフ上の節点の添字",
    "edge": "親の節点から入る辺の添字。根は kNoEdge",
    "children": "子の証明節点の列（攻め側は1要素、受け側は合法応手の数だけ）"
  }
}
*/
struct ProofNode {
    std::size_t node{0};
    std::size_t edge{kNoEdge};
    std::vector<ProofNode> children;
};

/*
{
  "責務": { "SearchResult": "1回の探索の結果を表す" },
  "フィールド": {
    "verdict": "判定",
    "limit_free": "深さ制限と循環の葉に触れなかった時 true。false の不詰は無制限の不詰とは言えない",
    "expansions": "展開した節点数（比較用）",
    "proof": "kProven のときだけ値を持つ証明木"
  }
}
*/
struct SearchResult {
    Verdict verdict{Verdict::kUnknownBudget};
    bool limit_free{true};
    std::size_t expansions{0};
    std::optional<ProofNode> proof;
};

/*
{
  "責務": { "GraphSource": "節点を必要になった時に作るグラフの供給元。添字 0 が根（攻め側の手番）" },
  "補足": {
    "参照の寿命": "node が返した参照は、後で node を呼んでも供給元が生きる間は有効でなければならない",
    "添字": "辺の to は node に渡せる添字であること"
  }
}
*/
class GraphSource {
  public:
    virtual ~GraphSource() = default;

    /*
    {
      "責務": { "node": "添字の節点を返す（必要ならこの時に作る）" },
      "引数": { "index": "根（0）または返した辺の to の添字" },
      "戻り値": { "node": "節点への参照" },
      "副作用": { "供給元": "節点を追加で作ることがある" }
    }
    */
    [[nodiscard]] virtual const Node& node(std::size_t index) = 0;
};

/*
{
  "責務": { "validate_graph": "グラフの構造が探索できる形かを検査する" },
  "処理": [
    "節点が空なら拒否する",
    "辺の先の添字が節点の範囲外なら拒否する"
  ],
  "引数": { "graph": "検査するグラフ" },
  "戻り値": {},
  "副作用": {},
  "エラー": { "std::invalid_argument": "節点が空、または辺の先が範囲外" }
}
*/
void validate_graph(const Graph& graph);

/*
{
  "責務": { "proof_number_search": "証明数探索（PNS）で根の詰み証明・不詰を探す" },
  "処理": [
    "グラフとオプションを検査する",
    "根から展開する葉を、証明数（OR は最小 pn、AND は最小 dn）で選ぶ",
    "葉を展開し、祖先の pn と dn を更新する",
    "根が決まるか、予算を使い切るまで繰り返す",
    "根が詰みなら証明木を取り出す"
  ],
  "引数": {
    "graph": "探索するグラフ",
    "options": "深さ上限と節点数の予算"
  },
  "戻り値": { "result": "判定・深さ制限の有無・展開数・証明木" },
  "副作用": {},
  "エラー": { "std::invalid_argument": "グラフが不正、max_plies または node_budget が 0" }
}
*/
[[nodiscard]] SearchResult proof_number_search(const Graph& graph, const SearchOptions& options);

/*
{
  "責務": { "df_pn_search": "df-pn（閾値付きの深さ優先の証明数探索）で根の詰み証明・不詰を探す。置換表は使わない" },
  "処理": [
    "グラフとオプションを検査する",
    "根の閾値を無限大にして、閾値付きの再帰探索を開始する",
    "各節点で最良の子と次善の証明数から子の閾値を決めて再帰する",
    "根が決まるか、予算を使い切るまで行う",
    "根が詰みなら証明木を取り出す"
  ],
  "引数": {
    "graph": "探索するグラフ",
    "options": "深さ上限と節点数の予算"
  },
  "戻り値": { "result": "判定・深さ制限の有無・展開数・証明木" },
  "副作用": {},
  "エラー": { "std::invalid_argument": "グラフが不正、max_plies または node_budget が 0" }
}
*/
[[nodiscard]] SearchResult df_pn_search(const Graph& graph, const SearchOptions& options);

/*
{
  "責務": { "proof_number_search（供給元版）": "節点を必要な時に作る供給元を、証明数探索で調べる" },
  "引数": { "source": "節点の供給元", "options": "深さ上限と節点数の予算" },
  "戻り値": { "result": "判定・深さ制限の有無・展開数・証明木" },
  "副作用": { "source": "節点が作られる" },
  "エラー": { "std::invalid_argument": "max_plies または node_budget が 0" }
}
*/
[[nodiscard]] SearchResult proof_number_search(GraphSource& source, const SearchOptions& options);

/*
{
  "責務": { "df_pn_search（供給元版）": "節点を必要な時に作る供給元を、df-pn で調べる" },
  "引数": { "source": "節点の供給元", "options": "深さ上限と節点数の予算" },
  "戻り値": { "result": "判定・深さ制限の有無・展開数・証明木" },
  "副作用": { "source": "節点が作られる" },
  "エラー": { "std::invalid_argument": "max_plies または node_budget が 0" }
}
*/
[[nodiscard]] SearchResult df_pn_search(GraphSource& source, const SearchOptions& options);

/*
{
  "責務": { "verify_proof": "証明木を元のグラフに照らして再検証する（全応手の再検証を含む）" },
  "処理": [
    "攻め側の節点は子が1つだけで、その辺が王手かつ合法であり、子の節点が辺の先と一致することを確かめる",
    "受け側の節点は合法な辺がすべて1回ずつ子に現れ、重複や抜けがないことを確かめる",
    "経路上に同じ節点が現れないことを確かめる（循環の拒否）",
    "攻め側の手数が最大となる線の手数を求める"
  ],
  "引数": {
    "graph": "証明の基になったグラフ",
    "proof": "検証する証明木"
  },
  "戻り値": { "moves": "攻め側の手数の最大値（詰み手数）。証明が不正なら nullopt" },
  "副作用": {},
  "エラー": {
    "std::invalid_argument": "グラフが不正（validate_graph と同じ条件）"
  },
  "補足": {
    "error_text": "不正の理由は error_text に入れる（検証の失敗は例外にしない）"
  }
}
*/
[[nodiscard]] std::optional<std::size_t> verify_proof(const Graph& graph, const ProofNode& proof,
                                                      std::string* error_text);

} // namespace kadoka::tsume
