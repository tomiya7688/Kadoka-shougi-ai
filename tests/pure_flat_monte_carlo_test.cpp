#undef NDEBUG
#include "kadoka/flat_monte_carlo/flat_monte_carlo.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/repetition.hpp"
#include "kadoka/terminal.hpp"

#include <atomic>
#include <cassert>
#include <chrono>
#include <cstdint>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

using namespace kadoka::shogi;
using namespace kadoka::shogi::flat_monte_carlo;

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
//   責務: [contains_move: 合法手の列に指定の手があるかを判定する],
//   引数: [moves: 合法手の列] [move: 探す手],
//   戻り値: [含まれればtrue]
// }
bool contains_move(const std::vector<Move>& moves, const Move& move) {
    for (const Move& candidate : moves) {
        if (same_move(candidate, move)) {
            return true;
        }
    }
    return false;
}

// {
//   責務: [find_step: 盤上の駒の移動（from から to）を合法手の中から探す],
//   引数: [position: 局面] [from_file: 元の筋] [from_rank: 元の段] [to_file: 先の筋] [to_rank: 先の段],
//   戻り値: [見つかった手。無ければ例外]
// }
Move find_step(const Position& position, std::uint8_t from_file, std::uint8_t from_rank, std::uint8_t to_file,
               std::uint8_t to_rank) {
    for (const Move& move : generate_legal_moves(position)) {
        if (move.from && move.from->file == from_file && move.from->rank == from_rank && move.to.file == to_file &&
            move.to.rank == to_rank) {
            return move;
        }
    }
    throw std::logic_error("expected step is not legal in the fixture");
}

// {
//   責務: [expect_throws: 関数が例外を投げることを確かめる],
//   引数: [action: 試す処理]
// }
template <typename Action> void expect_throws(Action&& action) {
    bool rejected = false;
    try {
        action();
    } catch (const std::exception&) {
        rejected = true;
    }
    assert(rejected);
}

// {
//   責務: [test_default_preset: 既定値が Issue #475 の実装仕様 v1（rollout_cap=128、trials=256）と一致することを確かめる],
//   処理: [1: 既定の設定を作る 2: 上限と試行数を確かめる]
// }
void test_default_preset() {
    const FlatMonteCarloConfig config;
    assert(config.rollout_cap == 128);
    assert(config.trials == 256);
    FlatMonteCarloEngine engine;
    assert(engine.name() == "pure_flat_monte_carlo");
    assert(engine.history_aware());
}

// {
//   責務: [test_terminal_sign: 終局・千日手の報酬が根視点で正しい符号になることを確かめる],
//   処理: [1: 勝者と敗者の両方向を確かめる 2: 連続王手の反則の符号を確かめる 3: 符号を反転すると報酬も反転する]
// }
void test_terminal_sign() {
    TerminalPositionResult black_wins;
    black_wins.status = TerminalPositionStatus::Checkmate;
    black_wins.winner = Color::Black;
    black_wins.loser = Color::White;
    assert(terminal_root_reward(black_wins, Color::Black) == 1.0);
    assert(terminal_root_reward(black_wins, Color::White) == -1.0);

    TerminalPositionResult draw;
    draw.status = TerminalPositionStatus::Ongoing;
    assert(terminal_root_reward(draw, Color::Black) == 0.0);

    // 先手の連続王手の反則: 先手が根なら負け、後手が根なら勝ち
    assert(repetition_root_reward(RepetitionStatus::BlackLosesPerpetualCheck, Color::Black) == -1.0);
    assert(repetition_root_reward(RepetitionStatus::BlackLosesPerpetualCheck, Color::White) == 1.0);
    assert(repetition_root_reward(RepetitionStatus::WhiteLosesPerpetualCheck, Color::White) == -1.0);
    assert(repetition_root_reward(RepetitionStatus::Draw, Color::Black) == 0.0);
    assert(repetition_root_reward(RepetitionStatus::None, Color::Black) == 0.0);
}

// {
//   責務: [test_static_value_perspective: 固定評価の根視点変換と範囲を確かめる],
//   処理: [1: 持ち駒を 1 枚増やした局面で手番側が有利になることを確かめる 2: 根の手番を変えると符号が反転する 3: 範囲 [-1,1] に丸める]
// }
void test_static_value_perspective() {
    // 先手番で先手が歩を 1 枚持つ（先手が駒得）
    const Position black_up = Position::from_sfen("lnsgkgsnl/1r5b1/ppppppppp/9/9/9/PPPPPPPPP/1B5R1/LNSGKGSNL b P 1");
    const double black_view = static_root_value(black_up, Color::Black, 1000);
    const double white_view = static_root_value(black_up, Color::White, 1000);
    assert(black_view > 0.0 && black_view <= 1.0);
    assert(white_view < 0.0 && white_view >= -1.0);
    assert(black_view == -white_view);
    // 換算の除数が小さいと [-1,1] に丸められる
    assert(static_root_value(black_up, Color::Black, 1) == 1.0);
    expect_throws([&] { (void)static_root_value(black_up, Color::Black, 0); });
}

// {
//   責務: [test_round_robin_equality: rollout が根手へ均等に配られ、余りが 1 件までの差に収まることを確かめる],
//   処理: [1: 根手数の倍数の予算で全手が同じ回数になることを確かめる 2: 余りの予算で差が 1 以下になり総数が一致することを確かめる]
// }
void test_round_robin_equality() {
    const Position start = Position::startpos();
    const std::vector<Position> history{start};
    const std::atomic<bool> cancel{false};
    const std::size_t arms = generate_legal_moves(start).size();
    assert(arms == 30);

    FlatMonteCarloConfig config;
    config.rollout_cap = 20;
    SearchLimits limits;
    limits.node_limit = arms * 2;
    const FlatMonteCarloOutcome even =
        run_flat_monte_carlo(start, std::span<const Position>(history), limits, config, cancel);
    assert(even.result.nodes == arms * 2);
    assert(even.stop == "node_limit");
    for (const FlatMonteCarloArmStats& arm : even.arms) {
        assert(arm.visits == 2);
    }

    limits.node_limit = arms + 7;
    const FlatMonteCarloOutcome remainder =
        run_flat_monte_carlo(start, std::span<const Position>(history), limits, config, cancel);
    std::uint64_t total = 0;
    std::uint64_t low = UINT64_MAX;
    std::uint64_t high = 0;
    for (const FlatMonteCarloArmStats& arm : remainder.arms) {
        total += arm.visits;
        low = arm.visits < low ? arm.visits : low;
        high = arm.visits > high ? arm.visits : high;
    }
    assert(total == arms + 7);
    assert(high - low <= 1);
}

// {
//   責務: [test_mate_in_one_selected: 1 手で詰ませる手を、終局の +1 報酬で最も高く評価して選ぶことを確かめる],
//   処理: [1: 金を 5b へ動かすと詰みになる局面を作る 2: 探索結果の手の後が先手の勝ちであることを確かめる 3: 詰み手の平均が +1 であることを確かめる]
// }
void test_mate_in_one_selected() {
    // 後手玉 5a、先手金 6c・歩 5c。金を 5b へ動かすと詰み
    const Position mate_position = Position::from_sfen("4k4/9/3GP4/9/9/9/9/9/4K4 b - 1");
    const std::vector<Position> history{mate_position};
    const std::atomic<bool> cancel{false};
    const FlatMonteCarloConfig config;
    SearchLimits limits;
    const FlatMonteCarloOutcome outcome =
        run_flat_monte_carlo(mate_position, std::span<const Position>(history), limits, config, cancel);
    assert(contains_move(generate_legal_moves(mate_position), outcome.result.best_move));
    const TerminalPositionResult after =
        adjudicate_terminal_position(mate_position.after_move(outcome.result.best_move));
    assert(after.loser == Color::White);
    assert(outcome.result.score_cp == 1000);

    // 詰み手の内訳は、全ての rollout が即終局の +1 になる
    const Move mate = find_step(mate_position, 6, 3, 5, 2);
    for (const FlatMonteCarloArmStats& arm : outcome.arms) {
        if (same_move(arm.move, mate)) {
            assert(arm.visits > 0);
            assert(arm.reward_sum == static_cast<double>(arm.visits));
        }
    }
}

// {
//   責務: [test_determinism: 同じ局面・予算・seed では同じ手と同じ内訳になることを確かめる],
//   処理: [1: 同じ設定で 2 回探索する 2: 手・試行数・合計の一致を確かめる 3: seed を変えると内訳が変わることを確かめる]
// }
void test_determinism() {
    const Position start = Position::startpos();
    const std::vector<Position> history{start};
    const std::atomic<bool> cancel{false};
    FlatMonteCarloConfig config;
    config.rollout_cap = 40;
    SearchLimits limits;
    limits.node_limit = 90;
    const FlatMonteCarloOutcome first =
        run_flat_monte_carlo(start, std::span<const Position>(history), limits, config, cancel);
    const FlatMonteCarloOutcome second =
        run_flat_monte_carlo(start, std::span<const Position>(history), limits, config, cancel);
    assert(same_move(first.result.best_move, second.result.best_move));
    assert(first.result.score_cp == second.result.score_cp);
    assert(first.arms.size() == second.arms.size());
    for (std::size_t index = 0; index < first.arms.size(); ++index) {
        assert(first.arms[index].visits == second.arms[index].visits);
        assert(first.arms[index].reward_sum == second.arms[index].reward_sum);
    }

    FlatMonteCarloConfig other = config;
    other.seed = 99;
    const FlatMonteCarloOutcome changed =
        run_flat_monte_carlo(start, std::span<const Position>(history), limits, other, cancel);
    bool differs = false;
    for (std::size_t index = 0; index < first.arms.size(); ++index) {
        differs = differs || first.arms[index].reward_sum != changed.arms[index].reward_sum;
    }
    assert(differs);
}

// {
//   責務: [test_cancel_and_time_fallback: 中断と時間切れで、開始時の合法な fallback を返すことを確かめる],
//   処理: [1: 中断旗を立てて探索し、試行 0 と合法手を確かめる 2: 時間上限 0 で探索し、同じく合法手を確かめる]
// }
void test_cancel_and_time_fallback() {
    const Position start = Position::startpos();
    const std::vector<Position> history{start};
    const FlatMonteCarloConfig config;
    SearchLimits limits;

    const std::atomic<bool> cancelled{true};
    const FlatMonteCarloOutcome cancel_outcome =
        run_flat_monte_carlo(start, std::span<const Position>(history), limits, config, cancelled);
    assert(cancel_outcome.stop == "cancel");
    assert(cancel_outcome.result.nodes == 0);
    assert(contains_move(generate_legal_moves(start), cancel_outcome.result.best_move));

    const std::atomic<bool> running{false};
    limits.time_limit = std::chrono::milliseconds(0);
    const FlatMonteCarloOutcome time_outcome =
        run_flat_monte_carlo(start, std::span<const Position>(history), limits, config, running);
    assert(time_outcome.stop == "time_limit");
    assert(time_outcome.result.nodes == 0);
    assert(contains_move(generate_legal_moves(start), time_outcome.result.best_move));

    // Engine の中断旗も同じ経路で効く
    FlatMonteCarloEngine engine;
    engine.request_cancel();
    assert(engine.cancel_requested());
    SearchLimits node_limits;
    node_limits.node_limit = 10;
    const SearchResult cancelled_result = engine.search(start, node_limits);
    assert(cancelled_result.nodes == 0);
    assert(contains_move(generate_legal_moves(start), cancelled_result.best_move));
    engine.clear_cancel();
    assert(!engine.cancel_requested());
}

// {
//   責務: [test_terminal_and_no_move: 根が終端の局面では指さずに終わり、履歴の不一致と設定の不正を拒否することを確かめる],
//   処理: [1: 詰まされた局面で terminal を返す 2: 履歴の末尾が違う要求を拒否する 3: score_scale_cp が 0 の設定を拒否する]
// }
void test_terminal_and_rejections() {
    // 後手が詰まされている局面（後手番、後手玉 5a が金と歩で詰み）
    const Position mated = Position::from_sfen("4k4/4G4/4P4/9/9/9/9/9/4K4 w - 1");
    const std::vector<Position> history{mated};
    const std::atomic<bool> cancel{false};
    SearchLimits limits;
    const FlatMonteCarloOutcome outcome =
        run_flat_monte_carlo(mated, std::span<const Position>(history), limits, FlatMonteCarloConfig{}, cancel);
    assert(outcome.stop == "terminal");
    assert(outcome.result.nodes == 0);

    const Position start = Position::startpos();
    const std::vector<Position> other_history{mated};
    expect_throws([&] {
        (void)run_flat_monte_carlo(start, std::span<const Position>(other_history), limits, FlatMonteCarloConfig{},
                                   cancel);
    });
    FlatMonteCarloConfig bad;
    bad.score_scale_cp = 0;
    expect_throws([&] { (void)FlatMonteCarloEngine(bad); });
    expect_throws([&] {
        (void)run_flat_monte_carlo(start, std::span<const Position>(std::vector<Position>{start}), limits, bad, cancel);
    });
}

// {
//   責務: [test_rollout_repetition_history: 履歴つき rollout で Core の千日手判定が使われ、合法手と上限内で終わることを確かめる],
//   処理: [1: 玉の往復 12 手で初期局面が 4 回出る履歴を作る 2: Core の千日手判定が Draw であることを確かめる 3: 履歴つき探索が合法手を返すことを確かめる]
// }
void test_rollout_repetition_history() {
    // 先手玉 5i↔5h と後手玉 5a↔5b を 3 回往復すると、初期局面が 4 回出る（連続王手ではない）
    std::vector<Position> history{Position::startpos()};
    for (int cycle = 0; cycle < 3; ++cycle) {
        const Position& b0 = history.back();
        history.push_back(b0.after_move(find_step(b0, 5, 9, 5, 8)));
        const Position& w0 = history.back();
        history.push_back(w0.after_move(find_step(w0, 5, 1, 5, 2)));
        const Position& b1 = history.back();
        history.push_back(b1.after_move(find_step(b1, 5, 8, 5, 9)));
        const Position& w1 = history.back();
        history.push_back(w1.after_move(find_step(w1, 5, 2, 5, 1)));
    }
    assert(history.size() == 13);
    const RepetitionResult repetition = adjudicate_repetition(history);
    assert(repetition.status == RepetitionStatus::Draw);
    assert(repetition_root_reward(repetition.status, Color::Black) == 0.0);

    FlatMonteCarloConfig config;
    config.rollout_cap = 30;
    FlatMonteCarloEngine engine(config);
    SearchLimits limits;
    limits.node_limit = 30;
    const SearchResult result =
        engine.search(SearchRequest{history.back(), limits, SearchHistoryView{std::span<const Position>(history)}});
    assert(contains_move(generate_legal_moves(history.back()), result.best_move));
    assert(result.nodes == 30);
    assert(adjudicate_repetition(history).status == RepetitionStatus::Draw);
}

// {
//   責務: [test_cancel_token: request.cancel と親の取消で合法な手を返して止まることを確かめる（#498）]
// }
void test_cancel_token() {
    const Position start = Position::startpos();
    const std::vector<Move> legal = generate_legal_moves(start);
    const std::vector<Position> history{start};
    FlatMonteCarloEngine engine;
    assert(engine.cancel_aware());

    // 開始前に親が取り消されていれば、試行せず合法な fallback を返す
    CancelSource parent;
    const CancelSource child(parent.token());
    parent.request_cancel();
    const SearchRequest cancelled{start, SearchLimits{}, SearchHistoryView{history}, child.token()};
    const SearchResult result = engine.search(cancelled);
    assert(result.nodes == 0);
    assert(result.action == EngineAction::Move);
    assert(contains_move(legal, result.best_move));
    assert(result.info.find("stop=cancel") != std::string::npos);

    // 取消は呼び出しごと。取り消されていない token の次の探索は通常どおり進む
    SearchLimits small{};
    small.node_limit = 2;
    const SearchRequest fresh{start, small, SearchHistoryView{history}, CancelSource{}.token()};
    assert(engine.search(fresh).nodes == 2);

    // 別スレッドの取消で、実質終わらない予算の探索が止まる
    CancelSource source;
    SearchLimits huge{};
    huge.node_limit = UINT64_MAX;
    const SearchRequest running{start, huge, SearchHistoryView{history}, source.token()};
    std::thread canceller([&source] { source.request_cancel(); });
    const SearchResult stopped = engine.search(running);
    canceller.join();
    assert(contains_move(legal, stopped.best_move));
    assert(stopped.info.find("stop=cancel") != std::string::npos);
}

} // namespace

int main() {
    test_default_preset();
    test_terminal_sign();
    test_static_value_perspective();
    test_round_robin_equality();
    test_mate_in_one_selected();
    test_determinism();
    test_cancel_and_time_fallback();
    test_cancel_token();
    test_terminal_and_rejections();
    test_rollout_repetition_history();
    return 0;
}
