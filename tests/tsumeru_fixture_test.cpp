// つめるやつの詰み証明の fixture（#191・#195）。3手詰・5手詰・循環・df-pn との一致・証明木の記録を検証する。
#include "kadoka/tsumeru/df_pn.hpp"
#include "kadoka/tsumeru/label_dataset.hpp"
#include "kadoka/tsumeru/mate_proof.hpp"

#include <fstream>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <string>

namespace {

using kadoka::shogi::Position;
using kadoka::tsumeru::ProofBudget;
using kadoka::tsumeru::ProofStatus;

// 王手限定の最短詰みが N 手の fixture（fixture_gen の mate モードの出力。N-1 手では詰まないことを確かめている）
const char* const kMateInOne = "k8/8R/1G7/9/9/9/9/9/K8 b - 1";
const char* const kMateInThree = "B4k3/9/9/4K2R1/9/9/9/2R6/9 b - 1";
const char* const kMateInFive = "7N1/3K1k3/3R5/9/9/1R7/9/9/9 b - 1";
// 王手の循環で N=4 以上が Unknown になる fixture（fixture_gen の cycle モード）
const char* const kCycle = "8k/6R2/9/6G2/9/9/9/9/K8 b - 1";

/* {
  "責務": { "require": "期待条件が偽なら失敗理由を付けて例外を投げる" },
  "引数": { "condition": "期待条件", "message": "失敗理由" },
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": { "std::runtime_error": "期待条件が偽" }
} */
void require(const bool condition, const std::string& message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

/* {
  "責務": { "prove_status": "王手限定の詰み証明の状態を N 手で返す" },
  "引数": { "sfen": "局面", "mate_moves": "N" },
  "戻り値": { "status": "状態" },
  "副作用": "なし",
  "エラー": "なし"
} */
ProofStatus prove_status(const char* const sfen, const unsigned mate_moves) {
    const Position root = Position::from_sfen(sfen);
    return kadoka::tsumeru::prove_mate_in(root, mate_moves, ProofBudget{200000}).status;
}

void test_three_move_fixture() {
    const Position root = Position::from_sfen(kMateInThree);
    const auto proven = kadoka::tsumeru::prove_mate_in(root, 3, ProofBudget{200000});
    require(proven.status == ProofStatus::Proved, "3手詰の fixture は N=3 で証明できるべき");
    require(proven.proof.has_value(), "証明できたら証明木を持つべき");
    require(kadoka::tsumeru::verify_mate_proof(root, *proven.proof, 3), "3手詰の証明木は再検証を通るべき");
    require(prove_status(kMateInThree, 2) == ProofStatus::NoMateWithinDepth, "3手詰の fixture は N=2 では詰まないはず");
}

void test_five_move_fixture() {
    const Position root = Position::from_sfen(kMateInFive);
    const auto proven = kadoka::tsumeru::prove_mate_in(root, 5, ProofBudget{200000});
    require(proven.status == ProofStatus::Proved, "5手詰の fixture は N=5 で証明できるべき");
    require(kadoka::tsumeru::verify_mate_proof(root, *proven.proof, 5), "5手詰の証明木は再検証を通るべき");
    require(prove_status(kMateInFive, 4) == ProofStatus::NoMateWithinDepth, "5手詰の fixture は N=4 では詰まないはず");
}

void test_cycle_fixture_is_unknown() {
    // 循環（経路上の局面への戻り）は未確定にする。詰みにも不詰にもしない
    require(prove_status(kCycle, 4) == ProofStatus::Unknown, "循環の fixture は N=4 で Unknown のはず");
    require(prove_status(kCycle, 5) == ProofStatus::Unknown, "循環の fixture は N=5 で Unknown のはず");
}

void test_dfpn_agrees_on_fixtures() {
    const Position one = Position::from_sfen(kMateInOne);
    require(kadoka::tsumeru::prove_mate_dfpn(one, 1, ProofBudget{200000}).status == ProofStatus::Proved,
            "df-pn は1手詰で証明するべき");
    const Position three = Position::from_sfen(kMateInThree);
    require(kadoka::tsumeru::prove_mate_dfpn(three, 3, ProofBudget{200000}).status == ProofStatus::Proved,
            "df-pn は3手詰で証明するべき");
    require(kadoka::tsumeru::prove_mate_dfpn(three, 2, ProofBudget{200000}).status == ProofStatus::NoMateWithinDepth,
            "df-pn は3手詰の fixture を N=2 で不詰とするべき");
    const Position five = Position::from_sfen(kMateInFive);
    require(kadoka::tsumeru::prove_mate_dfpn(five, 5, ProofBudget{200000}).status == ProofStatus::Proved,
            "df-pn は5手詰で証明するべき");
    require(kadoka::tsumeru::prove_mate_dfpn(five, 4, ProofBudget{200000}).status == ProofStatus::NoMateWithinDepth,
            "df-pn は5手詰の fixture を N=4 で不詰とするべき");
}

void test_dfpn_treats_cycle_as_disproof() {
    // 既知の差: df-pn は循環を不詰（pn=∞）として扱うため、prove_mate_in の Unknown と結論が違う（#191 の計測の根拠）
    const Position root = Position::from_sfen(kCycle);
    require(kadoka::tsumeru::prove_mate_dfpn(root, 4, ProofBudget{200000}).status == ProofStatus::NoMateWithinDepth,
            "df-pn は循環の fixture を不詰として返す（既知の差）");
    require(prove_status(kCycle, 4) == ProofStatus::Unknown, "本番の証明は同じ局面を Unknown として返すべき");
}

void test_small_budget_is_exhausted() {
    const Position root = Position::from_sfen(kMateInFive);
    require(kadoka::tsumeru::prove_mate_in(root, 5, ProofBudget{100}).status == ProofStatus::BudgetExhausted,
            "ノード上限が小さいと予算切れになるべき");
    require(kadoka::tsumeru::prove_mate_dfpn(root, 5, ProofBudget{100}).status == ProofStatus::BudgetExhausted,
            "df-pn もノード上限が小さいと予算切れになるべき");
}

void test_proof_tree_is_recorded_and_parsed() {
    // #194 の証明木の記録: 文字列にして戻し、再検証を通ることを確かめる
    const Position root = Position::from_sfen(kMateInThree);
    const kadoka::tsumeru::LabelRecord record =
        kadoka::tsumeru::label_position(root, 3, ProofBudget{200000}, "game-1", "fixture");
    require(record.label == kadoka::tsumeru::TsumeLabel::Positive, "3手詰は Positive のはず");
    require(!record.proof_tree.empty(), "Positive の記録には証明木の文字列が入るべき");
    const std::optional<kadoka::tsumeru::MateProof> parsed = kadoka::tsumeru::parse_mate_proof(root, record.proof_tree);
    require(parsed.has_value(), "記録した証明木は読み戻せるべき");
    require(kadoka::tsumeru::verify_mate_proof(root, *parsed, 3), "読み戻した証明木は再検証を通るべき");
    require(kadoka::tsumeru::serialize_mate_proof(*parsed) == record.proof_tree, "書き直した文字列は元と同じはず");
    require(kadoka::tsumeru::label_position(root, 2, ProofBudget{200000}, "game-1", "fixture").proof_tree.empty(),
            "Negative の記録には証明木を入れないはず");
}

void test_broken_proof_text_is_rejected() {
    const Position root = Position::from_sfen(kMateInThree);
    require(!kadoka::tsumeru::parse_mate_proof(root, "").has_value(), "空の文字列は読めないはず");
    require(!kadoka::tsumeru::parse_mate_proof(root, "zz(").has_value(), "不正な指し手は読めないはず");
    require(!kadoka::tsumeru::parse_mate_proof(root, "6e6d(").has_value(), "閉じていない文字列は読めないはず");
}

void test_fixed_set_agrees_with_dfpn() {
    // #195 の固定 SFEN 集合: 本番と df-pn の結論は、循環の fixture 以外で一致するべき（結果は DESIGN_V1 に記録）
    std::ifstream input(std::string(KADOKA_TSUMERU_FIXTURE_DIR) + "/fixed_sfen_v1.txt");
    require(static_cast<bool>(input), "固定 SFEN 集合を開けるべき");
    std::string line;
    std::size_t checked = 0;
    while (std::getline(input, line)) {
        if (line.empty() || line[0] == '#') {
            continue;
        }
        std::istringstream fields(line);
        std::string name;
        fields >> name;
        std::string rest;
        std::getline(fields, rest);
        const Position root = Position::from_sfen(rest.substr(1));
        const auto proof = kadoka::tsumeru::prove_mate_in(root, 3, ProofBudget{200000});
        const auto dfpn = kadoka::tsumeru::prove_mate_dfpn(root, 3, ProofBudget{200000});
        require(proof.status == dfpn.status || name.rfind("cycle", 0) == 0,
                "固定 SFEN 集合の結論が df-pn と違う: " + name);
        ++checked;
    }
    require(checked >= 20, "固定 SFEN 集合は20局面以上あるべき");
}

} // namespace

int main() {
    test_three_move_fixture();
    test_five_move_fixture();
    test_cycle_fixture_is_unknown();
    test_dfpn_agrees_on_fixtures();
    test_dfpn_treats_cycle_as_disproof();
    test_small_budget_is_exhausted();
    test_proof_tree_is_recorded_and_parsed();
    test_broken_proof_text_is_rejected();
    test_fixed_set_agrees_with_dfpn();
    return 0;
}
