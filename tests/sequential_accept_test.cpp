#include "kadoka/movegen.hpp"
#include "kadoka/sequential_accept/sequential_accept_selector.hpp"

#include <algorithm>
#include <cstddef>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using kadoka::alpha_beta::Evaluator;
using kadoka::alpha_beta::KingSafetyEvaluator;
using kadoka::sequential_accept::OrderMethod;
using kadoka::sequential_accept::SequentialAcceptOptions;
using kadoka::sequential_accept::SequentialAcceptResult;
using kadoka::sequential_accept::SequentialAcceptSelector;
using kadoka::sequential_accept::StopReason;
using kadoka::shogi::Move;
using kadoka::shogi::Position;

/* {"責務": "require: Releaseでも回帰条件を評価し、失敗理由を報告する", "処理": ["1: 条件が偽なら例外を送出する"], "引数": {"condition": "期待条件", "message": "失敗理由"}, "戻り値": {}, "副作用": "なし", "エラー": "期待条件が偽ならruntime_error"} */
void require(const bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

/* {"責務": "same_move: 2つの指し手が同じかを判定する", "処理": ["1: 移動元・移動先・打つ駒・成りを比べる"], "引数": {"a": "比較する手", "b": "比較する手"}, "戻り値": {"same": "同じ手ならtrue"}, "副作用": "なし", "エラー": "なし"} */
bool same_move(const Move& a, const Move& b) {
    return a.from == b.from && a.to == b.to && a.drop_piece == b.drop_piece && a.promote == b.promote;
}

/* {"責務": "ConstantEvaluator: どの局面でも同じ値を返す試験用の評価関数", "フィールド": {"value_": "返す値（手番側の視点）"}} */
class ConstantEvaluator final : public Evaluator {
  public:
    /* {"責務": "ConstantEvaluator: 返す値を指定して作る", "引数": {"value": "返す値"}, "戻り値": {"evaluator": "作った評価関数"}, "副作用": "なし", "エラー": "なし"} */
    explicit ConstantEvaluator(int value) : value_(value) {}

    /* {"責務": "evaluate: 指定された定数を返す", "引数": {"position": "局面（使わない）"}, "戻り値": {"score": "指定された値"}, "副作用": "なし", "エラー": "なし"} */
    [[nodiscard]] int evaluate(const Position&) const override {
        return value_;
    }

  private:
    int value_;
};

const char kStartSfen[] = "lnsgkgsnl/1r5b1/ppppppppp/9/9/9/PPPPPPPPP/1B5R1/LNSGKGSNL b - 1";
const char kKingsSfen[] = "k8/9/9/9/9/9/9/9/K8 b - 1";

/* {"責務": "test_canonical_order_is_deterministic: 正準順が同じ局面で同じ順になり、正準キーの昇順になることを確かめる", "処理": ["1: 初期局面の合法手を2回、正準順に並べる", "2: 2回の順が一致することを確かめる", "3: 隣り合う手の正準キーが昇順であることを確かめる"], "引数": {}, "戻り値": {}, "副作用": "なし", "エラー": "不一致ならruntime_error"} */
void test_canonical_order_is_deterministic() {
    const Position position = Position::from_sfen(kStartSfen);
    const auto first = kadoka::sequential_accept::order_moves(kadoka::shogi::generate_legal_moves(position),
                                                              OrderMethod::Canonical, 0);
    const auto second = kadoka::sequential_accept::order_moves(kadoka::shogi::generate_legal_moves(position),
                                                               OrderMethod::Canonical, 99);
    require(first.size() == second.size(), "canonical order size mismatch");
    for (std::size_t i = 0; i < first.size(); ++i)
        require(same_move(first[i], second[i]), "canonical order must not depend on seed");
    for (std::size_t i = 1; i < first.size(); ++i)
        require(kadoka::sequential_accept::canonical_key(first[i - 1]) <=
                    kadoka::sequential_accept::canonical_key(first[i]),
                "canonical order must be sorted by canonical key");
}

/* {"責務": "test_reverse_and_shuffled_are_permutations: 逆順とseed付き順が合法手の並べ替えで、seedが同じなら同じ順になることを確かめる", "処理": ["1: 逆順は正準順の逆になることを確かめる", "2: seed付き順は同じseedで一致し、元の集合と一致することを確かめる"], "引数": {}, "戻り値": {}, "副作用": "なし", "エラー": "不一致ならruntime_error"} */
void test_reverse_and_shuffled_are_permutations() {
    const Position position = Position::from_sfen(kStartSfen);
    const auto legal = kadoka::shogi::generate_legal_moves(position);
    const auto canonical = kadoka::sequential_accept::order_moves(legal, OrderMethod::Canonical, 0);
    const auto reverse = kadoka::sequential_accept::order_moves(legal, OrderMethod::Reverse, 0);
    require(reverse.size() == canonical.size(), "reverse size mismatch");
    for (std::size_t i = 0; i < canonical.size(); ++i)
        require(same_move(reverse[i], canonical[canonical.size() - 1 - i]), "reverse must be reversed canonical");

    const auto a = kadoka::sequential_accept::order_moves(legal, OrderMethod::Shuffled, 7);
    const auto b = kadoka::sequential_accept::order_moves(legal, OrderMethod::Shuffled, 7);
    require(a.size() == legal.size(), "shuffled must keep all moves");
    for (std::size_t i = 0; i < a.size(); ++i)
        require(same_move(a[i], b[i]), "same seed must give the same shuffled order");
    for (const Move& move : legal) {
        const bool found = std::any_of(a.begin(), a.end(), [&](const Move& m) { return same_move(m, move); });
        require(found, "shuffled order must contain every legal move");
    }
}

/* {"責務": "test_first_yes_stops_immediately: YESが最初の質問で出たら、後続の候補を評価せずに止まることを確かめる", "処理": ["1: 評価値0の評価関数で選ぶ（根の視点で0は下限0以上なので最初の候補がYES）", "2: 質問が1つだけで、理由がaccepted、fallbackでないことを確かめる", "3: 指した手が正準順の先頭であることを確かめる"], "引数": {}, "戻り値": {}, "副作用": "なし", "エラー": "不一致ならruntime_error"} */
void test_first_yes_stops_immediately() {
    const ConstantEvaluator evaluator(0);
    const SequentialAcceptSelector selector(evaluator);
    const Position position = Position::from_sfen(kStartSfen);
    const SequentialAcceptResult result = selector.select(position, kadoka::sequential_accept::pure_options());
    require(result.reason == StopReason::Accepted, "first candidate must be accepted");
    require(result.questions.size() == 1, "must stop after the first YES");
    require(!result.fallback && result.laps == 1, "first YES must not be fallback and must be lap 1");
    require(result.move && same_move(*result.move, result.order.front()), "must play the first candidate");
}

/* {"責務": "test_all_no_wraps_to_first_candidate_and_caps: 全候補がNOなら先頭へ戻り、周回の上限でfallbackすることを確かめる", "処理": ["1: 根の視点で常に-1の評価関数で、max_laps=2 で選ぶ", "2: 質問数は 周回数 x 候補数 になり、2周目の先頭の候補の周回数が2であることを確かめる", "3: 理由が LapCapFallback で、fallback が真、指した手が正準順の先頭であることを確かめる"], "引数": {}, "戻り値": {}, "副作用": "なし", "エラー": "不一致ならruntime_error"} */
void test_all_no_wraps_to_first_candidate_and_caps() {
    const ConstantEvaluator evaluator(1); // 根の視点で -1 なので、下限0では全候補がNO
    const SequentialAcceptSelector selector(evaluator);
    const Position position = Position::from_sfen(kKingsSfen);
    SequentialAcceptOptions options = kadoka::sequential_accept::pure_options();
    options.max_laps = 2;
    const SequentialAcceptResult result = selector.select(position, options);
    const std::size_t legal = result.order.size();
    require(legal > 0, "kings position must have legal moves");
    require(result.questions.size() == 2 * legal, "questions must be laps times legal moves");
    require(result.questions[legal].lap == 2, "the second lap must start after all NO");
    require(same_move(result.questions[legal].move, result.order.front()), "lap 2 must start at the first candidate");
    require(result.reason == StopReason::LapCapFallback, "lap cap must stop with fallback");
    require(result.fallback && result.laps == 2, "fallback must be marked and laps must be max_laps");
    require(result.move && same_move(*result.move, result.order.front()),
            "fallback must play the canonical first move");
}

/* {"責務": "test_lap_relaxation_accepts_in_second_lap: 2周目で下限を下げると、1周目で拒否した手をYESにできることを確かめる", "処理": ["1: 根の視点で-1の評価関数、下限0、周ごとの緩和2で選ぶ", "2: 1周目は全てNO、2周目の最初の候補でYESになる", "3: 質問数は候補数+1、理由はaccepted、周回は2"], "引数": {}, "戻り値": {}, "副作用": "なし", "エラー": "不一致ならruntime_error"} */
void test_lap_relaxation_accepts_in_second_lap() {
    const ConstantEvaluator evaluator(1);
    const SequentialAcceptSelector selector(evaluator);
    const Position position = Position::from_sfen(kKingsSfen);
    SequentialAcceptOptions options = kadoka::sequential_accept::pure_options();
    options.accept_threshold = 0;
    options.lap_relaxation = 2;
    const SequentialAcceptResult result = selector.select(position, options);
    require(result.reason == StopReason::Accepted, "second lap must accept after relaxation");
    require(result.questions.size() == result.order.size() + 1, "must stop at the first YES of lap 2");
    require(result.laps == 2 && result.questions.back().accepted, "accepted record must be in lap 2");
}

/* {"責務": "test_question_cap_and_budget_fallback: 質問数の上限と探索予算で、YESが無くても決まった回数で止まることを確かめる", "処理": ["1: max_questions=3 で選び、質問が3つで QuestionCapFallback になることを確かめる", "2: node_budget=1 で選び、1問後に BudgetFallback になることを確かめる"], "引数": {}, "戻り値": {}, "副作用": "なし", "エラー": "不一致ならruntime_error"} */
void test_question_cap_and_budget_fallback() {
    const ConstantEvaluator evaluator(1);
    const SequentialAcceptSelector selector(evaluator);
    const Position position = Position::from_sfen(kKingsSfen);
    SequentialAcceptOptions options = kadoka::sequential_accept::pure_options();
    options.max_questions = 3;
    const SequentialAcceptResult capped = selector.select(position, options);
    require(capped.questions.size() == 3 && capped.reason == StopReason::QuestionCapFallback,
            "question cap must stop after 3 questions");

    options = kadoka::sequential_accept::pure_options();
    options.node_budget = 1;
    const SequentialAcceptResult budget = selector.select(position, options);
    require(budget.questions.size() == 1 && budget.reason == StopReason::BudgetFallback,
            "budget must stop after the first question");
    require(budget.fallback && budget.move.has_value(), "budget fallback must still play a legal move");
}

/* {"責務": "test_real_evaluator_stops_at_first_yes: 実際の評価関数で、最後の質問だけがYESで、それより前は全てNOであることを確かめる", "処理": ["1: 初期局面を KingSafetyEvaluator で選ぶ", "2: 理由がAccepted以外なら fallback、Acceptedなら最後の質問だけYES", "3: 指した手が合法手の1つであることを確かめる"], "引数": {}, "戻り値": {}, "副作用": "なし", "エラー": "不一致ならruntime_error"} */
void test_real_evaluator_stops_at_first_yes() {
    const KingSafetyEvaluator evaluator;
    const SequentialAcceptSelector selector(evaluator);
    const Position position = Position::from_sfen(kStartSfen);
    const SequentialAcceptResult result = selector.select(position, kadoka::sequential_accept::pure_options());
    require(result.move.has_value(), "a move must be chosen");
    const auto legal = kadoka::shogi::generate_legal_moves(position);
    const bool is_legal =
        std::any_of(legal.begin(), legal.end(), [&](const Move& m) { return same_move(m, *result.move); });
    require(is_legal, "chosen move must be legal");
    for (std::size_t i = 0; i + 1 < result.questions.size(); ++i)
        require(!result.questions[i].accepted, "questions before the last must be NO");
    if (result.reason == StopReason::Accepted)
        require(result.questions.back().accepted, "accepted reason must end with a YES record");
}

/* {"責務": "test_order_sensitivity_records_each_order: 3つの候補順で選んだ結果が、それぞれの順の先頭を指すことを確かめる", "処理": ["1: 根の視点0の評価関数で compare_orders を呼ぶ", "2: 正準順と逆順の指した手が、それぞれの順の先頭になることを確かめる", "3: 3つとも質問が1つで止まることを確かめる"], "引数": {}, "戻り値": {}, "副作用": "なし", "エラー": "不一致ならruntime_error"} */
void test_order_sensitivity_records_each_order() {
    const ConstantEvaluator evaluator(0);
    const SequentialAcceptSelector selector(evaluator);
    const Position position = Position::from_sfen(kStartSfen);
    const auto comparison = selector.compare_orders(position, kadoka::sequential_accept::pure_options());
    require(comparison.canonical.questions.size() == 1 && comparison.reverse.questions.size() == 1 &&
                comparison.shuffled.questions.size() == 1,
            "each order must stop at its first YES");
    require(same_move(*comparison.canonical.move, comparison.canonical.order.front()), "canonical must play its head");
    require(same_move(*comparison.reverse.move, comparison.reverse.order.front()), "reverse must play its head");
    require(!comparison.same_move || comparison.canonical.move.has_value(), "same_move flag must be consistent");
}

/* {"責務": "test_invalid_options_throw: 範囲外の設定はinvalid_argumentで拒否することを確かめる", "処理": ["1: child_depth=0、max_questions=0、lap_relaxation=-1 をそれぞれ与える", "2: いずれも例外になることを確かめる"], "引数": {}, "戻り値": {}, "副作用": "なし", "エラー": "例外にならなければruntime_error"} */
void test_invalid_options_throw() {
    const ConstantEvaluator evaluator(0);
    const SequentialAcceptSelector selector(evaluator);
    const Position position = Position::from_sfen(kStartSfen);
    const auto expect_throw = [&](SequentialAcceptOptions options, const std::string& name) {
        bool thrown = false;
        try {
            (void)selector.select(position, options);
        } catch (const std::invalid_argument&) {
            thrown = true;
        }
        require(thrown, name + " must be rejected");
    };
    SequentialAcceptOptions bad = kadoka::sequential_accept::pure_options();
    bad.child_depth = 0;
    expect_throw(bad, "child_depth");
    bad = kadoka::sequential_accept::pure_options();
    bad.max_questions = 0;
    expect_throw(bad, "max_questions");
    bad = kadoka::sequential_accept::pure_options();
    bad.lap_relaxation = -1;
    expect_throw(bad, "lap_relaxation");
}

/* {"責務": "test_trace_json_has_fallback_flag: 記録のJSONに停止理由とfallbackの有無が出ることを確かめる", "処理": ["1: 全NOでfallbackになる選択の記録をJSONにする", "2: reason と fallback が含まれることを確かめる"], "引数": {}, "戻り値": {}, "副作用": "なし", "エラー": "含まれなければruntime_error"} */
void test_trace_json_has_fallback_flag() {
    const ConstantEvaluator evaluator(1);
    const SequentialAcceptSelector selector(evaluator);
    const Position position = Position::from_sfen(kKingsSfen);
    SequentialAcceptOptions options = kadoka::sequential_accept::pure_options();
    options.max_laps = 1;
    const std::string json = kadoka::sequential_accept::trace_to_json(selector.select(position, options));
    require(json.find("\"reason\":\"lap_cap_fallback\"") != std::string::npos, "json must carry the stop reason");
    require(json.find("\"fallback\":true") != std::string::npos, "json must carry the fallback flag");
}

} // namespace

int main() {
    try {
        test_canonical_order_is_deterministic();
        test_reverse_and_shuffled_are_permutations();
        test_first_yes_stops_immediately();
        test_all_no_wraps_to_first_candidate_and_caps();
        test_lap_relaxation_accepts_in_second_lap();
        test_question_cap_and_budget_fallback();
        test_real_evaluator_stops_at_first_yes();
        test_order_sensitivity_records_each_order();
        test_invalid_options_throw();
        test_trace_json_has_fallback_flag();
    } catch (const std::exception& error) {
        std::cerr << "sequential_accept_test failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "sequential_accept_test passed\n";
    return 0;
}
