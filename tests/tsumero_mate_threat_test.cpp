#include "kadoka/tsumero/mate_threat.hpp"

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using kadoka::tsumero::kDefaultNodeLimit;
using kadoka::tsumero::ProofVerdict;
using kadoka::tsumero::prove_inevitable_mate;
using kadoka::tsumero::prove_mate_threat;
using kadoka::tsumero::TacticalPort;
using kadoka::tsumero::TacticalResult;

int g_failures = 0;

/*
{
  "責務": "条件が偽なら失敗を記録して表示する",
  "引数": { "ok": "検査結果", "name": "検査名" }
}
*/
void expect(bool ok, const std::string& name) {
    if (!ok) {
        ++g_failures;
        std::printf("FAILED: %s\n", name.c_str());
    }
}

/*
{
  "責務": "手番を持つ有向グラフの試験用の局面。局面は節の番号で、合法手は子の番号",
  "フィールド": {
    "children": "各節の合法手（子の節）。空なら手番側は負け",
    "pass_node": "想定手番の節。-1 なら想定手番を使えない（王手中を表す）"
  }
}
*/
struct Graph {
    std::vector<std::vector<int>> children;
    std::vector<int> pass_node;
};

/*
{
  "責務": "試験用グラフを TacticalPort に写す。手は移動先の節、局面の遷移は手そのもの",
  "引数": { "g": "試験用グラフ（呼び出し中は生存していること）" },
  "戻り値": "局面の口"
}
*/
TacticalPort<int, int> make_port(const Graph& g) {
    TacticalPort<int, int> port;
    port.legal_moves = [&g](const int& s) { return g.children.at(static_cast<std::size_t>(s)); };
    port.apply = [](const int& /*s*/, const int& m) { return m; };
    port.can_pass = [&g](const int& s) { return g.pass_node.at(static_cast<std::size_t>(s)) >= 0; };
    port.pass_turn = [&g](const int& s) { return g.pass_node.at(static_cast<std::size_t>(s)); };
    return port;
}

/*
{
  "責務": "1手詰みの必至（防御側の唯一の応手の後に攻方が1手で詰ませる）を確かめる",
  "処理": ["節0（防御側）→1（攻方）→2（防御側に手が無い）"]
}
*/
void test_one_move_mate_is_inevitable() {
    Graph g{{{1}, {2}, {}}, {-1, -1, -1}};
    const auto port = make_port(g);
    const TacticalResult<int> r = prove_inevitable_mate(port, 0, 1);
    expect(r.verdict == ProofVerdict::kProven, "1手詰みの必至は証明される");
    expect(!r.defense.has_value(), "証明時は反例の受けを記録しない");
    expect(!r.uses_virtual_turn, "必至は想定手番を使わない");
    expect(r.nodes > 0, "探索ノード数が記録される");
    const TacticalResult<int> shallow = prove_inevitable_mate(port, 0, 0);
    expect(shallow.verdict == ProofVerdict::kNotProven, "手数0では証明できない");
}

/*
{
  "責務": "必至に見えるが受かる局面で、反例の受けが記録されることを確かめる",
  "処理": ["節0の応手は1（詰む）と3（受かる）。3の後は攻方が詰ませられない"]
}
*/
void test_looks_inevitable_but_defense_holds() {
    Graph g{{{1, 3}, {2}, {}, {4}, {5}, {}}, {-1, -1, -1, -1, -1, -1}};
    const auto port = make_port(g);
    const TacticalResult<int> r = prove_inevitable_mate(port, 0, 1);
    expect(r.verdict == ProofVerdict::kNotProven, "受かる局面は必至ではない");
    expect(r.defense.has_value() && *r.defense == 3, "反例の受け（節3）が記録される");
}

/*
{
  "責務": "詰めろ（想定手番で詰む）と必至（実際の全応手で詰む）が区別されることを確かめる",
  "処理": [
    "節0は想定手番（節10）で1手詰みだが、実際の応手1で逃げられるため必至ではない",
    "詰めろの証明手は想定手番の節11への手"
  ]
}
*/
void test_mate_threat_is_distinct_from_inevitable() {
    Graph g{{{1}, {}, {}, {}, {}, {}, {}, {}, {}, {}, {11}, {}}, {10, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1}};
    const auto port = make_port(g);
    const TacticalResult<int> threat = prove_mate_threat(port, 0, 1);
    expect(threat.verdict == ProofVerdict::kProven, "想定手番で詰むなら詰めろ");
    expect(threat.uses_virtual_turn, "詰めろは想定手番を使う");
    expect(threat.key_move.has_value() && *threat.key_move == 11, "証明手が記録される");
    const TacticalResult<int> inevitable = prove_inevitable_mate(port, 0, 1);
    expect(inevitable.verdict == ProofVerdict::kNotProven, "詰めろでも受かれば必至ではない");
    expect(inevitable.defense.has_value() && *inevitable.defense == 1, "逃げる応手（節1）が反例になる");
}

/*
{
  "責務": "王手中など想定手番を使えない局面が対象外になることを確かめる",
  "処理": ["節0は想定手番を使えず、想定手番の判定は kNotApplicable になる"]
}
*/
void test_pass_not_allowed_is_not_applicable() {
    Graph g{{{1}, {}}, {-1, -1}};
    const auto port = make_port(g);
    const TacticalResult<int> r = prove_mate_threat(port, 0, 3);
    expect(r.verdict == ProofVerdict::kNotApplicable, "想定手番不可の局面は対象外");
    expect(!r.uses_virtual_turn, "対象外の時は想定手番を使わない");
}

/*
{
  "責務": "ノード上限に達した時に kUnknown になり、確定した反証と混ざらないことを確かめる",
  "処理": ["ノード上限1では、受かる節3の検査が打ち切られ kUnknown になる"]
}
*/
void test_node_limit_gives_unknown() {
    Graph g{{{1, 3}, {2}, {}, {4}, {5}, {}}, {-1, -1, -1, -1, -1, -1}};
    const auto port = make_port(g);
    const TacticalResult<int> r = prove_inevitable_mate(port, 0, 1, 1);
    expect(r.verdict == ProofVerdict::kUnknown, "上限に達した判定は unknown");
    expect(!r.defense.has_value(), "unknown では反例を記録しない");
}

/*
{
  "責務": "循環するグラフでも深さ上限で有限に終わり、証明されないことを確かめる",
  "処理": ["節1と節2が往復し、攻方は詰ませられない"]
}
*/
void test_cycle_terminates_by_depth() {
    Graph g{{{1}, {2}, {1}}, {-1, -1, -1}};
    const auto port = make_port(g);
    const TacticalResult<int> r = prove_inevitable_mate(port, 0, 3);
    expect(r.verdict == ProofVerdict::kNotProven, "循環では証明されない");
}

/*
{
  "責務": "防御側が勝ちを宣言できる口では、全応手で詰む局面でも必至にならないことを確かめる",
  "処理": ["1手詰みの必至のグラフに、節0で宣言できる関数を足す"]
}
*/
void test_declaration_refutes() {
    Graph g{{{1}, {2}, {}}, {-1, -1, -1}};
    auto port = make_port(g);
    port.can_declare_win = [](const int& s) { return s == 0; };
    const TacticalResult<int> r = prove_inevitable_mate(port, 0, 1);
    expect(r.verdict == ProofVerdict::kNotProven, "宣言できる局面は必至ではない");
    expect(r.refuted_by_declaration && !r.defense.has_value(), "宣言による反証は受けの手を持たない");
}

/*
{
  "責務": "不正な引数と未設定の口が例外になることを確かめる",
  "処理": ["深さ負・ノード上限0・未設定の関数の3つを検査する"]
}
*/
void test_invalid_arguments_throw() {
    Graph g{{{1}, {}}, {-1, -1}};
    const auto port = make_port(g);
    bool thrown = false;
    try {
        (void)prove_inevitable_mate(port, 0, -1);
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    expect(thrown, "深さ負は例外");

    thrown = false;
    try {
        (void)prove_mate_threat(port, 0, 1, 0);
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    expect(thrown, "ノード上限0は例外");

    TacticalPort<int, int> empty_port;
    thrown = false;
    try {
        (void)prove_inevitable_mate(empty_port, 0, 1);
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    expect(thrown, "未設定の口は例外");
}

/*
{
  "責務": "判定結果の識別名と既定のノード上限を確かめる",
  "処理": ["識別名が仕様どおりであることと、既定の上限が正であることを検査する"]
}
*/
void test_names_and_default_limit() {
    expect(std::string(kadoka::tsumero::to_string(ProofVerdict::kProven)) == "proven", "proven の識別名");
    expect(std::string(kadoka::tsumero::to_string(ProofVerdict::kNotProven)) == "not_proven", "not_proven の識別名");
    expect(std::string(kadoka::tsumero::to_string(ProofVerdict::kUnknown)) == "unknown", "unknown の識別名");
    expect(std::string(kadoka::tsumero::to_string(ProofVerdict::kNotApplicable)) == "not_applicable",
           "not_applicable の識別名");
    expect(kDefaultNodeLimit > 0, "既定のノード上限は正");
}

} /* namespace */

int main() {
    test_one_move_mate_is_inevitable();
    test_looks_inevitable_but_defense_holds();
    test_mate_threat_is_distinct_from_inevitable();
    test_pass_not_allowed_is_not_applicable();
    test_node_limit_gives_unknown();
    test_cycle_terminates_by_depth();
    test_declaration_refutes();
    test_invalid_arguments_throw();
    test_names_and_default_limit();
    if (g_failures != 0) {
        std::printf("tsumero mate threat test: %d failure(s)\n", g_failures);
        return 1;
    }
    std::printf("tsumero mate threat test: OK\n");
    return 0;
}
