#include "kadoka/finish_evaluator/finish_evaluator.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/position.hpp"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iostream>
#include <limits>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {

using kadoka::finish_evaluator::choose_finish_move;
using kadoka::finish_evaluator::FinishCandidate;
using kadoka::finish_evaluator::FinishEvaluator;
using kadoka::finish_evaluator::FinishScore;
using kadoka::finish_evaluator::order_finish_candidates;
using kadoka::finish_evaluator::ProofStatus;
using kadoka::finish_evaluator::select_finish_move;
using kadoka::shogi::Move;
using kadoka::shogi::Position;
using kadoka::shogi::Square;

/* {"責務": "require: Releaseでも回帰条件を評価し、失敗理由を報告する", "処理": ["1: 条件が偽なら例外を送出する"], "引数": {"condition": "期待条件", "message": "失敗理由"}, "戻り値": {}, "副作用": "なし", "エラー": "期待条件が偽なら std::runtime_error"} */
void require(const bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

/* {"責務": "make_move: 移動元と行先を指定した盤上の指し手を作る", "処理": ["1: 移動元と行先を設定する"], "引数": {"from_file": "移動元の筋", "from_rank": "移動元の段", "to_file": "行先の筋", "to_rank": "行先の段"}, "戻り値": {"move": "作った指し手"}, "副作用": "なし", "エラー": "なし"} */
Move make_move(const std::uint8_t from_file, const std::uint8_t from_rank, const std::uint8_t to_file,
               const std::uint8_t to_rank) {
    Move move{};
    move.from = Square{from_file, from_rank};
    move.to = Square{to_file, to_rank};
    return move;
}

/* {"責務": "same_move: 2つの指し手が同じ着手かを全フィールドで判定する", "処理": ["1: 移動元、行先、打つ駒、成りを比べる"], "引数": {"lhs": "比較する指し手", "rhs": "比較する指し手"}, "戻り値": {"same": "同じ着手ならtrue"}, "副作用": "なし", "エラー": "なし"} */
bool same_move(const Move& lhs, const Move& rhs) {
    return lhs.from == rhs.from && lhs.to == rhs.to && lhs.drop_piece == rhs.drop_piece && lhs.promote == rhs.promote;
}

/* {"責務": "FixedFinishEvaluator: 与えた評価をそのまま返すテスト用の寄せ評価器", "フィールド": {"scores_": "合法手と同じ順に返す評価"}} */
class FixedFinishEvaluator final : public FinishEvaluator {
  public:
    /* {"責務": "FixedFinishEvaluator: 返す評価を受け取る", "引数": {"scores": "合法手と同じ順の評価"}, "副作用": "なし", "エラー": "なし"} */
    explicit FixedFinishEvaluator(std::vector<FinishScore> scores) : scores_(std::move(scores)) {}

    /* {"責務": "name: テスト用の評価器名を返す", "戻り値": {"name": "fixed_test"}} */
    [[nodiscard]] std::string name() const override {
        return "fixed_test";
    }

    /* {"責務": "evaluate: 与えた評価を返す", "引数": {"position": "局面（使わない）", "legal_moves": "合法手（使わない）"}, "戻り値": {"scores": "与えた評価"}, "副作用": "なし", "エラー": "なし"} */
    [[nodiscard]] std::vector<FinishScore> evaluate(const Position& position,
                                                    std::span<const Move> legal_moves) const override {
        (void)position;
        (void)legal_moves;
        return scores_;
    }

  private:
    std::vector<FinishScore> scores_;
};

/* {"責務": "test_proven_win_precedes_high_unknown: 証明済み勝ちは、未証明の高得点より優先される", "処理": ["1: 未証明で高得点の候補と、証明済み勝ちで低得点の候補を並べる", "2: 証明済み勝ちが先頭になることを確かめる"], "引数": {}, "戻り値": {}, "副作用": "なし", "エラー": "期待と違えば std::runtime_error"} */
void test_proven_win_precedes_high_unknown() {
    const Move unknown_high = make_move(7, 7, 7, 6);
    const Move proven_low = make_move(2, 7, 2, 6);
    const std::vector<FinishCandidate> candidates = {
        {unknown_high, {ProofStatus::Unknown, 1000.0}},
        {proven_low, {ProofStatus::ProvenWin, -5.0}},
    };
    const auto selected = select_finish_move(candidates);
    require(selected.has_value() && same_move(*selected, proven_low), "証明済み勝ちが未証明の高得点より優先されること");
}

/* {"責務": "test_proven_loss_ranks_last: 否定された候補は、未証明より下位になる", "処理": ["1: 否定された候補を高得点で置き、未証明の低得点の候補と並べる", "2: 未証明が先頭になることを確かめる"], "引数": {}, "戻り値": {}, "副作用": "なし", "エラー": "期待と違えば std::runtime_error"} */
void test_proven_loss_ranks_last() {
    const Move lost = make_move(1, 1, 1, 2);
    const Move unknown = make_move(9, 9, 9, 8);
    const std::vector<FinishCandidate> candidates = {
        {lost, {ProofStatus::ProvenLoss, 500.0}},
        {unknown, {ProofStatus::Unknown, -500.0}},
    };
    const std::vector<std::size_t> order = order_finish_candidates(candidates);
    require(order.size() == 2 && order[0] == 1 && order[1] == 0, "否定された候補は未証明より下位になること");
}

/* {"責務": "test_tie_keeps_earlier_index: 同点（同じ証明状態と評価値）は、並び順の小さい方を選ぶ", "処理": ["1: 同じ評価の2候補を並べる", "2: 先の候補が選ばれることを確かめる"], "引数": {}, "戻り値": {}, "副作用": "なし", "エラー": "期待と違えば std::runtime_error"} */
void test_tie_keeps_earlier_index() {
    const Move first = make_move(3, 3, 3, 4);
    const Move second = make_move(4, 3, 4, 4);
    const std::vector<FinishCandidate> candidates = {
        {first, {ProofStatus::Unknown, 2.0}},
        {second, {ProofStatus::Unknown, 2.0}},
    };
    const auto selected = select_finish_move(candidates);
    require(selected.has_value() && same_move(*selected, first), "同点は並び順の小さい方を選ぶこと");
}

/* {"責務": "test_all_unknown_picks_highest_score: 全候補が未証明なら、評価値の最大の候補を選ぶ", "処理": ["1: 未証明だけの候補を並べる", "2: 評価値の最大の候補が選ばれることを確かめる"], "引数": {}, "戻り値": {}, "副作用": "なし", "エラー": "期待と違えば std::runtime_error"} */
void test_all_unknown_picks_highest_score() {
    const Move low = make_move(5, 5, 5, 4);
    const Move high = make_move(6, 5, 6, 4);
    const Move middle = make_move(7, 5, 7, 4);
    const std::vector<FinishCandidate> candidates = {
        {low, {ProofStatus::Unknown, 1.0}},
        {high, {ProofStatus::Unknown, 3.0}},
        {middle, {ProofStatus::Unknown, 2.0}},
    };
    const auto selected = select_finish_move(candidates);
    require(selected.has_value() && same_move(*selected, high), "全候補が未証明なら評価値の最大を選ぶこと");
}

/* {"責務": "test_proven_wins_compare_by_score: 証明済み勝ちが複数なら、評価値の大きい方を選ぶ", "処理": ["1: 証明済み勝ちを2つ並べる", "2: 評価値の大きい方が先頭になることを確かめる"], "引数": {}, "戻り値": {}, "副作用": "なし", "エラー": "期待と違えば std::runtime_error"} */
void test_proven_wins_compare_by_score() {
    const Move slow = make_move(8, 8, 8, 7);
    const Move fast = make_move(8, 9, 8, 8);
    const std::vector<FinishCandidate> candidates = {
        {slow, {ProofStatus::ProvenWin, 1.0}},
        {fast, {ProofStatus::ProvenWin, 4.0}},
    };
    const auto selected = select_finish_move(candidates);
    require(selected.has_value() && same_move(*selected, fast), "証明済み勝ちは評価値の大きい方を選ぶこと");
}

/* {"責務": "test_order_is_permutation: 優先順は候補の添字の順列で、欠落も重複も無い", "処理": ["1: 様々な状態の候補を並べる", "2: 添字が1回ずつ現れることを確かめる"], "引数": {}, "戻り値": {}, "副作用": "なし", "エラー": "期待と違えば std::runtime_error"} */
void test_order_is_permutation() {
    const std::vector<FinishCandidate> candidates = {
        {make_move(1, 1, 1, 2), {ProofStatus::ProvenLoss, 9.0}},
        {make_move(2, 2, 2, 3), {ProofStatus::Unknown, 0.0}},
        {make_move(3, 3, 3, 4), {ProofStatus::ProvenWin, 0.0}},
        {make_move(4, 4, 4, 5), {ProofStatus::Unknown, 0.0}},
    };
    const std::vector<std::size_t> order = order_finish_candidates(candidates);
    require(order.size() == candidates.size(), "優先順の件数は候補と同じであること");
    std::vector<bool> seen(candidates.size(), false);
    for (const std::size_t index : order) {
        require(index < candidates.size() && !seen[index], "優先順は添字の順列であること");
        seen[index] = true;
    }
    /* 証明済み勝ち、同点の未証明（並び順が早い方）、否定の順になる。 */
    require(order[0] == 2 && order[1] == 1 && order[2] == 3 && order[3] == 0, "優先順の並びが規則どおりであること");
}

/* {"責務": "test_empty_returns_nullopt: 候補が空なら手を返さない", "処理": ["1: 空の候補で選ぶ", "2: nullopt を確かめる"], "引数": {}, "戻り値": {}, "副作用": "なし", "エラー": "期待と違えば std::runtime_error"} */
void test_empty_returns_nullopt() {
    const std::vector<FinishCandidate> empty;
    require(!select_finish_move(empty).has_value(), "候補が空なら nullopt であること");
    require(order_finish_candidates(empty).empty(), "候補が空なら優先順も空であること");
}

/* {"責務": "test_non_finite_rejected: NaN と無限大の評価値は拒否する", "処理": ["1: NaN と無限大を含む候補を並べる", "2: invalid_argument が送出されることを確かめる"], "引数": {}, "戻り値": {}, "副作用": "なし", "エラー": "期待と違えば std::runtime_error"} */
void test_non_finite_rejected() {
    const double bad_values[] = {std::numeric_limits<double>::quiet_NaN(), std::numeric_limits<double>::infinity()};
    for (const double bad : bad_values) {
        const std::vector<FinishCandidate> candidates = {
            {make_move(1, 1, 1, 2), {ProofStatus::Unknown, 0.0}},
            {make_move(2, 2, 2, 3), {ProofStatus::ProvenWin, bad}},
        };
        bool thrown = false;
        try {
            (void)select_finish_move(candidates);
        } catch (const std::invalid_argument&) {
            thrown = true;
        }
        require(thrown, "非有限の評価値は invalid_argument で拒否すること");
    }
}

/* {"責務": "test_startpos_with_fixed_evaluator: 初期局面の合法手で、評価器が決めた手を選ぶ", "処理": ["1: 初期局面の合法手を生成する", "2: 最後の手だけ証明済み勝ちとする評価器を作る", "3: choose_finish_move が最後の手を選ぶことを確かめる", "4: 合法手が無い局面では nullopt になることを確かめる"], "引数": {}, "戻り値": {}, "副作用": "なし", "エラー": "期待と違えば std::runtime_error"} */
void test_startpos_with_fixed_evaluator() {
    const Position position = Position::startpos();
    const std::vector<Move> legal = kadoka::shogi::generate_legal_moves(position);
    require(!legal.empty(), "初期局面には合法手があること");

    std::vector<FinishScore> scores(legal.size(), FinishScore{ProofStatus::Unknown, 0.0});
    scores.back() = FinishScore{ProofStatus::ProvenWin, -1.0};
    const FixedFinishEvaluator evaluator(scores);
    require(evaluator.name() == "fixed_test", "評価器の名前が設定どおりであること");

    const auto chosen = choose_finish_move(evaluator, position, legal);
    require(chosen.has_value() && same_move(*chosen, legal.back()), "証明済み勝ちの手を選ぶこと");

    const std::vector<Move> none;
    require(!choose_finish_move(evaluator, position, none).has_value(), "合法手が無ければ nullopt であること");
}

/* {"責務": "test_choose_rejects_size_mismatch: 評価の件数が合法手と違えば拒否する", "処理": ["1: 合法手より少ない評価を返す評価器を作る", "2: invalid_argument が送出されることを確かめる"], "引数": {}, "戻り値": {}, "副作用": "なし", "エラー": "期待と違えば std::runtime_error"} */
void test_choose_rejects_size_mismatch() {
    const Position position = Position::startpos();
    const std::vector<Move> legal = kadoka::shogi::generate_legal_moves(position);
    const FixedFinishEvaluator evaluator(std::vector<FinishScore>(legal.size() - 1));
    bool thrown = false;
    try {
        (void)choose_finish_move(evaluator, position, legal);
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    require(thrown, "評価の件数が違えば invalid_argument で拒否すること");
}

} /* namespace */

int main() {
    try {
        test_proven_win_precedes_high_unknown();
        test_proven_loss_ranks_last();
        test_tie_keeps_earlier_index();
        test_all_unknown_picks_highest_score();
        test_proven_wins_compare_by_score();
        test_order_is_permutation();
        test_empty_returns_nullopt();
        test_non_finite_rejected();
        test_startpos_with_fixed_evaluator();
        test_choose_rejects_size_mismatch();
    } catch (const std::exception& error) {
        std::cerr << "finish_evaluator_test failed: " << error.what() << '\n';
        return 1;
    }
    return 0;
}
