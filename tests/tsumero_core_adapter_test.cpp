#include "kadoka/attack.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/tsumero/core_adapter.hpp"
#include "kadoka/usi.hpp"

#include <cstdio>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using kadoka::shogi::Color;
using kadoka::shogi::Move;
using kadoka::shogi::Position;
using kadoka::tsumero::ProofVerdict;
using kadoka::tsumero::prove_inevitable_mate;
using kadoka::tsumero::prove_mate_threat;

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
  "責務": "局面に USI の指し手を指した局面を返す",
  "引数": { "p": "局面", "usi": "合法手の USI 文字列" },
  "戻り値": "着手後の局面",
  "エラー": "合法手でない時は std::invalid_argument を投げる"
}
*/
Position play(const Position& p, const std::string& usi) {
    const auto move = kadoka::shogi::move_from_usi(p, usi);
    if (!move) {
        throw std::invalid_argument("合法手ではありません: " + usi);
    }
    return p.after_move(*move);
}

/*
{
  "責務": "非王手の手だけが必至を作る局面で、正解手と王手でないことを確かめる",
  "処理": [
    "攻方の全合法手のうち王手でない手を調べ、必至になる手が 2三歩成だけであることを確かめる",
    "1手詰めが無い局面であること、ノード上限1では unknown になることも確かめる"
  ]
}
*/
void test_quiet_move_is_the_answer() {
    const auto port = kadoka::tsumero::make_core_port();
    const Position root = Position::from_sfen("7k1/9/9/7P1/9/9/9/9/K8 b G 1");
    for (const Move& m : port.legal_moves(root)) {
        expect(!port.legal_moves(root.after_move(m)).empty(), "根の局面に1手詰めは無い");
    }
    std::vector<std::string> answers;
    for (const Move& m : port.legal_moves(root)) {
        const Position after = root.after_move(m);
        if (kadoka::shogi::is_in_check(after, Color::White)) {
            continue;
        }
        if (prove_inevitable_mate(port, after, 1).verdict == ProofVerdict::kProven) {
            answers.push_back(kadoka::shogi::move_to_usi(m));
        }
    }
    expect(answers.size() == 1 && answers.front() == "2d2c+", "非王手の正解は 2d2c+ だけ");
    const auto limited = prove_inevitable_mate(port, play(root, "2d2c+"), 1, 1);
    expect(limited.verdict == ProofVerdict::kUnknown, "ノード上限1では unknown");
    expect(!limited.defense.has_value(), "unknown では受けを記録しない");
}

/*
{
  "責務": "詰めろだが受かる実局面で、想定手番の詰みと必至の反証を確かめる",
  "処理": ["5二金打の詰めろは、玉が逃げる受けがあるため必至ではない"]
}
*/
void test_mate_threat_with_defense() {
    const auto port = kadoka::tsumero::make_core_port();
    const Position root = Position::from_sfen("4k4/9/4P4/9/9/9/9/9/K8 w G 1");
    expect(prove_mate_threat(port, root, 1).verdict == ProofVerdict::kProven, "詰めろである");
    const auto inevitable = prove_inevitable_mate(port, root, 1);
    expect(inevitable.verdict == ProofVerdict::kNotProven, "受かるので必至ではない");
    expect(inevitable.defense.has_value(), "反例の受けを記録する");
}

/*
{
  "責務": "攻方の脅威があっても、防御側の反撃（逆に詰ます手）で必至が崩れることを確かめる",
  "処理": [
    "反撃の駒（9七歩と8七金）が無い局面は必至であることを対照にする",
    "反撃の駒がある局面は詰めろだが必至ではなく、攻方を詰ます応手があることを確かめる"
  ]
}
*/
void test_counter_attack_refutes() {
    const auto port = kadoka::tsumero::make_core_port();
    const Position control = Position::from_sfen("7k1/9/7+P1/9/9/9/9/9/K8 w G 2");
    expect(prove_inevitable_mate(port, control, 1).verdict == ProofVerdict::kProven, "反撃が無ければ必至");
    const Position root = Position::from_sfen("7k1/9/7+P1/9/9/9/pg7/9/K8 w G 2");
    expect(prove_mate_threat(port, root, 1).verdict == ProofVerdict::kProven, "反撃があっても詰めろではある");
    const auto r = prove_inevitable_mate(port, root, 1);
    expect(r.verdict == ProofVerdict::kNotProven && r.defense.has_value(), "反撃があるので必至ではない");
    expect(port.legal_moves(play(root, "8g9h")).empty(), "8g9h は攻方を詰ます");
}

/*
{
  "責務": "防御側が入玉宣言で勝てる局面が必至にならないことを確かめる",
  "処理": ["後手玉が敵陣にあり、駒数と点数の条件を満たす局面を使う"]
}
*/
void test_entering_king_declaration_refutes() {
    const auto port = kadoka::tsumero::make_core_port();
    const Position root = Position::from_sfen("5K3/9/9/9/9/9/+r+r+b+b+r4/+p+p7/+p+p+p+p+p+p+p+pk w - 1");
    const auto r = prove_inevitable_mate(port, root, 1);
    expect(r.verdict == ProofVerdict::kNotProven, "宣言できるので必至ではない");
    expect(r.refuted_by_declaration && !r.defense.has_value(), "宣言による反証を記録する");
}

/*
{
  "責務": "想定手番の局面の内容と、王手中に想定手番が使えないことを確かめる",
  "処理": ["盤面と持ち駒が変わらず手番だけが逆になること、王手中は対象外と例外になることを検査する"]
}
*/
void test_virtual_pass() {
    const auto port = kadoka::tsumero::make_core_port();
    const Position quiet = Position::from_sfen("4k4/9/4P4/9/9/9/9/9/K8 w G 1");
    expect(kadoka::tsumero::virtual_pass(quiet).to_sfen() == "4k4/9/4P4/9/9/9/9/9/K8 b G 2", "手番だけが逆になる");
    const Position checked = Position::from_sfen("4k4/4G4/9/9/9/9/9/9/K8 w - 1");
    expect(prove_mate_threat(port, checked, 1).verdict == ProofVerdict::kNotApplicable, "王手中は対象外");
    bool thrown = false;
    try {
        (void)kadoka::tsumero::virtual_pass(checked);
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    expect(thrown, "王手中の想定手番は例外");
}

} /* namespace */

int main() {
    test_quiet_move_is_the_answer();
    test_mate_threat_with_defense();
    test_counter_attack_refutes();
    test_entering_king_declaration_refutes();
    test_virtual_pass();
    if (g_failures != 0) {
        std::printf("tsumero core adapter test: %d failure(s)\n", g_failures);
        return 1;
    }
    std::printf("tsumero core adapter test: OK\n");
    return 0;
}
