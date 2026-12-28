#include "kadoka/movegen.hpp"
#include "kadoka/sequential_accept/sequential_accept_learning.hpp"
#include "kadoka/sequential_accept/sequential_accept_selector.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <iostream>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using kadoka::alpha_beta::Evaluator;
using kadoka::alpha_beta::KingSafetyEvaluator;
using kadoka::sequential_accept::GameEnd;
using kadoka::sequential_accept::GameRecord;
using kadoka::sequential_accept::GateReason;
using kadoka::sequential_accept::LearnedSettings;
using kadoka::sequential_accept::OrderMethod;
using kadoka::sequential_accept::SequentialAcceptOptions;
using kadoka::sequential_accept::SequentialAcceptResult;
using kadoka::sequential_accept::SequentialAcceptSelector;
using kadoka::sequential_accept::StopReason;
using kadoka::sequential_accept::TrainingOptions;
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

/* {"責務": "test_reuse_with_external_evaluator_and_custom_options: 純粋版の既定値を使わず、外部の評価関数と呼び出し側の設定だけで選択器を再利用できること（#322 の再利用境界）を確かめる", "処理": ["1: 下限5の設定（逆順、seed付き、深さ1、周回2）を呼び出し側で作る", "2: 根の視点で評価値3の外部の評価関数で選ぶ（全候補がNO）", "3: 理由が LapCapFallback、周回が2、質問数が 周回 x 候補数 になることを確かめる", "4: fallback の手は候補順によらず正準順の先頭で、候補順は逆順のままであることを確かめる"], "引数": {}, "戻り値": {}, "副作用": "なし", "エラー": "不一致ならruntime_error"} */
void test_reuse_with_external_evaluator_and_custom_options() {
    const ConstantEvaluator evaluator(3); // 下限5より低いので、全候補がNO
    const SequentialAcceptSelector selector(evaluator);
    const Position position = Position::from_sfen(kKingsSfen);
    SequentialAcceptOptions options;
    options.child_depth = 1;
    options.node_limit = 1000;
    options.accept_threshold = 5;
    options.max_laps = 2;
    options.order = OrderMethod::Reverse;
    options.seed = 7;
    const SequentialAcceptResult result = selector.select(position, options);
    const std::size_t legal = result.order.size();
    require(legal > 0, "kings position must have legal moves");
    require(result.reason == StopReason::LapCapFallback, "all NO must stop with lap cap fallback");
    require(result.laps == 2 && result.fallback, "fallback must be marked and laps must be max_laps");
    require(result.questions.size() == 2 * legal, "questions must be laps times legal moves");

    std::vector<Move> canonical = kadoka::shogi::generate_legal_moves(position);
    kadoka::sequential_accept::canonical_order(canonical);
    require(same_move(result.order.front(), canonical.back()), "reverse order must start from the canonical last move");
    require(result.move && same_move(*result.move, canonical.front()),
            "fallback must play the canonical first move regardless of the order");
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

/* {"責務": "expect_invalid: 関数が invalid_argument を投げることを確かめる", "処理": ["1: 関数を呼ぶ", "2: invalid_argument が投げられたことを確かめる"], "引数": {"fn": "試す関数", "name": "失敗時の名前"}, "戻り値": {}, "副作用": "なし", "エラー": "投げられなければruntime_error"} */
template <typename Fn> void expect_invalid(Fn&& fn, const std::string& name) {
    bool thrown = false;
    try {
        fn();
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    require(thrown, name + " must be rejected");
}

/* {"責務": "test_checkpoint_roundtrip_and_version_gate: チェックポイントが往復し、版違い・欠け・余分な行・未知の順序を読まないことを確かめる", "処理": ["1: 設定を書いて読み、同じ値に戻ることを確かめる", "2: 版2、項目の欠け、余分な行、未知の順序、負の世代を拒否することを確かめる"], "引数": {}, "戻り値": {}, "副作用": "なし", "エラー": "不一致ならruntime_error"} */
void test_checkpoint_roundtrip_and_version_gate() {
    LearnedSettings settings;
    settings.generation = 7;
    settings.accept_threshold = -3;
    settings.order = OrderMethod::Shuffled;
    settings.seed = 7;
    const std::string text = kadoka::sequential_accept::checkpoint_to_text(settings);
    const LearnedSettings back = kadoka::sequential_accept::checkpoint_from_text(text);
    require(back.generation == 7 && back.accept_threshold == -3 && back.order == OrderMethod::Shuffled &&
                back.seed == 7,
            "checkpoint must round-trip");
    require(kadoka::sequential_accept::checkpoint_to_text(back) == text, "checkpoint text must be stable");

    expect_invalid(
        [&] {
            (void)kadoka::sequential_accept::checkpoint_from_text(
                "kadoka_sequential_accept_checkpoint\nversion 2\ngeneration 7\naccept_threshold -3\n"
                "order shuffled\nseed 7\n");
        },
        "version 2");
    expect_invalid(
        [&] {
            (void)kadoka::sequential_accept::checkpoint_from_text(
                "kadoka_sequential_accept_checkpoint\nversion 1\ngeneration 7\naccept_threshold -3\n"
                "order shuffled\n");
        },
        "missing seed");
    expect_invalid([&] { (void)kadoka::sequential_accept::checkpoint_from_text(text + "extra 1\n"); }, "extra line");
    expect_invalid(
        [&] {
            (void)kadoka::sequential_accept::checkpoint_from_text(
                "kadoka_sequential_accept_checkpoint\nversion 1\ngeneration 7\naccept_threshold -3\n"
                "order random\nseed 7\n");
        },
        "unknown order");
    expect_invalid(
        [&] {
            (void)kadoka::sequential_accept::checkpoint_from_text(
                "kadoka_sequential_accept_checkpoint\nversion 1\ngeneration -1\naccept_threshold 0\n"
                "order canonical\nseed 0\n");
        },
        "negative generation");
    expect_invalid([&] { (void)kadoka::sequential_accept::checkpoint_from_text("other\n" + text); }, "wrong name");
}

/* {"責務": "test_score_mapping: 対局の終わり方から得点への換算を確かめる", "処理": ["1: 勝ち・負け・千日手・手数上限・違法手・例外の得点を比べる"], "引数": {}, "戻り値": {}, "副作用": "なし", "エラー": "不一致ならruntime_error"} */
void test_score_mapping() {
    using kadoka::sequential_accept::score_of;
    require(score_of(GameRecord{GameEnd::Mate, true}) == 1.0, "mate win must score 1");
    require(score_of(GameRecord{GameEnd::Resign, false}) == 0.0, "resign loss must score 0");
    require(score_of(GameRecord{GameEnd::Sennichite, false}) == 0.5, "sennichite must score 0.5");
    require(score_of(GameRecord{GameEnd::MoveLimit, true}) == 0.5, "move limit must score 0.5");
    require(!score_of(GameRecord{GameEnd::IllegalMove, true}).has_value(), "illegal move must not be counted");
    require(!score_of(GameRecord{GameEnd::Exception, false}).has_value(), "exception must not be counted");
}

/* {"責務": "test_candidate_proposal_is_deterministic: 候補が世代番号だけで決まり、偶数世代は下限、奇数世代は順序を動かすことを確かめる", "処理": ["1: 世代0の候補は下限が+1、世代1の候補は正準順のまま（変化なし）", "2: 世代5の候補は seed 付き順になり、seed は世代番号になる"], "引数": {}, "戻り値": {}, "副作用": "なし", "エラー": "不一致ならruntime_error"} */
void test_candidate_proposal_is_deterministic() {
    using kadoka::sequential_accept::propose_candidate;
    const TrainingOptions options;
    LearnedSettings current;
    const LearnedSettings first = propose_candidate(current, options);
    require(first.accept_threshold == 1, "generation 0 must move the threshold up by one step");

    current.generation = 1;
    const LearnedSettings second = propose_candidate(current, options);
    require(second.order == OrderMethod::Canonical, "generation 1 must keep canonical order");

    current.generation = 5;
    const LearnedSettings fifth = propose_candidate(current, options);
    require(fifth.order == OrderMethod::Shuffled && fifth.seed == 5,
            "generation 5 must use shuffled order with seed 5");
}

/* {"責務": "test_gate_adopts_clear_win: 候補が全勝なら信頼区間の下限が0.5を超えて採用されることを確かめる", "処理": ["1: 200局すべて候補が勝つ対局の口で1世代を回す", "2: 採用され、次の設定が候補で、世代番号が1増えることを確かめる"], "引数": {}, "戻り値": {}, "副作用": "なし", "エラー": "不一致ならruntime_error"} */
void test_gate_adopts_clear_win() {
    LearnedSettings current;
    const auto report = kadoka::sequential_accept::train_generation(
        current, TrainingOptions{},
        [](const LearnedSettings&, const LearnedSettings&, std::size_t) { return GameRecord{GameEnd::Resign, true}; });
    require(report.counted == 200 && report.invalid_games == 0, "all 200 games must be counted");
    require(report.adopted && report.reason == GateReason::Adopted, "a clear win must be adopted");
    require(report.next.accept_threshold == report.candidate.accept_threshold && report.next.generation == 1,
            "next must be the candidate with the generation advanced");
}

/* {"責務": "test_gate_keeps_current_on_even_split: 勝敗が半々なら採用せず、現在の設定を保つことを確かめる", "処理": ["1: 偶数番号の対局を勝ち、奇数番号を負けにする", "2: 採用されず、次の設定が現在の下限と順序のままであることを確かめる"], "引数": {}, "戻り値": {}, "副作用": "なし", "エラー": "不一致ならruntime_error"} */
void test_gate_keeps_current_on_even_split() {
    LearnedSettings current;
    current.accept_threshold = 4;
    const auto report = kadoka::sequential_accept::train_generation(
        current, TrainingOptions{}, [](const LearnedSettings&, const LearnedSettings&, std::size_t game) {
            return GameRecord{GameEnd::Resign, game % 2 == 0};
        });
    require(!report.adopted && report.reason == GateReason::LowerBoundNotAboveHalf,
            "an even split must not be adopted");
    require(report.next.accept_threshold == 4 && report.next.order == current.order && report.next.generation == 1,
            "a rejected candidate must keep the current settings");
}

/* {"責務": "test_draws_count_as_half_and_do_not_adopt: 全局が千日手なら得点が0.5で、下限が0.5を超えず採用しないことを確かめる", "処理": ["1: 200局すべて千日手の対局の口で1世代を回す", "2: 平均が0.5、下限が0.5、採用なしであることを確かめる"], "引数": {}, "戻り値": {}, "副作用": "なし", "エラー": "不一致ならruntime_error"} */
void test_draws_count_as_half_and_do_not_adopt() {
    const auto report = kadoka::sequential_accept::train_generation(
        LearnedSettings{}, TrainingOptions{}, [](const LearnedSettings&, const LearnedSettings&, std::size_t) {
            return GameRecord{GameEnd::Sennichite, false};
        });
    require(report.mean_score == 0.5 && report.lower_bound == 0.5, "draws must average to 0.5");
    require(!report.adopted, "a lower bound equal to 0.5 must not be adopted");
}

/* {"責務": "test_invalid_games_are_excluded: 違法手と例外は結果に数えず件数だけ記録し、残りで採用を判定することを確かめる", "処理": ["1: 5局を例外、5局を違法手、190局を候補の勝ちにする", "2: 有効が190局、無効が10局と記録されること、採用されることを確かめる"], "引数": {}, "戻り値": {}, "副作用": "なし", "エラー": "不一致ならruntime_error"} */
void test_invalid_games_are_excluded() {
    const auto report = kadoka::sequential_accept::train_generation(
        LearnedSettings{}, TrainingOptions{},
        [](const LearnedSettings&, const LearnedSettings&, std::size_t game) -> GameRecord {
            if (game < 5)
                throw std::runtime_error("engine failure");
            if (game < 10)
                return GameRecord{GameEnd::IllegalMove, true};
            return GameRecord{GameEnd::Mate, true};
        });
    require(report.counted == 190 && report.invalid_games == 10, "invalid games must be counted apart");
    require(report.adopted, "the counted wins must still be adopted");
}

/* {"責務": "test_too_few_games_and_no_change_are_not_adopted: 有効な対局が少ない時と候補が変わらない時は対局せず、採用しないことを確かめる", "処理": ["1: 1局だけの世代は TooFewGames になる", "2: 下限の範囲の上限で候補が変わらない時は対局の口が呼ばれず NoChange になる"], "引数": {}, "戻り値": {}, "副作用": "なし", "エラー": "不一致ならruntime_error"} */
void test_too_few_games_and_no_change_are_not_adopted() {
    TrainingOptions one_game;
    one_game.games_per_generation = 1;
    const auto few = kadoka::sequential_accept::train_generation(
        LearnedSettings{}, one_game,
        [](const LearnedSettings&, const LearnedSettings&, std::size_t) { return GameRecord{GameEnd::Resign, true}; });
    require(!few.adopted && few.reason == GateReason::TooFewGames, "one game must not decide adoption");

    TrainingOptions capped;
    capped.threshold_limit = 0;
    int calls = 0;
    const auto same = kadoka::sequential_accept::train_generation(
        LearnedSettings{}, capped, [&calls](const LearnedSettings&, const LearnedSettings&, std::size_t) {
            ++calls;
            return GameRecord{GameEnd::Resign, true};
        });
    require(same.reason == GateReason::NoChange && calls == 0, "an unchanged candidate must not be played");
}

/* {"責務": "test_apply_settings_changes_only_learned_fields: 学習した設定の反映が下限・順序・seedだけを変えることを確かめる", "処理": ["1: 純粋版の既定値に学習した設定を反映する", "2: 下限・順序・seed が変わり、探索の上限など他は変わらないことを確かめる"], "引数": {}, "戻り値": {}, "副作用": "なし", "エラー": "不一致ならruntime_error"} */
void test_apply_settings_changes_only_learned_fields() {
    const SequentialAcceptOptions base = kadoka::sequential_accept::pure_options();
    LearnedSettings learned;
    learned.accept_threshold = 9;
    learned.order = OrderMethod::Reverse;
    const SequentialAcceptOptions applied = kadoka::sequential_accept::apply_settings(base, learned);
    require(applied.accept_threshold == 9 && applied.order == OrderMethod::Reverse, "learned fields must be applied");
    require(applied.child_depth == base.child_depth && applied.max_laps == base.max_laps &&
                applied.node_budget == base.node_budget,
            "other settings must not change");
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
        test_reuse_with_external_evaluator_and_custom_options();
        test_invalid_options_throw();
        test_trace_json_has_fallback_flag();
        test_checkpoint_roundtrip_and_version_gate();
        test_score_mapping();
        test_candidate_proposal_is_deterministic();
        test_gate_adopts_clear_win();
        test_gate_keeps_current_on_even_split();
        test_draws_count_as_half_and_do_not_adopt();
        test_invalid_games_are_excluded();
        test_too_few_games_and_no_change_are_not_adopted();
        test_apply_settings_changes_only_learned_fields();
    } catch (const std::exception& error) {
        std::cerr << "sequential_accept_test failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "sequential_accept_test passed\n";
    return 0;
}
