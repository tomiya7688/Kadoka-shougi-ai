#include "kadoka/pure_best_first/best_first_search.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <iostream>
#include <limits>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using kadoka::pure_best_first::BestFirstSearch;
using kadoka::pure_best_first::Callbacks;
using kadoka::pure_best_first::kTerminalScore;
using kadoka::pure_best_first::Options;
using kadoka::pure_best_first::SearchOutcome;
using kadoka::pure_best_first::StopReason;
using kadoka::pure_best_first::TerminalResult;

using Search = BestFirstSearch<std::uint64_t, int>;
using Outcome = SearchOutcome<int>;

// {
//   責務: [require: Releaseでも回帰条件を評価し、失敗理由を報告する],
//   処理: [1: 条件が偽なら例外を送出する],
//   引数: [condition: 期待条件] [message: 失敗理由],
//   戻り値: [],
//   エラー: [期待条件が偽ならruntime_error]
// }
void require(const bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

/*
{
  "責務": { "Fixture": "合成の完全3分木を、局面番号だけで決まる評価と終局で表す" },
  "フィールド": {
    "branching": "各局面の合法手の数（0 なら根に合法手が無い）",
    "terminal_win_id": "この番号の局面は手番側の勝ちの終局とする（0 は対象外）",
    "terminal_loss_id": "この番号の局面は手番側の負けの終局とする（0 は対象外）"
  },
  "補足": ["子の番号は 3 * 親 + 1 + 手の番号で決まる。評価は番号から決まる決定的な値"]
}
*/
struct Fixture {
    int branching = 3;
    std::uint64_t terminal_win_id = 0;
    std::uint64_t terminal_loss_id = 0;

    /*
    {
      "責務": { "value": "局面番号の手番側の視点の静的評価値を返す" },
      "処理": ["番号に乗算ハッシュをかけ、-100 から 100 の整数にする"],
      "引数": { "id": "局面番号" },
      "戻り値": { "value": "手番側の視点の評価値" }
    }
    */
    [[nodiscard]] double value(std::uint64_t id) const {
        const std::uint64_t mixed = (id * 2654435761ULL) >> 7;
        return static_cast<double>(static_cast<std::int64_t>(mixed % 201) - 100);
    }

    /*
    {
      "責務": { "terminal": "局面番号が終局なら、手番側の視点の結果を返す" },
      "引数": { "id": "局面番号" },
      "戻り値": { "result": "終局なら結果。終局でなければ空" }
    }
    */
    [[nodiscard]] std::optional<TerminalResult> terminal(std::uint64_t id) const {
        if (terminal_win_id != 0 && id == terminal_win_id)
            return TerminalResult::Win;
        if (terminal_loss_id != 0 && id == terminal_loss_id)
            return TerminalResult::Loss;
        return std::nullopt;
    }

    /*
    {
      "責務": { "callbacks": "この合成木を探索に渡す関数の組を作る" },
      "戻り値": { "callbacks": "合法手・遷移・終局・評価の関数" },
      "副作用": { "なし": "関数は値をコピーして持つ" }
    }
    */
    [[nodiscard]] Callbacks<std::uint64_t, int> callbacks() const {
        Callbacks<std::uint64_t, int> callbacks;
        const int count = branching;
        callbacks.legal_moves = [count](const std::uint64_t&) {
            std::vector<int> moves;
            for (int move = 0; move < count; ++move)
                moves.push_back(move);
            return moves;
        };
        callbacks.apply = [](const std::uint64_t& id, const int& move) {
            return 3 * id + 1 + static_cast<std::uint64_t>(move);
        };
        const Fixture self = *this;
        callbacks.terminal = [self](const std::vector<std::uint64_t>& path) { return self.terminal(path.back()); };
        callbacks.evaluate = [self](const std::uint64_t& id) { return self.value(id); };
        return callbacks;
    }
};

/*
{
  "責務": { "to_root_view": "手番側の視点の値を根視点へ変換する" },
  "処理": ["深さが偶数（根側が手番）ならそのまま、奇数なら符号を反転する"],
  "引数": { "depth": "ノードの深さ", "mover_value": "手番側の視点の値" },
  "戻り値": { "root_value": "根視点の値" }
}
*/
double to_root_view(const int depth, const double mover_value) {
    return depth % 2 == 0 ? mover_value : -mover_value;
}

/*
{
  "責務": { "reference_minimax": "枝刈りの無い素直な最小最大で、深さ上限までの根視点の値を求める（照合用）" },
  "処理": [
    "深さ1以上で終局なら終局の値を返す",
    "深さが上限に達したら静的評価を返す",
    "そうでなければ根側は子の最大、相手側は子の最小を返す"
  ],
  "引数": {
    "fixture": "合成木",
    "id": "局面番号",
    "depth": "根からの手数",
    "max_depth": "深さ上限"
  },
  "戻り値": { "value": "根視点の値" }
}
*/
double reference_minimax(const Fixture& fixture, const std::uint64_t id, const int depth, const int max_depth) {
    if (depth >= 1) {
        if (const auto result = fixture.terminal(id)) {
            const double magnitude = kTerminalScore - depth;
            const double mover = *result == TerminalResult::Win    ? magnitude
                                 : *result == TerminalResult::Loss ? -magnitude
                                                                   : 0.0;
            return to_root_view(depth, mover);
        }
    }
    if (depth >= max_depth)
        return to_root_view(depth, fixture.value(id));
    const bool maximize = depth % 2 == 0;
    double best = maximize ? -std::numeric_limits<double>::infinity() : std::numeric_limits<double>::infinity();
    for (int move = 0; move < fixture.branching; ++move) {
        const std::uint64_t child = 3 * id + 1 + static_cast<std::uint64_t>(move);
        const double candidate = reference_minimax(fixture, child, depth + 1, max_depth);
        best = maximize ? std::max(best, candidate) : std::min(best, candidate);
    }
    return best;
}

/*
{
  "責務": { "test_full_expansion_matches_minimax": "全展開したとき、根の値が素直な最小最大と一致することを確かめる" },
  "処理": [
    "深さ上限を1から4まで変えて、十分な展開回数で探索する",
    "根の値と参照の最小最大の値を比べる"
  ],
  "引数": {},
  "戻り値": {},
  "副作用": { "なし": "標準出力へ結果を書かない" }
}
*/
void test_full_expansion_matches_minimax() {
    const Fixture fixture;
    for (int max_depth = 1; max_depth <= 4; ++max_depth) {
        Options options;
        options.max_depth = max_depth;
        options.expansion_budget = 1000000;
        const Outcome outcome = Search::search(0, fixture.callbacks(), options);
        const double expected = reference_minimax(fixture, 0, 0, max_depth);
        require(outcome.value == expected,
                "full expansion value must equal minimax at depth " + std::to_string(max_depth));
        require(outcome.stop == StopReason::Exhausted, "full expansion must stop as exhausted");
        require(outcome.best_move.has_value(), "full expansion must return a move");
    }
}

/*
{
  "責務": { "test_sign_convention_for_opponent_leaf": "相手側が手番の葉の値を、根視点へ符号を反転して扱うことを確かめる" },
  "処理": [
    "根の子1は相手側の手番で評価 +50（根視点で -50）",
    "根の子2は相手側の手番で評価 -30（根視点で +30）",
    "根は +30 の子を選ぶ"
  ],
  "引数": {},
  "戻り値": {},
  "副作用": "なし"
}
*/
void test_sign_convention_for_opponent_leaf() {
    Callbacks<int, int> callbacks;
    callbacks.legal_moves = [](const int&) { return std::vector<int>{0, 1}; };
    callbacks.apply = [](const int& state, const int& move) { return state * 10 + move + 1; };
    callbacks.terminal = [](const std::vector<int>&) -> std::optional<TerminalResult> { return std::nullopt; };
    callbacks.evaluate = [](const int& state) { return state == 1 ? 50.0 : -30.0; };
    Options options;
    options.max_depth = 1;
    const auto outcome = BestFirstSearch<int, int>::search(0, callbacks, options);
    require(outcome.best_move.has_value() && *outcome.best_move == 1, "root must pick the child with +30 for root");
    require(outcome.value == 30.0, "root value must be +30 after the perspective change");
}

/*
{
  "責務": { "test_terminal_win_is_preferred": "根の子の終局の勝ちが、静的評価より優先されることを確かめる" },
  "処理": [
    "根の子1は相手側の負けの終局（根視点で勝ち）",
    "根の子2は静的評価の高い局面",
    "根は勝ちの終局の手を選び、値は基準点から深さ1を引いた値"
  ],
  "引数": {},
  "戻り値": {},
  "副作用": "なし"
}
*/
void test_terminal_win_is_preferred() {
    Callbacks<int, int> callbacks;
    callbacks.legal_moves = [](const int&) { return std::vector<int>{0, 1}; };
    callbacks.apply = [](const int& state, const int& move) { return state * 10 + move + 1; };
    callbacks.terminal = [](const std::vector<int>& path) -> std::optional<TerminalResult> {
        if (path.back() == 1)
            return TerminalResult::Loss;
        return std::nullopt;
    };
    callbacks.evaluate = [](const int&) { return 500.0; };
    Options options;
    options.max_depth = 2;
    const auto outcome = BestFirstSearch<int, int>::search(0, callbacks, options);
    require(outcome.best_move.has_value() && *outcome.best_move == 0, "root must pick the winning terminal move");
    require(outcome.value == kTerminalScore - 1, "terminal win must score kTerminalScore minus the depth");
}

/*
{
  "責務": { "test_budget_interrupts_with_legal_move": "展開回数の上限で止まり、合法な手を返すことを確かめる" },
  "処理": ["上限を3回にして探索し、展開回数と停止理由を確かめる", "返す手が根の合法手の中にあることを確かめる"],
  "引数": {},
  "戻り値": {},
  "副作用": "なし"
}
*/
void test_budget_interrupts_with_legal_move() {
    const Fixture fixture;
    Options options;
    options.expansion_budget = 3;
    const Outcome outcome = Search::search(0, fixture.callbacks(), options);
    require(outcome.expansions == 3, "budget must limit expansions to 3");
    require(outcome.stop == StopReason::NodeBudget, "budget stop must be reported");
    require(outcome.best_move.has_value() && *outcome.best_move >= 0 && *outcome.best_move < fixture.branching,
            "interrupted search must return a legal root move");
}

/*
{
  "責務": { "test_zero_budget_returns_fallback": "展開回数0でも、根の合法手から fallback を返すことを確かめる" },
  "処理": ["上限0で探索し、展開0・停止理由 NodeBudget・根の合法手を確かめる"],
  "引数": {},
  "戻り値": {},
  "副作用": "なし"
}
*/
void test_zero_budget_returns_fallback() {
    const Fixture fixture;
    Options options;
    options.expansion_budget = 0;
    const Outcome outcome = Search::search(0, fixture.callbacks(), options);
    require(outcome.expansions == 0, "zero budget must expand nothing");
    require(outcome.stop == StopReason::NodeBudget, "zero budget must stop as node budget");
    require(outcome.best_move.has_value(), "zero budget must still return a legal fallback");
}

/*
{
  "責務": { "test_deterministic_repeat": "同じ入力と上限で、手・値・展開回数が毎回同じになることを確かめる" },
  "処理": ["同じ設定で2回探索し、結果を比べる"],
  "引数": {},
  "戻り値": {},
  "副作用": "なし"
}
*/
void test_deterministic_repeat() {
    Fixture fixture;
    fixture.terminal_win_id = 7;
    Options options;
    options.expansion_budget = 40;
    const Outcome first = Search::search(0, fixture.callbacks(), options);
    const Outcome second = Search::search(0, fixture.callbacks(), options);
    require(first.best_move == second.best_move, "repeated search must pick the same move");
    require(first.value == second.value, "repeated search must return the same value");
    require(first.expansions == second.expansions && first.nodes_created == second.nodes_created,
            "repeated search must use the same amount of work");
}

/*
{
  "責務": { "test_deadline_and_cancel": "時間上限0と取り消しで、展開せずに合法な fallback を返すことを確かめる" },
  "処理": [
    "時間上限0で探索し、停止理由 Deadline と展開0を確かめる",
    "取り消しフラグを立てて探索し、停止理由 Cancelled と展開0を確かめる"
  ],
  "引数": {},
  "戻り値": {},
  "副作用": "なし"
}
*/
void test_deadline_and_cancel() {
    const Fixture fixture;
    Options deadline_options;
    deadline_options.time_limit = std::chrono::milliseconds(0);
    const Outcome deadline = Search::search(0, fixture.callbacks(), deadline_options);
    require(deadline.stop == StopReason::Deadline, "zero time limit must stop as deadline");
    require(deadline.expansions == 0, "zero time limit must expand nothing");
    require(deadline.best_move.has_value(), "deadline stop must return a legal fallback");

    std::atomic<bool> cancel{true};
    Options cancel_options;
    cancel_options.cancel = &cancel;
    const Outcome cancelled = Search::search(0, fixture.callbacks(), cancel_options);
    require(cancelled.stop == StopReason::Cancelled, "cancel flag must stop as cancelled");
    require(cancelled.expansions == 0, "cancel must expand nothing");
    require(cancelled.best_move.has_value(), "cancel stop must return a legal fallback");
}

/*
{
  "責務": { "test_no_root_move_and_depth_one_exhaust": "根に合法手が無い時は空の結果、深さ1では展開せずに尽きることを確かめる" },
  "処理": [
    "合法手が0の根で、最善手が空・停止理由 Exhausted を確かめる",
    "深さ上限1で大きな上限を与え、展開0・停止理由 Exhausted を確かめる"
  ],
  "引数": {},
  "戻り値": {},
  "副作用": "なし"
}
*/
void test_no_root_move_and_depth_one_exhaust() {
    Fixture empty_fixture;
    empty_fixture.branching = 0;
    const Outcome empty = Search::search(0, empty_fixture.callbacks(), Options{});
    require(!empty.best_move.has_value(), "root without legal moves must have no best move");
    require(empty.stop == StopReason::Exhausted, "root without legal moves must stop as exhausted");

    const Fixture fixture;
    Options options;
    options.max_depth = 1;
    options.expansion_budget = 1000;
    const Outcome shallow = Search::search(0, fixture.callbacks(), options);
    require(shallow.expansions == 0, "depth one must not expand any leaf");
    require(shallow.stop == StopReason::Exhausted, "depth one must stop as exhausted");
}

/*
{
  "責務": { "test_depth_and_counter_reporting": "完全探索・予算打ち切り・根のみ（早期の終局）で、到達深度と消費量の数え方が正しいことを確かめる" },
  "処理": [
    "深さ上限2の全展開で、完全探索深度が2、作成ノード12、展開3、評価12になることを確かめる",
    "展開1回の予算打ち切りで、完全探索深度が1（根の子は全て評価済み、他の子は未展開）、最大生成深度2、最大展開深度1になることを確かめる",
    "根の1手が即詰みの終局で、終局数1、評価2、展開0、停止理由 exhausted になることを確かめる"
  ],
  "引数": {},
  "戻り値": {},
  "副作用": "なし"
}
*/
void test_depth_and_counter_reporting() {
    const Fixture fixture;
    Options full;
    full.max_depth = 2;
    full.expansion_budget = 1000;
    const Outcome complete = Search::search(0, fixture.callbacks(), full);
    require(complete.complete_depth == 2, "full expansion must complete the depth limit");
    require(complete.max_created_depth == 2 && complete.max_expanded_depth == 1,
            "full expansion must report created depth 2 and expanded depth 1");
    require(complete.expansions == 3, "full expansion of depth 2 must expand the three root children");
    require(complete.nodes_created == 12 && complete.evaluations == 12 && complete.terminal_nodes == 0,
            "full expansion must create 12 nodes, evaluate all of them, and find no terminal");

    Options budget;
    budget.max_depth = 3;
    budget.expansion_budget = 1;
    const Outcome interrupted = Search::search(0, fixture.callbacks(), budget);
    require(interrupted.stop == StopReason::NodeBudget, "budget one must stop as node budget");
    require(interrupted.expansions == 1, "budget one must expand exactly one leaf");
    require(interrupted.complete_depth == 1, "unexpanded root children must keep the complete depth at 1");
    require(interrupted.max_created_depth == 2 && interrupted.max_expanded_depth == 1,
            "budget one must report created depth 2 and expanded depth 1");

    Fixture immediate;
    immediate.terminal_win_id = 2;
    Options root_only;
    root_only.max_depth = 1;
    const Outcome early = Search::search(0, immediate.callbacks(), root_only);
    require(early.terminal_nodes == 1, "one child mate must count as one terminal node");
    require(early.evaluations == 2, "the other children must be evaluated once each");
    require(early.expansions == 0 && early.stop == StopReason::Exhausted,
            "a root with only terminal and depth-limit children must not expand");
    require(early.complete_depth == 1, "all children resolved at depth one must give complete depth 1");
}

/*
{
  "責務": { "test_invalid_options": "不正な上限と関数の欠落を例外で拒否することを確かめる" },
  "処理": ["深さ上限0、負の時間上限、関数の欠落の各場合に例外が出ることを確かめる"],
  "引数": {},
  "戻り値": {},
  "副作用": "なし"
}
*/
void test_invalid_options() {
    const Fixture fixture;
    bool depth_rejected = false;
    Options zero_depth;
    zero_depth.max_depth = 0;
    try {
        (void)Search::search(0, fixture.callbacks(), zero_depth);
    } catch (const std::invalid_argument&) {
        depth_rejected = true;
    }
    require(depth_rejected, "max_depth 0 must be rejected");

    bool time_rejected = false;
    Options negative_time;
    negative_time.time_limit = std::chrono::milliseconds(-1);
    try {
        (void)Search::search(0, fixture.callbacks(), negative_time);
    } catch (const std::invalid_argument&) {
        time_rejected = true;
    }
    require(time_rejected, "negative time limit must be rejected");

    bool callback_rejected = false;
    try {
        (void)Search::search(0, Callbacks<std::uint64_t, int>{}, Options{});
    } catch (const std::invalid_argument&) {
        callback_rejected = true;
    }
    require(callback_rejected, "missing callbacks must be rejected");
}

} // namespace

int main() {
    try {
        test_full_expansion_matches_minimax();
        test_sign_convention_for_opponent_leaf();
        test_terminal_win_is_preferred();
        test_budget_interrupts_with_legal_move();
        test_zero_budget_returns_fallback();
        test_deterministic_repeat();
        test_deadline_and_cancel();
        test_no_root_move_and_depth_one_exhaust();
        test_invalid_options();
        test_depth_and_counter_reporting();
    } catch (const std::exception& error) {
        std::cerr << "pure best first search test failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "pure best first search tests passed\n";
    return 0;
}
