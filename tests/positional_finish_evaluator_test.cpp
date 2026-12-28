#include "kadoka/attack.hpp"
#include "kadoka/finish_evaluator/positional_finish_evaluator.hpp"
#include "kadoka/movegen.hpp"

#include <cstdint>
#include <iostream>
#include <limits>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace {

using namespace kadoka::finish_evaluator;
using kadoka::shogi::generate_legal_moves;
using kadoka::shogi::is_in_check;
using kadoka::shogi::PieceType;
using kadoka::shogi::Square;

/* {"責務": "require: Releaseでも回帰条件を評価し、失敗理由を報告する", "引数": {"condition": "期待条件", "message": "失敗理由"}, "戻り値": {}, "副作用": "なし", "エラー": "条件が偽なら std::runtime_error"} */
void require(const bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

/* {"責務": "choose: SFEN の局面で既定の評価器が選ぶ手を返す", "引数": {"sfen": "局面", "proof": "証明探索（nullptr は未接続）"}, "戻り値": {"move": "選んだ手"}, "副作用": "なし", "エラー": "手が無ければ std::runtime_error"} */
Move choose(const std::string_view sfen, const ProofProvider* proof = nullptr) {
    const Position position = Position::from_sfen(sfen);
    const PositionalFinishEvaluator evaluator({}, proof);
    const std::vector<Move> legal = generate_legal_moves(position);
    const std::optional<Move> move = choose_finish_move(evaluator, position, legal);
    require(move.has_value(), "合法手があれば手を返すこと");
    return *move;
}

/* {"責務": "gives_check: 手を指すと王手になるかを返す", "引数": {"sfen": "局面", "move": "合法手"}, "戻り値": {"check": "王手なら true"}, "副作用": "なし", "エラー": "適用できなければ例外"} */
bool gives_check(const std::string_view sfen, const Move& move) {
    const Position next = Position::from_sfen(sfen).after_move(move);
    return is_in_check(next, next.side_to_move());
}

/* {"責務": "test_immediate_mate_is_proven: 1手詰めを証明済み勝ちとして選ぶ", "処理": ["1: 頭金の局面で金打ちを選ぶことを確かめる"], "引数": {}, "戻り値": {}, "副作用": "なし", "エラー": "期待と違えば std::runtime_error"} */
void test_immediate_mate_is_proven() {
    const Move move = choose("4k4/9/4P4/9/9/9/9/9/4K4 b 2G 1");
    require(move.is_drop() && move.drop_piece == PieceType::Gold && move.to == Square{5, 2}, "頭金を選ぶこと");
}

/* {"責務": "test_check_that_releases_king_is_avoided: 玉を広い方へ逃がす王手より、非王手の寄せを選ぶ", "処理": ["1: 飛車の王手で玉が逃げる局面で、王手の方が評価が低いことを確かめる", "2: 選ぶ手が王手でないことを確かめる"], "引数": {}, "戻り値": {}, "副作用": "なし", "エラー": "期待と違えば std::runtime_error"} */
void test_check_that_releases_king_is_avoided() {
    constexpr std::string_view sfen = "4k4/9/9/9/9/9/9/9/4K3R b - 1";
    const Position position = Position::from_sfen(sfen);
    const Move check{Square{1, 9}, Square{1, 1}};
    const Move quiet{Square{1, 9}, Square{1, 2}};
    const FinishFeatures released = compute_finish_features(position, check);
    const FinishFeatures sealed = compute_finish_features(position, quiet);
    require(released.gives_check && !sealed.gives_check, "比較する手は王手と非王手であること");
    require(released.escape_room > sealed.escape_room, "王手で逃げた先が広くなること");
    require(score_finish_features(released, {}) < score_finish_features(sealed, {}), "逃がす王手を低く評価すること");
    require(!gives_check(sfen, choose(sfen)), "非王手の寄せを選ぶこと");
}

/* {"責務": "test_sacrifice_is_chosen: 取られる駒打ちでも、玉を縛れば選ぶ（駒得を評価しない）", "処理": ["1: 金を捨てる王手が選ばれ、その駒を取る応手があることを確かめる"], "引数": {}, "戻り値": {}, "副作用": "なし", "エラー": "期待と違えば std::runtime_error"} */
void test_sacrifice_is_chosen() {
    constexpr std::string_view sfen = "3gkg3/9/4P4/9/9/9/9/9/4K4 b GS 1";
    const Move move = choose(sfen);
    require(move.is_drop() && move.drop_piece == PieceType::Gold && move.to == Square{5, 2}, "金捨てを選ぶこと");
    bool capturable = false;
    for (const Move& reply : generate_legal_moves(Position::from_sfen(sfen).after_move(move)))
        capturable = capturable || reply.to == move.to;
    require(capturable, "打った金は取られる（駒捨てである）こと");
}

/* {"責務": "test_startpos_all_unknown: 初期局面は全候補が未証明で、同じ合法手を決定的に選ぶ", "引数": {}, "戻り値": {}, "副作用": "なし", "エラー": "期待と違えば std::runtime_error"} */
void test_startpos_all_unknown() {
    const Position position = Position::startpos();
    const std::vector<Move> legal = generate_legal_moves(position);
    const PositionalFinishEvaluator evaluator;
    for (const FinishScore& score : evaluator.evaluate(position, legal))
        require(score.status == ProofStatus::Unknown, "初期局面は全て未証明であること");
    const auto first = choose_finish_move(evaluator, position, legal);
    const auto second = choose_finish_move(evaluator, position, legal);
    require(first && second && first->from == second->from && first->to == second->to, "同じ手を選ぶこと");
}

/* {"責務": "test_mated_in_one_is_proven_loss: 指した後に1手で詰まされる手は否定にする", "処理": ["1: 玉を動かさない手が ProvenLoss になることを確かめる", "2: 選ぶ手は ProvenLoss でないことを確かめる"], "引数": {}, "戻り値": {}, "副作用": "なし", "エラー": "期待と違えば std::runtime_error"} */
void test_mated_in_one_is_proven_loss() {
    constexpr std::string_view sfen = "4k4/9/9/9/9/9/P3p4/9/4K4 b g 1";
    const Position position = Position::from_sfen(sfen);
    const PositionalFinishEvaluator evaluator;
    const std::vector<Move> idle = {Move{Square{9, 7}, Square{9, 6}}};
    require(evaluator.evaluate(position, idle).front().status == ProofStatus::ProvenLoss, "頭金を許す手は否定");
    const std::vector<Move> chosen = {choose(sfen)};
    require(evaluator.evaluate(position, chosen).front().status == ProofStatus::Unknown, "詰まされない手を選ぶこと");
}

/* {"責務": "SquareProof: 指定マスの歩がある局面だけを証明済み勝ちとする試験用の証明探索", "フィールド": {"なし": "状態を持たない"}} */
class SquareProof final : public ProofProvider {
  public:
    /* {"責務": "prove: 9六に駒があれば ProvenWin を返す", "引数": {"after_move": "指した後の局面"}, "戻り値": {"status": "証明状態"}, "副作用": "なし", "エラー": "なし"} */
    [[nodiscard]] ProofStatus prove(const Position& after_move) const override {
        return after_move.at(Square{9, 6}).empty() ? ProofStatus::Unknown : ProofStatus::ProvenWin;
    }
};

/* {"責務": "test_connected_proof_precedes_score: 接続した証明探索の勝ちは、未証明の高得点より優先する", "引数": {}, "戻り値": {}, "副作用": "なし", "エラー": "期待と違えば std::runtime_error"} */
void test_connected_proof_precedes_score() {
    const SquareProof proof;
    const Move move = choose("4k4/9/9/9/9/9/P8/9/4K3R b - 1", &proof);
    require(move.to == Square{9, 6}, "証明済み勝ちの手を選ぶこと");
}

/* {"責務": "test_non_finite_weight_rejected: 非有限の重みは拒否する", "引数": {}, "戻り値": {}, "副作用": "なし", "エラー": "期待と違えば std::runtime_error"} */
void test_non_finite_weight_rejected() {
    FinishWeights weights;
    weights.replies = std::numeric_limits<double>::infinity();
    bool thrown = false;
    try {
        const PositionalFinishEvaluator evaluator(weights);
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    require(thrown, "非有限の重みは invalid_argument で拒否すること");
}

} /* namespace */

int main() {
    try {
        test_immediate_mate_is_proven();
        test_check_that_releases_king_is_avoided();
        test_sacrifice_is_chosen();
        test_startpos_all_unknown();
        test_mated_in_one_is_proven_loss();
        test_connected_proof_precedes_score();
        test_non_finite_weight_rejected();
    } catch (const std::exception& error) {
        std::cerr << "positional_finish_evaluator_test failed: " << error.what() << '\n';
        return 1;
    }
    return 0;
}
