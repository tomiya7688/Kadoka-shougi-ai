#include "kadoka/attack.hpp"
#include "kadoka/finish_evaluator/finish_evaluator.hpp"
#include "kadoka/finish_evaluator/heuristic_finish_evaluator.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/position.hpp"
#include "kadoka/usi.hpp"

#include <algorithm>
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
using kadoka::finish_evaluator::HeuristicFinishEvaluator;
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

/* {"責務": "usi_move: USI表記の合法手を取り出す", "引数": {"position": "局面", "text": "USIの指し手"}, "戻り値": {"move": "一致した合法手"}, "副作用": "なし", "エラー": "合法手に無ければ std::runtime_error"} */
Move usi_move(const Position& position, const char* text) {
    const auto move = kadoka::shogi::move_from_usi(position, text);
    require(move.has_value(), std::string("合法手であること: ") + text);
    return *move;
}

/* {"責務": "gives_check: 指し手が王手かを返す", "引数": {"position": "局面", "move": "合法手"}, "戻り値": {"check": "王手ならtrue"}, "副作用": "なし", "エラー": "なし"} */
bool gives_check(const Position& position, const Move& move) {
    const Position next = position.after_move(move);
    return kadoka::shogi::is_in_check(next, next.side_to_move());
}

/* {"責務": "choose_heuristic: 局面依存の評価器で1手選ぶ", "引数": {"position": "局面", "evaluator": "評価器"}, "戻り値": {"move": "選んだ手"}, "副作用": "なし", "エラー": "手が無ければ std::runtime_error"} */
Move choose_heuristic(const Position& position,
                      const HeuristicFinishEvaluator& evaluator = HeuristicFinishEvaluator{}) {
    const std::vector<Move> legal = kadoka::shogi::generate_legal_moves(position);
    const auto chosen = choose_finish_move(evaluator, position, legal);
    require(chosen.has_value(), "手を選ぶこと");
    return *chosen;
}

/* {"責務": "score_of: 1手だけの寄せ評価を求める", "引数": {"position": "局面", "move": "合法手"}, "戻り値": {"score": "寄せ評価"}, "副作用": "なし", "エラー": "なし"} */
FinishScore score_of(const Position& position, const Move& move) {
    const std::vector<Move> one{move};
    return HeuristicFinishEvaluator{}.evaluate(position, one).front();
}

/* {"責務": "test_quiet_finish: 王手でない必至の手を証明済み勝ちとして選ぶ", "引数": {}, "戻り値": {}, "副作用": "なし", "エラー": "期待と違えば std::runtime_error"} */
void test_quiet_finish() {
    const Position position = Position::from_sfen("6k2/8G/7gg/9/9/9/9/9/2K6 b GS 1");
    const Move chosen = choose_heuristic(position);
    require(!gives_check(position, chosen), "非王手の寄せを選ぶこと");
    require(same_move(chosen, usi_move(position, "S*4c")), "必至の S*4c を選ぶこと");
    require(score_of(position, chosen).status == ProofStatus::ProvenWin, "非王手の必至は証明済み勝ちであること");
}

/* {"責務": "test_sacrifice: 取られる駒捨ての王手でも、勝ちが確定すれば選ぶ", "引数": {}, "戻り値": {}, "副作用": "なし", "エラー": "期待と違えば std::runtime_error"} */
void test_sacrifice() {
    const Position position = Position::from_sfen("2k6/3g5/1S1G5/2s6/9/9/9/9/4K4 b GN 1");
    const Move chosen = choose_heuristic(position);
    require(same_move(chosen, usi_move(position, "G*7b")), "駒捨ての G*7b を選ぶこと");
    require(gives_check(position, chosen), "駒捨ては王手であること");
    const std::vector<Move> replies = kadoka::shogi::generate_legal_moves(position.after_move(chosen));
    require(std::any_of(replies.begin(), replies.end(), [&chosen](const Move& reply) { return reply.to == chosen.to; }),
            "打った駒は取られること");
}

/* {"責務": "test_check_that_frees_king: 玉を逃がす王手より、逃げ道の少ない手を選ぶ", "引数": {}, "戻り値": {}, "副作用": "なし", "エラー": "期待と違えば std::runtime_error"} */
void test_check_that_frees_king() {
    const Position position = Position::from_sfen("9/4kS3/6G2/2s2n3/9/9/9/9/8K b GS 1");
    const Move bad_check = usi_move(position, "4b4a");
    require(gives_check(position, bad_check), "4b4a は王手であること");
    const Move chosen = choose_heuristic(position);
    require(!same_move(chosen, bad_check), "玉を逃がす王手は選ばないこと");
    using kadoka::finish_evaluator::compute_finish_features;
    require(compute_finish_features(position.after_move(chosen)).king_escapes <
                compute_finish_features(position.after_move(bad_check)).king_escapes,
            "選んだ手の逃げ道は、逃がす王手より少ないこと");
}

/* {"責務": "test_startpos_all_unknown: 初期局面は全候補が未証明で、評価値最大の手を決定的に選ぶ", "引数": {}, "戻り値": {}, "副作用": "なし", "エラー": "期待と違えば std::runtime_error"} */
void test_startpos_all_unknown() {
    const Position position = Position::startpos();
    const std::vector<Move> legal = kadoka::shogi::generate_legal_moves(position);
    const HeuristicFinishEvaluator evaluator;
    const std::vector<FinishScore> scores = evaluator.evaluate(position, legal);
    require(std::all_of(scores.begin(), scores.end(),
                        [](const FinishScore& s) { return s.status == ProofStatus::Unknown; }),
            "初期局面は全候補が未証明であること");
    const auto best = std::max_element(scores.begin(), scores.end(),
                                       [](const FinishScore& a, const FinishScore& b) { return a.score < b.score; });
    const Move expected = legal[static_cast<std::size_t>(best - scores.begin())];
    require(same_move(choose_heuristic(position), expected), "評価値最大（同点は先頭）の手を選ぶこと");

    /* 重みを全て0にすると全候補が同点になり、先頭の手を選ぶ。 */
    const HeuristicFinishEvaluator flat({0, 0, 0, 0, 0, 0}, nullptr, false);
    require(same_move(choose_heuristic(position, flat), legal.front()), "全同点は先頭の手を選ぶこと");
}

/* {"責務": "OneMoveProver: 指定の局面だけを証明済み勝ちにするテスト用の証明器", "フィールド": {"target_": "勝ちとする局面のSFEN"}} */
class OneMoveProver final : public kadoka::finish_evaluator::FinishProver {
  public:
    /* {"責務": "OneMoveProver: 勝ちとする局面を受け取る", "引数": {"target": "SFEN"}, "副作用": "なし", "エラー": "なし"} */
    explicit OneMoveProver(std::string target) : target_(std::move(target)) {}

    /* {"責務": "prove: 指定の局面なら ProvenWin を返す", "引数": {"after_move": "候補手の後の局面"}, "戻り値": {"status": "証明状態"}, "副作用": "なし", "エラー": "なし"} */
    [[nodiscard]] ProofStatus prove(const Position& after_move) const override {
        return after_move.to_sfen() == target_ ? ProofStatus::ProvenWin : ProofStatus::Unknown;
    }

  private:
    std::string target_;
};

/* {"責務": "test_prover_overrides_score: 接続した証明器の勝ちは、未証明の高得点より優先される", "引数": {}, "戻り値": {}, "副作用": "なし", "エラー": "期待と違えば std::runtime_error"} */
void test_prover_overrides_score() {
    const Position position = Position::startpos();
    const Move target = usi_move(position, "9i9h");
    const OneMoveProver prover(position.after_move(target).to_sfen());
    const HeuristicFinishEvaluator evaluator({}, &prover);
    require(same_move(choose_heuristic(position, evaluator), target), "証明器が勝ちとした手を選ぶこと");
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
        test_quiet_finish();
        test_sacrifice();
        test_check_that_frees_king();
        test_startpos_all_unknown();
        test_prover_overrides_score();
    } catch (const std::exception& error) {
        std::cerr << "finish_evaluator_test failed: " << error.what() << '\n';
        return 1;
    }
    return 0;
}
