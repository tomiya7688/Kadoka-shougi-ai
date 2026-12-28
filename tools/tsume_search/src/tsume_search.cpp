#include "kadoka/tsume/tsume_search.hpp"

#include <algorithm>
#include <stdexcept>
#include <utility>

namespace kadoka::tsume {
namespace {

using Index = std::size_t;

/* 探索木で「無限大」を表す値。和を取る時はこの値で頭打ちにする。 */
constexpr std::int64_t kInf = std::int64_t{1} << 40;

/*
{
  "責務": { "TreeNode": "探索木の1節点。グラフの節点を経路ごとに展開した先の状態を持つ" },
  "フィールド": {
    "graph_node": "グラフ上の節点の添字",
    "parent": "親の探索木の添字（根は kNone）",
    "edge": "親から入るグラフの辺の添字（根は kNoEdge）",
    "depth": "根からの深さ（半手単位）",
    "expanded": "子を作り終えたら true。深さ上限・循環の葉も true（展開されないことを表す）",
    "flagged": "深さ上限または循環による葉なら true。limit_free を false にする",
    "is_or": "攻め側の手番（OR 節点）なら true",
    "children": "子の探索木の添字の列",
    "pn": "証明数（0 は詰み、kInf は証明できない）",
    "dn": "反証数（0 は証明できない、kInf は詰み）"
  }
}
*/
struct TreeNode {
    Index graph_node{0};
    Index parent{std::numeric_limits<Index>::max()};
    Index edge{kNoEdge};
    std::size_t depth{0};
    bool expanded{false};
    bool flagged{false};
    bool is_or{false};
    std::vector<Index> children;
    std::int64_t pn{1};
    std::int64_t dn{1};
};

/*
{
  "責務": { "SearchState": "1回の探索の作業領域（探索木・展開数・予算の状態）を保持する" },
  "フィールド": {
    "graph": "節点の供給元（必要な時に節点を作る）",
    "options": "深さ上限と予算",
    "nodes": "探索木の節点の列（根は添字 0）",
    "expansions": "展開した節点数",
    "limited": "深さ上限または循環の葉を作った時 true",
    "aborted": "予算切れで探索を打ち切った時 true"
  }
}
*/
struct SearchState {
    GraphSource& graph;
    SearchOptions options;
    std::vector<TreeNode> nodes;
    std::size_t expansions{0};
    bool limited{false};
    bool aborted{false};
};

/*
{
  "責務": { "StaticGraphSource": "作り終えた Graph を供給元として扱う" },
  "フィールド": { "graph_": "元のグラフ（参照のみ）" }
}
*/
class StaticGraphSource final : public GraphSource {
  public:
    /*
    {
      "責務": { "StaticGraphSource": "元のグラフを受け取る" },
      "引数": { "graph": "検査済みのグラフ" }
    }
    */
    explicit StaticGraphSource(const Graph& graph) : graph_(graph) {}

    /*
    {
      "責務": { "node": "グラフの節点を返す" },
      "引数": { "index": "節点の添字" },
      "戻り値": { "node": "節点への参照" }
    }
    */
    const Node& node(std::size_t index) override {
        return graph_.nodes[index];
    }

  private:
    const Graph& graph_;
};

/*
{
  "責務": { "is_candidate": "辺が探索の候補になるかを判定する（攻め側は合法な王手、受け側は合法な手）" },
  "引数": {
    "side": "辺の元の節点の手番",
    "edge": "判定する辺"
  },
  "戻り値": { "candidate": "候補なら true" },
  "副作用": {},
  "エラー": {}
}
*/
bool is_candidate(Side side, const Edge& edge) {
    if (!edge.legal) {
        return false;
    }
    return side == Side::kDefender || edge.check;
}

/*
{
  "責務": { "is_decided": "節点の値が確定しているか（詰み、または証明できないことが決まっているか）を判定する" },
  "引数": { "node": "判定する探索木の節点" },
  "戻り値": { "decided": "pn または dn が 0 か無限大なら true" },
  "副作用": {},
  "エラー": {}
}
*/
bool is_decided(const TreeNode& node) {
    return node.pn == 0 || node.dn == 0 || node.pn >= kInf || node.dn >= kInf;
}

/*
{
  "責務": { "create_node": "グラフの節点から探索木の節点を作り、その初期値（終端・循環・深さ上限・未展開）を決める" },
  "処理": [
    "経路上に同じグラフ節点があるか、打ち切りが履歴の反復なら循環の葉（pn は kInf、dn は 0）にする",
    "打ち切りが裁定による終局なら、limit_free を変えずに不成立の葉（pn は kInf、dn は 0）にする",
    "候補の辺がなければ終端として親の集計で値を決める",
    "深さ上限に達していれば深さ上限の葉（pn は kInf、dn は 0）にする",
    "それ以外は未展開（pn と dn は 1）にする"
  ],
  "引数": {
    "state": "探索の作業領域",
    "graph_node": "作る節点のグラフ上の添字",
    "parent": "親の探索木の添字（根は kNone）",
    "edge": "親から入る辺の添字（根は kNoEdge）",
    "depth": "この節点の深さ"
  },
  "戻り値": { "index": "作った探索木の添字" },
  "副作用": { "state.nodes": "節点を1つ追加する", "state.limited": "葉を作った時に true にする" },
  "エラー": {}
}
*/
Index create_node(SearchState& state, Index graph_node, Index parent, Index edge, std::size_t depth) {
    const Node& source = state.graph.node(graph_node);
    TreeNode node;
    node.graph_node = graph_node;
    node.parent = parent;
    node.edge = edge;
    node.depth = depth;
    node.is_or = source.side == Side::kAttacker;

    /* 経路上（親から根まで）に同じグラフ節点があれば循環とみなす。 */
    for (Index p = parent; p != std::numeric_limits<Index>::max(); p = state.nodes[p].parent) {
        if (state.nodes[p].graph_node == graph_node) {
            node.expanded = true;
            node.flagged = true;
            node.pn = kInf;
            node.dn = 0;
            state.limited = true;
            state.nodes.push_back(std::move(node));
            return state.nodes.size() - 1;
        }
    }

    if (source.cut != Cut::kNone) {
        node.expanded = true;
        node.flagged = true;
        node.pn = kInf;
        node.dn = 0;
        state.limited = state.limited || source.cut == Cut::kRepetition;
        state.nodes.push_back(std::move(node));
        return state.nodes.size() - 1;
    }

    bool has_candidate = false;
    for (const Edge& e : source.edges) {
        if (is_candidate(source.side, e)) {
            has_candidate = true;
            break;
        }
    }

    const Index index = state.nodes.size();
    if (!has_candidate) {
        /* 終端: 受け側に合法手がなければ詰み、攻め側に王手がなければ無制限の不詰。 */
        node.expanded = true;
        node.pn = node.is_or ? kInf : 0;
        node.dn = node.is_or ? 0 : kInf;
        state.nodes.push_back(std::move(node));
        return index;
    }
    if (depth >= state.options.max_plies) {
        node.expanded = true;
        node.flagged = true;
        node.pn = kInf;
        node.dn = 0;
        state.limited = true;
        state.nodes.push_back(std::move(node));
        return index;
    }
    state.nodes.push_back(std::move(node));
    return index;
}

/*
{
  "責務": { "update_node": "展開済みの節点の pn と dn を、子の値から集計し直す" },
  "処理": [
    "葉（循環・深さ上限）と未展開の節点は何もしない",
    "攻め側（OR）は pn を子の最小、dn を子の和（頭打ち）とする",
    "受け側（AND）は pn を子の和（頭打ち）、dn を子の最小とする",
    "子がない時は OR が (kInf, 0)、AND が (0, kInf) となり、終端の値と一致する"
  ],
  "引数": {
    "state": "探索の作業領域",
    "index": "集計する探索木の添字"
  },
  "戻り値": {},
  "副作用": { "state.nodes[index]": "pn と dn を書き換える" },
  "エラー": {}
}
*/
void update_node(SearchState& state, Index index) {
    TreeNode& node = state.nodes[index];
    if (node.flagged || !node.expanded) {
        return;
    }
    if (node.is_or) {
        std::int64_t pn = kInf;
        std::int64_t dn = 0;
        for (Index c : node.children) {
            pn = std::min(pn, state.nodes[c].pn);
            dn = std::min(kInf, dn + state.nodes[c].dn);
        }
        node.pn = pn;
        node.dn = dn;
    } else {
        std::int64_t pn = 0;
        std::int64_t dn = kInf;
        for (Index c : node.children) {
            pn = std::min(kInf, pn + state.nodes[c].pn);
            dn = std::min(dn, state.nodes[c].dn);
        }
        node.pn = pn;
        node.dn = dn;
    }
}

/*
{
  "責務": { "expand_node": "未展開の節点の候補の辺から子を作り、節点を展開済みにする" },
  "処理": [
    "予算を使い切っていれば展開せず aborted を true にして false を返す",
    "候補の辺ごとに子を作る（辺の並びどおり）",
    "子を登録し、節点の値を集計し直す"
  ],
  "引数": {
    "state": "探索の作業領域",
    "index": "展開する探索木の添字（未展開であること）"
  },
  "戻り値": { "expanded": "展開したら true。予算切れなら false" },
  "副作用": { "state.expansions": "1 増やす", "state.nodes": "子の節点を追加する" },
  "エラー": {}
}
*/
bool expand_node(SearchState& state, Index index) {
    if (state.expansions >= state.options.node_budget) {
        state.aborted = true;
        return false;
    }
    ++state.expansions;
    const Node& source = state.graph.node(state.nodes[index].graph_node);
    const std::size_t depth = state.nodes[index].depth;
    std::vector<Index> children;
    for (Index e = 0; e < source.edges.size(); ++e) {
        if (!is_candidate(source.side, source.edges[e])) {
            continue;
        }
        children.push_back(create_node(state, source.edges[e].to, index, e, depth + 1));
    }
    state.nodes[index].children = std::move(children);
    state.nodes[index].expanded = true;
    update_node(state, index);
    return true;
}

/*
{
  "責務": { "update_ancestors": "節点の祖先を根まで順に集計し直す" },
  "引数": {
    "state": "探索の作業領域",
    "index": "変化した節点の探索木の添字"
  },
  "戻り値": {},
  "副作用": { "state.nodes": "祖先の pn と dn を書き換える" },
  "エラー": {}
}
*/
void update_ancestors(SearchState& state, Index index) {
    for (Index p = state.nodes[index].parent; p != std::numeric_limits<Index>::max(); p = state.nodes[p].parent) {
        update_node(state, p);
    }
}

/*
{
  "責務": { "select_leaf": "証明数探索で次に展開する未展開の葉を、根から証明数に従って選ぶ" },
  "処理": [
    "展開済みの節点では、未確定の子のうち攻め側は pn の最小、受け側は dn の最小を選ぶ",
    "未確定の子がない時は不変条件の破れとして例外にする"
  ],
  "引数": { "state": "探索の作業領域" },
  "戻り値": { "index": "選んだ未展開の葉の探索木の添字" },
  "副作用": {},
  "エラー": { "std::logic_error": "未確定の子が存在しない（不変条件の破れ）" }
}
*/
Index select_leaf(const SearchState& state) {
    Index index = 0;
    while (state.nodes[index].expanded) {
        const TreeNode& node = state.nodes[index];
        Index best = std::numeric_limits<Index>::max();
        for (Index c : node.children) {
            if (is_decided(state.nodes[c])) {
                continue;
            }
            const std::int64_t value = node.is_or ? state.nodes[c].pn : state.nodes[c].dn;
            if (best == std::numeric_limits<Index>::max() ||
                value < (node.is_or ? state.nodes[best].pn : state.nodes[best].dn)) {
                best = c;
            }
        }
        if (best == std::numeric_limits<Index>::max()) {
            throw std::logic_error("未確定の子がない未確定の節点があります");
        }
        index = best;
    }
    return index;
}

/*
{
  "責務": { "extract_proof": "決まった探索木から証明木を取り出す" },
  "処理": [
    "攻め側の節点は pn が 0 の子を1つ選ぶ",
    "受け側の節点は全ての子をそのまま使う（すべて pn が 0）"
  ],
  "引数": {
    "state": "探索の作業領域",
    "index": "取り出す節点の探索木の添字（pn が 0）"
  },
  "戻り値": { "proof": "証明木の節点" },
  "副作用": {},
  "エラー": { "std::logic_error": "攻め側に証明済みの子がない（不変条件の破れ）" }
}
*/
ProofNode extract_proof(const SearchState& state, Index index) {
    const TreeNode& node = state.nodes[index];
    ProofNode proof;
    proof.node = node.graph_node;
    proof.edge = node.edge;
    if (node.is_or) {
        for (Index c : node.children) {
            if (state.nodes[c].pn == 0) {
                proof.children.push_back(extract_proof(state, c));
                return proof;
            }
        }
        throw std::logic_error("攻め側の証明済みの子がありません");
    }
    for (Index c : node.children) {
        proof.children.push_back(extract_proof(state, c));
    }
    return proof;
}

/*
{
  "責務": { "finish_result": "探索の作業領域から最終結果を作る" },
  "処理": [
    "根が決まっていなければ kUnknownBudget",
    "根の pn が 0 なら kProven と証明木",
    "それ以外は kDisproven"
  ],
  "引数": { "state": "探索の作業領域" },
  "戻り値": { "result": "最終結果" },
  "副作用": {},
  "エラー": { "std::logic_error": "証明木の取り出しで不変条件が破れた" }
}
*/
SearchResult finish_result(const SearchState& state) {
    SearchResult result;
    result.expansions = state.expansions;
    result.limit_free = !state.limited;
    const TreeNode& root = state.nodes[0];
    if (!is_decided(root)) {
        result.verdict = Verdict::kUnknownBudget;
        return result;
    }
    if (root.pn == 0) {
        result.verdict = Verdict::kProven;
        result.proof = extract_proof(state, 0);
        return result;
    }
    result.verdict = Verdict::kDisproven;
    return result;
}

/*
{
  "責務": { "prepare_state": "グラフとオプションを検査し、根を作った探索の作業領域を用意する" },
  "処理": [
    "max_plies と node_budget が 0 なら拒否する",
    "根を深さ 0 で作る"
  ],
  "引数": {
    "source": "節点の供給元",
    "options": "深さ上限と予算"
  },
  "戻り値": { "state": "根だけを持つ作業領域" },
  "副作用": {},
  "エラー": { "std::invalid_argument": "上限が 0" }
}
*/
SearchState prepare_state(GraphSource& source, const SearchOptions& options) {
    if (options.max_plies == 0 || options.node_budget == 0) {
        throw std::invalid_argument("max_plies と node_budget は 1 以上が必要です");
    }
    SearchState state{source, options, {}, 0, false, false};
    create_node(state, 0, std::numeric_limits<Index>::max(), kNoEdge, 0);
    return state;
}

/*
{
  "責務": { "df_pn_mid": "閾値付きの再帰で、節点の証明数と反証数を閾値を超えるまで更新する" },
  "処理": [
    "値が確定、または閾値を超えていれば戻る",
    "未展開なら展開して繰り返す",
    "攻め側は最小 pn の子に、次善の pn から求めた閾値を渡して再帰する",
    "受け側は最小 dn の子に、次善の dn から求めた閾値を渡して再帰する",
    "子の再帰の後に自分の値を集計し直す"
  ],
  "引数": {
    "state": "探索の作業領域",
    "index": "探索木の添字",
    "thpn": "証明数の閾値",
    "thdn": "反証数の閾値"
  },
  "戻り値": {},
  "副作用": { "state": "探索木と展開数を更新する" },
  "エラー": {}
}
*/
void df_pn_mid(SearchState& state, Index index, std::int64_t thpn, std::int64_t thdn) {
    for (;;) {
        if (state.aborted || is_decided(state.nodes[index])) {
            return;
        }
        if (state.nodes[index].pn >= thpn || state.nodes[index].dn >= thdn) {
            return;
        }
        if (!state.nodes[index].expanded) {
            if (!expand_node(state, index)) {
                return;
            }
            continue;
        }
        const bool is_or = state.nodes[index].is_or;
        const std::int64_t own_pn = state.nodes[index].pn;
        const std::int64_t own_dn = state.nodes[index].dn;
        const std::vector<Index> children = state.nodes[index].children;

        /* 最良の子（OR は pn、AND は dn の最小）と次善の値を求める。 */
        Index best = std::numeric_limits<Index>::max();
        std::int64_t best_value = kInf;
        std::int64_t second_value = kInf;
        for (Index c : children) {
            const std::int64_t value = is_or ? state.nodes[c].pn : state.nodes[c].dn;
            if (best == std::numeric_limits<Index>::max() || value < best_value) {
                second_value = best == std::numeric_limits<Index>::max() ? kInf : best_value;
                best_value = value;
                best = c;
            } else if (value < second_value) {
                second_value = value;
            }
        }
        if (best == std::numeric_limits<Index>::max()) {
            throw std::logic_error("展開済みの節点に子がありません");
        }
        if (is_or) {
            const std::int64_t child_thpn = std::min(thpn, second_value + 1);
            const std::int64_t child_thdn = thdn - own_dn + state.nodes[best].dn;
            df_pn_mid(state, best, child_thpn, child_thdn);
        } else {
            const std::int64_t child_thdn = std::min(thdn, second_value + 1);
            const std::int64_t child_thpn = thpn - own_pn + state.nodes[best].pn;
            df_pn_mid(state, best, child_thpn, child_thdn);
        }
        update_node(state, index);
    }
}

/*
{
  "責務": { "verify_node": "証明木の1節点を、元のグラフに照らして再帰的に検証する" },
  "処理": [
    "節点の添字が範囲内で、経路上に同じ節点がないことを確かめる",
    "攻め側は子が1つで、その辺が合法な王手で、子の節点が辺の先と一致することを確かめる",
    "受け側は合法な辺の数と子の数が一致し、各辺が1回ずつ現れ、子の節点が辺の先と一致することを確かめる",
    "子の手数の最大値に攻め側なら 1 を足す"
  ],
  "引数": {
    "graph": "証明の基になったグラフ",
    "proof": "検証する証明節点",
    "path": "根から現在までの節点の列（循環の検出に使う。検証中に更新する）",
    "error_text": "不正の理由を書く先（nullptr 可）"
  },
  "戻り値": { "moves": "この節点以下の攻め側の手数の最大値。不正なら nullopt" },
  "副作用": { "path": "一時的に節点を追加・削除する" },
  "エラー": {}
}
*/
std::optional<std::size_t> verify_node(const Graph& graph, const ProofNode& proof, std::vector<std::size_t>& path,
                                       std::string* error_text) {
    auto fail = [error_text](const char* reason) -> std::optional<std::size_t> {
        if (error_text != nullptr) {
            *error_text = reason;
        }
        return std::nullopt;
    };
    if (proof.node >= graph.nodes.size()) {
        return fail("証明の節点が範囲外です");
    }
    if (std::find(path.begin(), path.end(), proof.node) != path.end()) {
        return fail("証明木に循環があります");
    }
    const Node& source = graph.nodes[proof.node];
    if (source.cut != Cut::kNone) {
        return fail("打ち切った節点は証明に使えません");
    }
    path.push_back(proof.node);
    std::optional<std::size_t> result;
    if (source.side == Side::kAttacker) {
        if (proof.children.size() != 1) {
            return fail("攻め側の節点は採用した手を1つだけ持つ必要があります");
        }
        const ProofNode& child = proof.children[0];
        if (child.edge >= source.edges.size()) {
            return fail("攻め側の辺の添字が範囲外です");
        }
        const Edge& edge = source.edges[child.edge];
        if (!edge.legal || !edge.check) {
            return fail("攻め側の手が違法、または王手ではありません");
        }
        if (child.node != edge.to) {
            return fail("攻め側の子の節点が辺の先と一致しません");
        }
        const auto sub = verify_node(graph, child, path, error_text);
        if (!sub) {
            return std::nullopt;
        }
        result = *sub + 1;
    } else {
        std::size_t legal_count = 0;
        for (const Edge& e : source.edges) {
            if (e.legal) {
                ++legal_count;
            }
        }
        if (proof.children.size() != legal_count) {
            return fail("受け側の全合法応手が証明木に揃っていません");
        }
        std::vector<bool> seen(source.edges.size(), false);
        std::size_t best = 0;
        for (const ProofNode& child : proof.children) {
            if (child.edge >= source.edges.size() || !source.edges[child.edge].legal) {
                return fail("受け側の応手が合法な辺ではありません");
            }
            if (seen[child.edge]) {
                return fail("受け側の同じ応手が重複しています");
            }
            seen[child.edge] = true;
            if (child.node != source.edges[child.edge].to) {
                return fail("受け側の子の節点が辺の先と一致しません");
            }
            const auto sub = verify_node(graph, child, path, error_text);
            if (!sub) {
                return std::nullopt;
            }
            best = std::max(best, *sub);
        }
        result = best;
    }
    path.pop_back();
    return result;
}

} // namespace

void validate_graph(const Graph& graph) {
    if (graph.nodes.empty()) {
        throw std::invalid_argument("グラフの節点が空です");
    }
    for (const Node& node : graph.nodes) {
        for (const Edge& edge : node.edges) {
            if (edge.to >= graph.nodes.size()) {
                throw std::invalid_argument("辺の先の添字が範囲外です");
            }
        }
    }
}

SearchResult proof_number_search(const Graph& graph, const SearchOptions& options) {
    validate_graph(graph);
    StaticGraphSource source(graph);
    return proof_number_search(source, options);
}

SearchResult proof_number_search(GraphSource& source, const SearchOptions& options) {
    SearchState state = prepare_state(source, options);
    while (!is_decided(state.nodes[0])) {
        const Index leaf = select_leaf(state);
        if (!expand_node(state, leaf)) {
            break;
        }
        update_ancestors(state, leaf);
    }
    return finish_result(state);
}

SearchResult df_pn_search(const Graph& graph, const SearchOptions& options) {
    validate_graph(graph);
    StaticGraphSource source(graph);
    return df_pn_search(source, options);
}

SearchResult df_pn_search(GraphSource& source, const SearchOptions& options) {
    SearchState state = prepare_state(source, options);
    df_pn_mid(state, 0, kInf, kInf);
    return finish_result(state);
}

std::optional<std::size_t> verify_proof(const Graph& graph, const ProofNode& proof, std::string* error_text) {
    validate_graph(graph);
    if (proof.edge != kNoEdge) {
        if (error_text != nullptr) {
            *error_text = "根の証明節点は辺を持てません";
        }
        return std::nullopt;
    }
    std::vector<std::size_t> path;
    return verify_node(graph, proof, path, error_text);
}

} // namespace kadoka::tsume
