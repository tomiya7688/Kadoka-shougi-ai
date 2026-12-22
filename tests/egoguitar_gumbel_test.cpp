#undef NDEBUG
#include "kadoka/egoguitar/gumbel_root.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/terminal.hpp"

#include <atomic>
#include <cassert>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <limits>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

using namespace kadoka::shogi;
using namespace kadoka::shogi::egoguitar;

namespace {

// {
//   責務: [same_move: Move に等値比較が無いため、全フィールドを比べる],
//   引数: [lhs: 比較する一方の手] [rhs: 比較するもう一方の手],
//   戻り値: [同じ手ならtrue]
// }
bool same_move(const Move& lhs, const Move& rhs) {
    return lhs.from == rhs.from && lhs.to == rhs.to && lhs.drop_piece == rhs.drop_piece && lhs.promote == rhs.promote;
}

// {
//   責務: [expect_throw: 例外が投げられることを確かめる],
//   引数: [body: 試す処理],
//   戻り値: [なし。投げられなければ assert で落ちる]
// }
template <typename Fn> void expect_throw(Fn body) {
    bool thrown = false;
    try {
        body();
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    assert(thrown);
}

// {
//   責務: [legal_root_move: 返された手が根の合法手に含まれることを確かめる],
//   引数: [position: 根局面] [move: 返された手],
//   戻り値: [合法手ならtrue]
// }
bool legal_root_move(const Position& position, const Move& move) {
    for (const Move& candidate : generate_legal_moves(position)) {
        if (same_move(candidate, move)) {
            return true;
        }
    }
    return false;
}

// {
//   責務: [test_mate_in_one_selected: 一手詰めを、十分な予算で必ず選ぶことを確かめる],
//   引数: なし,
//   戻り値: なし
// }
void test_mate_in_one_selected() {
    const Position position = Position::from_sfen("4k4/9/3GP4/9/9/9/9/9/4K4 b - 1");
    const std::vector<Position> history{position};
    const std::atomic<bool> cancel{false};
    EgoGuitarConfig config;
    config.initial_candidates = 256;
    const SearchLimits limits{std::nullopt, 2000, std::nullopt};
    const GumbelOutcome outcome = run_gumbel_root(position, history, limits, config, cancel);
    assert(legal_root_move(position, outcome.result.best_move));
    const TerminalPositionResult after = adjudicate_terminal_position(position.after_move(outcome.result.best_move));
    assert(after.winner && *after.winner == Color::Black);
}

// {
//   責務: [test_determinism: 同じ局面・予算・seed なら同じ手と同じ内訳になることを確かめる],
//   引数: なし,
//   戻り値: なし
// }
void test_determinism() {
    const Position start = Position::startpos();
    const std::vector<Position> history{start};
    const std::atomic<bool> cancel{false};
    const EgoGuitarConfig config;
    const SearchLimits limits{std::nullopt, 96, std::nullopt};
    const GumbelOutcome first = run_gumbel_root(start, history, limits, config, cancel);
    const GumbelOutcome second = run_gumbel_root(start, history, limits, config, cancel);
    assert(same_move(first.result.best_move, second.result.best_move));
    assert(first.result.info == second.result.info);
    assert(first.arms.size() == second.arms.size());
    for (std::size_t index = 0; index < first.arms.size(); ++index) {
        assert(first.arms[index].visits == second.arms[index].visits);
        assert(first.arms[index].candidate == second.arms[index].candidate);
    }
}

// {
//   責務: [test_budget_and_sequential_halving: 予算を超えず、候補 16 から 4 round で縮むことを確かめる],
//   引数: なし,
//   戻り値: なし
// }
void test_budget_and_sequential_halving() {
    const Position start = Position::startpos();
    const std::vector<Position> history{start};
    const std::atomic<bool> cancel{false};
    const EgoGuitarConfig config;
    const SearchLimits limits{std::nullopt, 64, std::nullopt};
    const GumbelOutcome outcome = run_gumbel_root(start, history, limits, config, cancel);
    std::uint64_t visit_total = 0;
    std::size_t candidates = 0;
    for (const GumbelArmStats& arm : outcome.arms) {
        visit_total += arm.visits;
        candidates += arm.candidate ? 1U : 0U;
    }
    assert(candidates == 16);
    assert(visit_total == outcome.result.nodes);
    assert(outcome.result.nodes <= 64);
    assert(outcome.phases == 4);
    assert(outcome.stop == "completed");
    assert(legal_root_move(start, outcome.result.best_move));
}

// {
//   責務: [test_candidate_shrink_when_budget_small: 予算が候補数より少ないとき候補数を予算に縮め、未候補は試行されないことを確かめる],
//   引数: なし,
//   戻り値: なし
// }
void test_candidate_shrink_when_budget_small() {
    const Position start = Position::startpos();
    const std::vector<Position> history{start};
    const std::atomic<bool> cancel{false};
    const EgoGuitarConfig config;
    const SearchLimits limits{std::nullopt, 3, std::nullopt};
    const GumbelOutcome outcome = run_gumbel_root(start, history, limits, config, cancel);
    std::size_t candidates = 0;
    for (const GumbelArmStats& arm : outcome.arms) {
        if (arm.candidate) {
            candidates += 1;
        } else {
            assert(arm.visits == 0);
        }
    }
    assert(candidates == 3);
    assert(outcome.result.nodes <= 3);
    assert(legal_root_move(start, outcome.result.best_move));
}

// {
//   責務: [test_zero_budget_and_single_candidate: 予算 0 と候補 1 は simulation せずに合法手を返すことを確かめる],
//   引数: なし,
//   戻り値: なし
// }
void test_zero_budget_and_single_candidate() {
    const Position start = Position::startpos();
    const std::vector<Position> history{start};
    const std::atomic<bool> cancel{false};
    const GumbelOutcome zero =
        run_gumbel_root(start, history, SearchLimits{std::nullopt, 0, std::nullopt}, EgoGuitarConfig{}, cancel);
    assert(zero.result.nodes == 0);
    assert(zero.stop == "budget_exhausted");
    assert(legal_root_move(start, zero.result.best_move));

    EgoGuitarConfig single;
    single.initial_candidates = 1;
    const GumbelOutcome one =
        run_gumbel_root(start, history, SearchLimits{std::nullopt, 64, std::nullopt}, single, cancel);
    assert(one.result.nodes == 0);
    assert(one.stop == "single_candidate");
    assert(legal_root_move(start, one.result.best_move));
}

// {
//   責務: [test_cancel_returns_legal_move: 開始前から中断されていても、合法手を必ず返すことを確かめる],
//   引数: なし,
//   戻り値: なし
// }
void test_cancel_returns_legal_move() {
    const Position start = Position::startpos();
    const std::vector<Position> history{start};
    const std::atomic<bool> cancel{true};
    const GumbelOutcome outcome =
        run_gumbel_root(start, history, SearchLimits{std::nullopt, 64, std::nullopt}, EgoGuitarConfig{}, cancel);
    assert(outcome.stop == "cancel");
    assert(outcome.result.nodes == 0);
    assert(legal_root_move(start, outcome.result.best_move));
}

// {
//   責務: [test_time_limit_returns_legal_move: 時間上限が 0 でも合法手を返すことを確かめる],
//   引数: なし,
//   戻り値: なし
// }
void test_time_limit_returns_legal_move() {
    const Position start = Position::startpos();
    const std::vector<Position> history{start};
    const std::atomic<bool> cancel{false};
    const SearchLimits limits{std::chrono::milliseconds(0), 64, std::nullopt};
    const GumbelOutcome outcome = run_gumbel_root(start, history, limits, EgoGuitarConfig{}, cancel);
    assert(outcome.stop == "time_limit");
    assert(legal_root_move(start, outcome.result.best_move));
}

// {
//   責務: [test_prior_bias_is_used: 事前 logit を大きくした手が候補に残り、最終的に選ばれることを確かめる],
//   引数: なし,
//   戻り値: なし
// }
void test_prior_bias_is_used() {
    const Position start = Position::startpos();
    const std::vector<Position> history{start};
    const std::atomic<bool> cancel{false};
    const std::vector<Move> moves = generate_legal_moves(start);
    std::vector<double> prior(moves.size(), 0.0);
    const std::size_t favored = 5;
    prior[favored] = 1000.0;
    const GumbelOutcome outcome =
        run_gumbel_root(start, history, SearchLimits{std::nullopt, 64, std::nullopt}, EgoGuitarConfig{}, cancel, prior);
    assert(outcome.arms[favored].candidate);
    assert(same_move(outcome.result.best_move, moves[favored]));
}

// {
//   責務: [test_terminal_and_rejections: 終局の局面と不正な入力を確かめる],
//   引数: なし,
//   戻り値: なし
// }
void test_terminal_and_rejections() {
    const std::atomic<bool> cancel{false};
    const Position mated = Position::from_sfen("4k4/4G4/4P4/9/9/9/9/9/4K4 w - 1");
    const std::vector<Position> mated_history{mated};
    const GumbelOutcome terminal =
        run_gumbel_root(mated, mated_history, SearchLimits{std::nullopt, 64, std::nullopt}, EgoGuitarConfig{}, cancel);
    assert(terminal.stop == "terminal");
    assert(terminal.result.nodes == 0);

    const Position start = Position::startpos();
    const std::vector<Position> history{start};
    const std::vector<Position> empty;
    const std::vector<Position> wrong{Position::from_sfen("4k4/9/3GP4/9/9/9/9/9/4K4 b - 1")};
    const SearchLimits limits{std::nullopt, 8, std::nullopt};
    expect_throw(
        [&] { [[maybe_unused]] const auto r = run_gumbel_root(start, empty, limits, EgoGuitarConfig{}, cancel); });
    expect_throw(
        [&] { [[maybe_unused]] const auto r = run_gumbel_root(start, wrong, limits, EgoGuitarConfig{}, cancel); });

    EgoGuitarConfig zero_candidates;
    zero_candidates.initial_candidates = 0;
    expect_throw(
        [&] { [[maybe_unused]] const auto r = run_gumbel_root(start, history, limits, zero_candidates, cancel); });

    EgoGuitarConfig zero_scale;
    zero_scale.c_scale = 0.0;
    expect_throw([&] { [[maybe_unused]] const auto r = run_gumbel_root(start, history, limits, zero_scale, cancel); });
    expect_throw([&] { EgoGuitarMachineEngine engine(zero_scale); });

    const std::vector<double> short_prior(3, 0.0);
    expect_throw([&] {
        [[maybe_unused]] const auto r = run_gumbel_root(start, history, limits, EgoGuitarConfig{}, cancel, short_prior);
    });
    std::vector<double> nan_prior(generate_legal_moves(start).size(), 0.0);
    nan_prior[0] = std::numeric_limits<double>::quiet_NaN();
    expect_throw([&] {
        [[maybe_unused]] const auto r = run_gumbel_root(start, history, limits, EgoGuitarConfig{}, cancel, nan_prior);
    });
}

// {
//   責務: [test_engine_history_aware: Engine の履歴つき探索が探索本体と同じ手を返し、名前と履歴対応を持つことを確かめる],
//   引数: なし,
//   戻り値: なし
// }
void test_engine_history_aware() {
    EgoGuitarMachineEngine engine;
    assert(engine.name() == "ego_guitar_machine");
    assert(engine.history_aware());
    const Position start = Position::startpos();
    const std::vector<Position> history{start};
    const SearchRequest request{start, SearchLimits{std::nullopt, 32, std::nullopt}, SearchHistoryView{history}};
    const SearchResult result = engine.search(request);
    assert(legal_root_move(start, result.best_move));
    engine.request_cancel();
    assert(engine.cancel_requested());
    engine.clear_cancel();
    assert(!engine.cancel_requested());
}

} // namespace

int main() {
    test_mate_in_one_selected();
    test_determinism();
    test_budget_and_sequential_halving();
    test_candidate_shrink_when_budget_small();
    test_zero_budget_and_single_candidate();
    test_cancel_returns_legal_move();
    test_time_limit_returns_legal_move();
    test_prior_bias_is_used();
    test_terminal_and_rejections();
    test_engine_history_aware();
    return 0;
}
