#include "kadoka/movegen.hpp"
#include "kadoka/tsumeru/search_contract.hpp"

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

namespace {

using kadoka::shogi::Color;
using kadoka::shogi::Move;
using kadoka::shogi::Position;
using kadoka::tsumeru::Budget;
using kadoka::tsumeru::RootScorer;
using kadoka::tsumeru::SearchInput;
using kadoka::tsumeru::SearchOutput;
using kadoka::tsumeru::StopReason;
using kadoka::tsumeru::TraceKind;

/* {
  "責務": { "require": "期待条件が偽なら失敗理由を付けて例外を投げる（Release でも検査する）" },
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
  "責務": { "same_move": "2つの指し手が同じかを判定する" },
  "引数": { "a": "比較する手", "b": "比較する手" },
  "戻り値": { "same": "同じ手なら true" },
  "副作用": "なし",
  "エラー": "なし"
} */
bool same_move(const Move& a, const Move& b) {
    return a.from == b.from && a.to == b.to && a.drop_piece == b.drop_piece && a.promote == b.promote;
}

/* {
  "責務": { "contains_move": "合法手の列に指し手があるかを判定する" },
  "引数": { "moves": "合法手の列", "move": "探す手" },
  "戻り値": { "found": "含まれれば true" },
  "副作用": "なし",
  "エラー": "なし"
} */
bool contains_move(const std::vector<Move>& moves, const Move& move) {
    for (const Move& candidate : moves) {
        if (same_move(candidate, move)) {
            return true;
        }
    }
    return false;
}

/* {
  "責務": { "make_input": "局面・予算・seed から探索の入力を作る（version は固定）" },
  "引数": { "position": "局面", "budget": "予算", "seed": "seed" },
  "戻り値": { "input": "探索の入力" },
  "副作用": "なし",
  "エラー": "なし"
} */
SearchInput make_input(const Position& position, const Budget& budget, const std::uint64_t seed) {
    SearchInput input;
    input.position = position;
    input.budget = budget;
    input.seed = seed;
    input.version = "test-v1";
    return input;
}

/* {
  "責務": { "constant_zero": "全ての手を同じ評価値 0 にする評価関数を作る" },
  "戻り値": { "scorer": "評価関数" },
  "副作用": "なし",
  "エラー": "なし"
} */
RootScorer constant_zero() {
    return [](const Position&, const Move&, const Position&) -> std::optional<int> { return 0; };
}

/* {
  "責務": { "expect_invalid_argument": "関数が std::invalid_argument を投げることを確かめる" },
  "引数": { "action": "試す処理", "message": "失敗理由" },
  "戻り値": "なし",
  "副作用": "処理を1回実行する",
  "エラー": { "std::runtime_error": "例外が投げられなかった、または別の例外だった" }
} */
template <typename Action> void expect_invalid_argument(const Action& action, const std::string& message) {
    try {
        action();
    } catch (const std::invalid_argument&) {
        return;
    }
    throw std::runtime_error(message);
}

void test_names() {
    require(to_string(StopReason::Found) == "found", "Found の名前が違う");
    require(to_string(StopReason::Terminal) == "terminal", "Terminal の名前が違う");
    require(to_string(StopReason::NoCandidate) == "no_candidate", "NoCandidate の名前が違う");
    require(to_string(StopReason::NodeBudgetExhausted) == "node_budget_exhausted", "NodeBudgetExhausted の名前が違う");
    require(to_string(StopReason::TimeBudgetExhausted) == "time_budget_exhausted", "TimeBudgetExhausted の名前が違う");
    require(to_string(StopReason::Cancelled) == "cancelled", "Cancelled の名前が違う");
    require(to_string(TraceKind::Start) == "start", "Start の名前が違う");
    require(to_string(TraceKind::Candidate) == "candidate", "Candidate の名前が違う");
    require(to_string(TraceKind::Skipped) == "skipped", "Skipped の名前が違う");
    require(to_string(TraceKind::Stop) == "stop", "Stop の名前が違う");
}

void test_found_visits_all_and_traces() {
    const Position start = Position::startpos();
    const std::vector<Move> legal = kadoka::shogi::generate_legal_moves(start);
    const SearchOutput output = kadoka::tsumeru::search_root(make_input(start, Budget{}, 7), constant_zero());

    require(output.stop_reason == StopReason::Found, "通常の局面は Found で止まるべき");
    require(output.best_move.has_value(), "Found では最善手が入るべき");
    require(contains_move(legal, *output.best_move), "最善手は合法手のどれかであるべき");
    require(output.best_score == 0, "評価値は 0 であるべき");
    require(output.nodes == legal.size(), "全合法手を1ノードずつ評価するべき");
    require(output.seed == 7, "seed を結果へ転記するべき");
    require(output.version == "test-v1", "version を結果へ転記するべき");
    require(output.trace.size() == legal.size() + 2, "trace は Start・候補・Stop の順で並ぶべき");
    require(output.trace.front().kind == TraceKind::Start, "先頭は Start であるべき");
    require(output.trace.back().kind == TraceKind::Stop, "末尾は Stop であるべき");
    require(output.trace.back().nodes == legal.size(), "Stop のノード数は合計と一致するべき");
    for (std::size_t index = 1; index + 1 < output.trace.size(); ++index) {
        require(output.trace[index].kind == TraceKind::Candidate, "途中は候補イベントだけであるべき");
        require(output.trace[index].move.has_value(), "候補イベントは手を持つべき");
        require(output.trace[index].score == 0, "候補イベントは評価値を持つべき");
    }
}

void test_strict_maximum_wins_regardless_of_seed() {
    const Position start = Position::startpos();
    const std::vector<Move> legal = kadoka::shogi::generate_legal_moves(start);
    const Move target = legal[7];
    const RootScorer scorer = [target](const Position&, const Move& move, const Position&) -> std::optional<int> {
        return same_move(move, target) ? 10 : 0;
    };
    for (std::uint64_t seed = 0; seed < 4; ++seed) {
        const SearchOutput output = kadoka::tsumeru::search_root(make_input(start, Budget{}, seed), scorer);
        require(output.best_move.has_value() && same_move(*output.best_move, target), "唯一の最大値の手を選ぶべき");
        require(output.best_score == 10, "最大値の評価値を返すべき");
    }
}

void test_ties_are_deterministic_by_seed() {
    const Position start = Position::startpos();
    const std::vector<Move> legal = kadoka::shogi::generate_legal_moves(start);
    std::set<std::size_t> picked_indices;
    for (std::uint64_t seed = 0; seed < 32; ++seed) {
        const SearchOutput first = kadoka::tsumeru::search_root(make_input(start, Budget{}, seed), constant_zero());
        const SearchOutput second = kadoka::tsumeru::search_root(make_input(start, Budget{}, seed), constant_zero());
        require(first.best_move.has_value() && second.best_move.has_value(), "同点でも最善手を選ぶべき");
        require(same_move(*first.best_move, *second.best_move), "同じ seed なら同じ手を選ぶべき");
        for (std::size_t index = 0; index < legal.size(); ++index) {
            if (same_move(legal[index], *first.best_move)) {
                picked_indices.insert(index);
            }
        }
    }
    require(picked_indices.size() >= 2, "同点解消は seed によって別の手を選べるべき");
}

void test_node_budget_stops_with_partial_best() {
    const Position start = Position::startpos();
    Budget budget;
    budget.node_limit = 2;
    const SearchOutput output = kadoka::tsumeru::search_root(make_input(start, budget, 1), constant_zero());

    require(output.stop_reason == StopReason::NodeBudgetExhausted, "ノード上限で止まるべき");
    require(output.nodes == 2, "上限ちょうどまで評価するべき");
    require(output.best_move.has_value(), "途中までの最善手を返すべき");
    require(output.trace.back().kind == TraceKind::Stop, "Stop で終わるべき");
}

void test_time_budget_stops_with_partial_best() {
    const Position start = Position::startpos();
    Budget budget;
    budget.time_limit = std::chrono::milliseconds(1);
    const RootScorer slow = [](const Position&, const Move&, const Position&) -> std::optional<int> {
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
        return 0;
    };
    const SearchOutput output = kadoka::tsumeru::search_root(make_input(start, budget, 1), slow);

    require(output.stop_reason == StopReason::TimeBudgetExhausted, "時間上限で止まるべき");
    require(output.nodes >= 1 && output.nodes < 30, "時間切れは全手の前に起きるべき");
    require(output.best_move.has_value(), "途中までの最善手を返すべき");
}

void test_cancel_before_start_returns_empty() {
    const Position start = Position::startpos();
    const SearchOutput output =
        kadoka::tsumeru::search_root(make_input(start, Budget{}, 1), constant_zero(), []() { return true; });

    require(output.stop_reason == StopReason::Cancelled, "取消で止まるべき");
    require(output.nodes == 0, "取消済みなら評価しないべき");
    require(!output.best_move.has_value(), "取消では最善手を返さないべき");
    require(!output.best_score.has_value(), "取消では評価値を返さないべき");
}

void test_cancel_midway_discards_partial_result() {
    const Position start = Position::startpos();
    int calls = 0;
    const SearchOutput output = kadoka::tsumeru::search_root(make_input(start, Budget{}, 1), constant_zero(),
                                                             [&calls]() { return ++calls > 3; });

    require(output.stop_reason == StopReason::Cancelled, "途中の取消で止まるべき");
    require(output.nodes == 3, "取消まで3手評価するべき");
    require(!output.best_move.has_value(), "取消では途中結果を捨てるべき");
}

void test_all_candidates_skipped_is_no_candidate() {
    const Position start = Position::startpos();
    const RootScorer none = [](const Position&, const Move&, const Position&) -> std::optional<int> {
        return std::nullopt;
    };
    const std::size_t legal_count = kadoka::shogi::generate_legal_moves(start).size();
    const SearchOutput output = kadoka::tsumeru::search_root(make_input(start, Budget{}, 1), none);

    require(output.stop_reason == StopReason::NoCandidate, "候補が無ければ NoCandidate であるべき");
    require(!output.best_move.has_value(), "候補が無ければ最善手は空であるべき");
    std::size_t skipped = 0;
    for (const auto& event : output.trace) {
        if (event.kind == TraceKind::Skipped) {
            ++skipped;
        }
    }
    require(skipped == legal_count, "除外された手をすべて trace に残すべき");
}

void test_terminal_positions_do_not_call_scorer() {
    bool called = false;
    const RootScorer watch = [&called](const Position&, const Move&, const Position&) -> std::optional<int> {
        called = true;
        return 0;
    };

    const Position mate = Position::from_sfen("4k4/9/9/9/9/9/9/3grg3/4K4 b - 1");
    const SearchOutput mated = kadoka::tsumeru::search_root(make_input(mate, Budget{}, 1), watch);
    require(mated.stop_reason == StopReason::Terminal, "詰みの局面は Terminal であるべき");
    require(!called, "終局では評価しないべき");
    require(!mated.best_move.has_value(), "終局では最善手は空であるべき");
    require(mated.trace.size() == 2, "終局の trace は Start と Stop だけであるべき");

    const Position empty = Position::from_sfen("9/9/9/9/9/9/9/9/9 b - 1");
    const SearchOutput no_moves = kadoka::tsumeru::search_root(make_input(empty, Budget{}, 1), watch);
    require(no_moves.stop_reason == StopReason::Terminal, "合法手が無い局面も Terminal であるべき");
    require(!called, "合法手が無い局面でも評価しないべき");
}

void test_white_to_move_is_handled_symmetrically() {
    const Position white = Position::from_sfen("4k4/9/9/9/9/9/9/9/4K4 w - 1");
    const std::vector<Move> legal = kadoka::shogi::generate_legal_moves(white);
    bool root_is_white = true;
    const RootScorer scorer = [&root_is_white](const Position& root, const Move&,
                                               const Position&) -> std::optional<int> {
        if (root.side_to_move() != Color::White) {
            root_is_white = false;
        }
        return 0;
    };
    const SearchOutput output = kadoka::tsumeru::search_root(make_input(white, Budget{}, 3), scorer);

    require(root_is_white, "後手番の局面では根の手番を白として渡すべき");
    require(output.stop_reason == StopReason::Found, "白番でも Found で止まるべき");
    require(output.best_move.has_value() && contains_move(legal, *output.best_move), "白番の合法手から選ぶべき");
    require(output.nodes == legal.size(), "白番でも全合法手を評価するべき");
}

void test_input_validation_rejects_bad_values() {
    const Position start = Position::startpos();
    const RootScorer scorer = constant_zero();

    SearchInput empty_version = make_input(start, Budget{}, 1);
    empty_version.version.clear();
    expect_invalid_argument([&]() { static_cast<void>(kadoka::tsumeru::search_root(empty_version, scorer)); },
                            "空の version を拒否するべき");

    Budget zero_nodes;
    zero_nodes.node_limit = 0;
    expect_invalid_argument(
        [&]() { static_cast<void>(kadoka::tsumeru::search_root(make_input(start, zero_nodes, 1), scorer)); },
        "node_limit 0 を拒否するべき");

    Budget zero_time;
    zero_time.time_limit = std::chrono::milliseconds(0);
    expect_invalid_argument(
        [&]() { static_cast<void>(kadoka::tsumeru::search_root(make_input(start, zero_time, 1), scorer)); },
        "time_limit 0ms を拒否するべき");

    expect_invalid_argument(
        [&]() { static_cast<void>(kadoka::tsumeru::search_root(make_input(start, Budget{}, 1), RootScorer{})); },
        "空の scorer を拒否するべき");
}

} // namespace

int main() {
    test_names();
    test_found_visits_all_and_traces();
    test_strict_maximum_wins_regardless_of_seed();
    test_ties_are_deterministic_by_seed();
    test_node_budget_stops_with_partial_best();
    test_time_budget_stops_with_partial_best();
    test_cancel_before_start_returns_empty();
    test_cancel_midway_discards_partial_result();
    test_all_candidates_skipped_is_no_candidate();
    test_terminal_positions_do_not_call_scorer();
    test_white_to_move_is_handled_symmetrically();
    test_input_validation_rejects_bad_values();
    return 0;
}
