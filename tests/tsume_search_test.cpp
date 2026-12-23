#include "kadoka/tsume/tsume_search.hpp"

#include <chrono>
#include <cstdio>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using kadoka::tsume::Edge;
using kadoka::tsume::Graph;
using kadoka::tsume::Node;
using kadoka::tsume::ProofNode;
using kadoka::tsume::SearchOptions;
using kadoka::tsume::SearchResult;
using kadoka::tsume::Side;
using kadoka::tsume::Verdict;

int g_failures = 0;

/* 条件が偽なら失敗として数え、行を表示する。 */
#define TSUME_CHECK(cond)                                                                                              \
    do {                                                                                                               \
        if (!(cond)) {                                                                                                 \
            std::cerr << __FILE__ << ":" << __LINE__ << ": " #cond "\n";                                               \
            ++g_failures;                                                                                              \
        }                                                                                                              \
    } while (false)

/*
{
  "責務": { "GraphBuilder": "テスト用の小さな探索木（グラフ）を、節点と辺を追加して組み立てる" },
  "フィールド": { "graph": "組み立て中のグラフ" }
}
*/
struct GraphBuilder {
    Graph graph;

    /* 手番を指定して節点を追加し、その添字を返す。 */
    std::size_t node(Side side) {
        graph.nodes.push_back(Node{side, {}});
        return graph.nodes.size() - 1;
    }

    /* 節点から辺を追加する。legal と check は既定で合法な王手。 */
    void edge(std::size_t from, std::size_t to, bool legal = true, bool check = true) {
        graph.nodes[from].edges.push_back(Edge{to, legal, check});
    }
};

/*
{
  "責務": { "make_mate_chain": "攻め側 n 手で詰む一本道の木を作る（各手に非王手の distractor を加える）" },
  "処理": [
    "攻め側 A_i が王手 D_i を指し、受け側 D_i は合法応手 A_(i+1) を1つ持つ",
    "最後の D_(n-1) は合法手がなく詰み",
    "A_i は非王手の辺 X_i も持つが、X_i の先は王手のない攻め側の節点 Z_i なので探索に使われない"
  ],
  "引数": { "moves": "攻め側の手数 n（1 以上）" },
  "戻り値": { "graph": "作ったグラフ（根は A_0）" },
  "副作用": {},
  "エラー": {}
}
*/
Graph make_mate_chain(std::size_t moves) {
    GraphBuilder b;
    std::vector<std::size_t> attackers;
    std::vector<std::size_t> defenders;
    for (std::size_t i = 0; i < moves; ++i) {
        attackers.push_back(b.node(Side::kAttacker));
        defenders.push_back(b.node(Side::kDefender));
        const std::size_t quiet = b.node(Side::kDefender);
        const std::size_t dead = b.node(Side::kAttacker);
        b.edge(attackers[i], defenders[i]);
        b.edge(attackers[i], quiet, true, false);
        b.edge(quiet, dead);
    }
    for (std::size_t i = 0; i + 1 < moves; ++i) {
        b.edge(defenders[i], attackers[i + 1]);
    }
    return b.graph;
}

/*
{
  "責務": { "make_mate_in_three_branch": "受け側が2通りの応手を持つ3手詰みの木を作る" },
  "処理": [
    "根 A0 が王手 D1 を指す。D1 の応手は A2（1手詰み）と A3（さらに2手で詰み）",
    "A2 の王手 D4 は合法手がなく詰み。A3 の王手 D5 は応手 A6 を持ち、A6 の王手 D7 は詰み"
  ],
  "引数": {},
  "戻り値": { "graph": "作ったグラフ（根は A0。詰み手数は 3）" },
  "副作用": {},
  "エラー": {}
}
*/
Graph make_mate_in_three_branch() {
    GraphBuilder b;
    const std::size_t a0 = b.node(Side::kAttacker);
    const std::size_t d1 = b.node(Side::kDefender);
    const std::size_t a2 = b.node(Side::kAttacker);
    const std::size_t a3 = b.node(Side::kAttacker);
    const std::size_t d4 = b.node(Side::kDefender);
    const std::size_t d5 = b.node(Side::kDefender);
    const std::size_t a6 = b.node(Side::kAttacker);
    const std::size_t d7 = b.node(Side::kDefender);
    b.edge(a0, d1);
    b.edge(d1, a2);
    b.edge(d1, a3);
    b.edge(a2, d4);
    b.edge(a3, d5);
    b.edge(d5, a6);
    b.edge(a6, d7);
    return b.graph;
}

/*
{
  "責務": { "make_non_mate": "王手が無い手では詰まない木を作る（非王手の詰みは王手限定により数えない）" },
  "処理": [
    "根 A0 の王手 D1 は応手 A2 を持つ",
    "A2 は王手を持たず、非王手の辺の先 D3 は合法手のない詰み局面だが、探索に使われない"
  ],
  "引数": {},
  "戻り値": { "graph": "作ったグラフ" },
  "副作用": {},
  "エラー": {}
}
*/
Graph make_non_mate() {
    GraphBuilder b;
    const std::size_t a0 = b.node(Side::kAttacker);
    const std::size_t d1 = b.node(Side::kDefender);
    const std::size_t a2 = b.node(Side::kAttacker);
    const std::size_t d3 = b.node(Side::kDefender);
    b.edge(a0, d1);
    b.edge(d1, a2);
    b.edge(a2, d3, true, false);
    return b.graph;
}

/*
{
  "責務": { "make_cycle": "同じ局面へ戻る循環を含む木を作る（循環を証明に使わないことを確かめる）" },
  "処理": [
    "根 A0 の王手 D1 の応手は A0 に戻る（循環）",
    "A0 には他の王手がない"
  ],
  "引数": {},
  "戻り値": { "graph": "作ったグラフ" },
  "副作用": {},
  "エラー": {}
}
*/
Graph make_cycle() {
    GraphBuilder b;
    const std::size_t a0 = b.node(Side::kAttacker);
    const std::size_t d1 = b.node(Side::kDefender);
    b.edge(a0, d1);
    b.edge(d1, a0);
    return b.graph;
}

/*
{
  "責務": { "make_illegal_check": "違法な王手の辺だけが詰みに見える木を作る（違法手は無視されることを確かめる）" },
  "処理": [
    "根 A0 の王手 D1 は違法（legal が false）で、D1 は詰みの形",
    "A0 の非王手 X1 は合法で、応手 Z2 は王手を持たない"
  ],
  "引数": {},
  "戻り値": { "graph": "作ったグラフ" },
  "副作用": {},
  "エラー": {}
}
*/
Graph make_illegal_check() {
    GraphBuilder b;
    const std::size_t a0 = b.node(Side::kAttacker);
    const std::size_t d1 = b.node(Side::kDefender);
    const std::size_t x1 = b.node(Side::kDefender);
    const std::size_t z2 = b.node(Side::kAttacker);
    b.edge(a0, d1, false, true);
    b.edge(a0, x1, true, false);
    b.edge(x1, z2);
    return b.graph;
}

/* 判定の一覧の1件。期待する判定と limit_free、詰み手数（kProven のとき）を持つ。 */
struct Case {
    const char* name;
    Graph graph;
    SearchOptions options;
    Verdict verdict;
    bool limit_free;
    std::size_t moves;
};

/* 両方式の結果を検査し、表示用の行を作る。 */
void run_case(const Case& c) {
    const auto t0 = std::chrono::steady_clock::now();
    const SearchResult pns = kadoka::tsume::proof_number_search(c.graph, c.options);
    const auto t1 = std::chrono::steady_clock::now();
    const SearchResult dfpn = kadoka::tsume::df_pn_search(c.graph, c.options);
    const auto t2 = std::chrono::steady_clock::now();

    for (const SearchResult* r : {&pns, &dfpn}) {
        TSUME_CHECK(r->verdict == c.verdict);
        if (r->verdict != Verdict::kUnknownBudget) {
            TSUME_CHECK(r->limit_free == c.limit_free);
        }
        if (r->verdict == Verdict::kProven) {
            TSUME_CHECK(r->proof.has_value());
            if (r->proof) {
                std::string error;
                const auto moves = kadoka::tsume::verify_proof(c.graph, *r->proof, &error);
                TSUME_CHECK(moves.has_value());
                if (moves) {
                    TSUME_CHECK(*moves == c.moves);
                }
            }
        } else {
            TSUME_CHECK(!r->proof.has_value());
        }
    }

    const auto pns_us = std::chrono::duration_cast<std::chrono::microseconds>(t1 - t0).count();
    const auto dfpn_us = std::chrono::duration_cast<std::chrono::microseconds>(t2 - t1).count();
    std::printf("%-28s pns: expansions=%-6zu us=%-8lld  df-pn: expansions=%-6zu us=%-8lld\n", c.name, pns.expansions,
                static_cast<long long>(pns_us), dfpn.expansions, static_cast<long long>(dfpn_us));
}

/* 1/3/5手詰・不詰・深さ制限・予算切れ・循環・違法手の判定を、両方式で検査する。 */
void test_fixture_verdicts() {
    const SearchOptions wide{31, 100000};
    const std::vector<Case> cases = {
        {"mate_in_1", make_mate_chain(1), wide, Verdict::kProven, true, 1},
        {"mate_in_3_branch", make_mate_in_three_branch(), wide, Verdict::kProven, true, 3},
        {"mate_in_3_chain", make_mate_chain(3), wide, Verdict::kProven, true, 3},
        {"mate_in_5_chain", make_mate_chain(5), wide, Verdict::kProven, true, 5},
        {"non_mate", make_non_mate(), wide, Verdict::kDisproven, true, 0},
        {"cycle_not_proof", make_cycle(), wide, Verdict::kDisproven, false, 0},
        {"illegal_check_ignored", make_illegal_check(), wide, Verdict::kDisproven, true, 0},
        {"depth_limit_4_plies", make_mate_chain(3), SearchOptions{4, 100000}, Verdict::kDisproven, false, 0},
        {"depth_limit_5_plies", make_mate_chain(3), SearchOptions{5, 100000}, Verdict::kProven, true, 3},
        {"budget_2_unknown", make_mate_chain(3), SearchOptions{31, 2}, Verdict::kUnknownBudget, true, 0},
    };
    std::printf("%-28s\n", "fixture");
    for (const Case& c : cases) {
        run_case(c);
    }
}

/* 証明木の再検証が、正しい証明を通し、改ざんした証明を拒否することを確かめる。 */
void test_proof_verification() {
    const Graph graph = make_mate_in_three_branch();
    const SearchResult result = kadoka::tsume::proof_number_search(graph, SearchOptions{31, 100000});
    TSUME_CHECK(result.verdict == Verdict::kProven);
    if (!result.proof) {
        ++g_failures;
        return;
    }
    std::string error;
    TSUME_CHECK(kadoka::tsume::verify_proof(graph, *result.proof, &error) == std::optional<std::size_t>{3});

    /* 受け側の応手を1つ抜くと、全応手の再検証で拒否する。 */
    ProofNode missing_reply = *result.proof;
    missing_reply.children[0].children.pop_back();
    TSUME_CHECK(!kadoka::tsume::verify_proof(graph, missing_reply, &error).has_value());
    TSUME_CHECK(!error.empty());

    /* 攻め側の手を非王手の辺へ差し替えると拒否する。 */
    const Graph quiet_graph = make_non_mate();
    ProofNode fake;
    fake.node = 0;
    fake.children.push_back(ProofNode{1, 0, {}});
    fake.children[0].children.push_back(ProofNode{2, 0, {}});
    fake.children[0].children[0].children.push_back(ProofNode{3, 0, {}});
    TSUME_CHECK(!kadoka::tsume::verify_proof(quiet_graph, fake, &error).has_value());
}

/* 不正な入力（辺の先の範囲外、上限が 0）を例外で拒否することを確かめる。 */
void test_invalid_inputs() {
    Graph bad;
    bad.nodes.push_back(Node{Side::kAttacker, {Edge{5, true, true}}});
    bool threw = false;
    try {
        (void)kadoka::tsume::proof_number_search(bad, SearchOptions{31, 100});
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    TSUME_CHECK(threw);

    threw = false;
    try {
        (void)kadoka::tsume::df_pn_search(make_mate_chain(1), SearchOptions{0, 100});
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    TSUME_CHECK(threw);
}

} // namespace

int main() {
    test_fixture_verdicts();
    test_proof_verification();
    test_invalid_inputs();
    if (g_failures != 0) {
        std::cerr << "tsume_search_test: " << g_failures << " failure(s)\n";
        return 1;
    }
    std::cout << "tsume_search_test: all checks passed\n";
    return 0;
}
