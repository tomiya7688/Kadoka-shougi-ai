#undef NDEBUG
#include "kadoka/movegen.hpp"
#include "kadoka/repetition.hpp"
#include "kadoka/thompson/thompson_engine.hpp"
#include "kadoka/thompson/thompson_league.hpp"
#include "kadoka/thompson/thompson_sampling.hpp"

#include <atomic>
#include <cassert>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

using namespace kadoka::shogi;
using namespace kadoka::shogi::thompson;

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
//   責務: [test_beta_update: 分数更新と事後平均、試行数を確かめる],
//   処理: [1: 報酬 0.25 を与える] [2: α・β・試行数・平均を確かめる]
// }
void test_beta_update() {
    ThompsonSelector selector(2, 7);
    selector.update(0, 0.25);
    const BetaPosterior& arm = selector.posterior(0);
    assert(std::abs(arm.alpha - 1.25) < 1e-12);
    assert(std::abs(arm.beta - 1.75) < 1e-12);
    assert(arm.trials == 1);
    assert(std::abs(arm.mean() - 1.25 / 3.0) < 1e-12);
    // 未更新の候補は事前分布のまま
    assert(selector.posterior(1).trials == 0);
    assert(std::abs(selector.posterior(1).mean() - 0.5) < 1e-12);
}

// {
//   責務: [test_rejects_invalid_input: 不正な引数を拒否し、状態を変えないことを確かめる],
//   処理: [1: 空の候補 2: 範囲外の添字 3: NaN と範囲外の報酬を試す]
// }
void test_rejects_invalid_input() {
    expect_throws([] { ThompsonSelector empty(0, 1); });
    ThompsonSelector selector(2, 1);
    expect_throws([&] { selector.update(2, 0.5); });
    expect_throws([&] { selector.update(0, std::nan("")); });
    expect_throws([&] { selector.update(0, 1.5); });
    expect_throws([&] { selector.update(0, -0.1); });
    expect_throws([&] { static_cast<void>(selector.posterior(2)); });
    // 拒否された更新は事後分布を変えない
    assert(selector.posterior(0).trials == 0);
    assert(selector.posterior(0).alpha == 1.0);
}

// {
//   責務: [test_unvisited_arms_are_not_final: 未試行の候補は最終手に選ばれないことを確かめる],
//   処理: [1: 試行が無いとき空 2: 1 つだけ試行したらその候補を返す]
// }
void test_unvisited_arms_are_not_final() {
    ThompsonSelector selector(3, 3);
    assert(!selector.best_mean_arm().has_value());
    selector.update(1, 0.0);
    // 未試行の候補（事後平均 0.5）は対象外なので、試行済みの候補 1 だけが選ばれる
    const std::optional<std::size_t> best = selector.best_mean_arm();
    assert(best.has_value());
    assert(*best == 1);
}

// {
//   責務: [test_synthetic_fixture_finds_best_arm: 合成 fixture で最良の候補が事後平均最大になることを確かめる],
//   処理: [1: 候補 2 だけ常に勝つ 2: 候補 0・1 は常に負ける 3: 試行を繰り返す 4: 事後平均最大と選択頻度を確かめる]
// }
void test_synthetic_fixture_finds_best_arm() {
    ThompsonSelector selector(3, 11);
    std::size_t picked_best = 0;
    const int rounds = 600;
    for (int round = 0; round < rounds; ++round) {
        const std::size_t arm = selector.select_arm();
        selector.update(arm, arm == 2 ? 1.0 : 0.0);
        if (arm == 2) {
            ++picked_best;
        }
    }
    const std::optional<std::size_t> best = selector.best_mean_arm();
    assert(best.has_value());
    assert(*best == 2);
    // 最良の候補は後半に選ばれやすくなるため、全体の半分以上を占めるはず
    assert(picked_best > static_cast<std::size_t>(rounds / 2));
}

// {
//   責務: [test_seed_is_deterministic: 同じ seed と同じ報酬なら同じ選択列になり、違う seed では違う列になることを確かめる],
//   処理: [1: seed 5 を 2 回、seed 6 を 1 回使う 2: 選択列を比べる]
// }
void test_seed_is_deterministic() {
    auto run = [](std::uint64_t seed) {
        ThompsonSelector selector(4, seed);
        std::vector<std::size_t> picks;
        for (int round = 0; round < 50; ++round) {
            const std::size_t arm = selector.select_arm();
            picks.push_back(arm);
            selector.update(arm, (arm % 2 == 0) ? 0.75 : 0.25);
        }
        return picks;
    };
    const std::vector<std::size_t> first = run(5);
    const std::vector<std::size_t> second = run(5);
    const std::vector<std::size_t> other = run(6);
    assert(first == second);
    assert(first != other);
}

// {
//   責務: [test_beta_sampler_mean: Beta サンプラの平均が理論値に近いことを確かめる],
//   処理: [1: Beta(2,5) から 20000 個引く 2: 平均が 2/7 に近く、各値が [0,1] にあることを確かめる]
// }
void test_beta_sampler_mean() {
    DeterministicRng rng(9);
    double sum = 0.0;
    const int count = 20000;
    for (int index = 0; index < count; ++index) {
        const double value = rng.next_beta(2.0, 5.0);
        assert(value >= 0.0 && value <= 1.0);
        sum += value;
    }
    const double expected = 2.0 / 7.0;
    assert(std::abs(sum / count - expected) < 0.01);
    expect_throws([&] { static_cast<void>(rng.next_beta(0.5, 1.0)); });
    expect_throws([&] { static_cast<void>(rng.next_index(0)); });
}

// {
//   責務: [test_root_reward_perspective: 根視点の報酬と符号反転を確かめる],
//   処理: [1: 勝敗と引分の組み合わせを作る 2: 根の手番を変えると報酬が 1 - r になることを確かめる]
// }
void test_root_reward_perspective() {
    TerminalPositionResult black_wins;
    black_wins.status = TerminalPositionStatus::Checkmate;
    black_wins.winner = Color::Black;
    black_wins.loser = Color::White;

    assert(root_reward(black_wins, Color::Black) == 1.0);
    assert(root_reward(black_wins, Color::White) == 0.0);

    TerminalPositionResult white_no_moves;
    white_no_moves.status = TerminalPositionStatus::NoLegalMoves;
    white_no_moves.loser = Color::White;
    assert(root_reward(white_no_moves, Color::White) == 0.0);
    assert(root_reward(white_no_moves, Color::Black) == 1.0);

    TerminalPositionResult draw;
    assert(root_reward(draw, Color::Black) == 0.5);
    assert(root_reward(draw, Color::White) == 0.5);

    // 根の手番を入れ替えると、勝敗のある終端の報酬は 1 - r になる
    assert(std::abs(root_reward(black_wins, Color::Black) + root_reward(black_wins, Color::White) - 1.0) < 1e-12);
}

// {
//   責務: [test_engine_returns_legal_move_with_budget: 合法手を返し、rollout 数が node_limit に一致し、同じ入力で同じ結果になることを確かめる],
//   処理: [1: 初期局面で node_limit 40 を 2 回呼ぶ 2: 合法性・rollout 数・決定性を確かめる]
// }
void test_engine_returns_legal_move_with_budget() {
    ThompsonEngineConfig config;
    config.max_rollout_plies = 40;
    ThompsonSamplingEngine engine(config);
    assert(engine.name() == "pure_thompson_sampling");

    const Position start = Position::startpos();
    const std::vector<Move> legal = generate_legal_moves(start);
    SearchLimits limits;
    limits.node_limit = 40;

    const SearchResult first = engine.search(start, limits);
    const SearchResult second = engine.search(start, limits);
    assert(contains_move(legal, first.best_move));
    assert(first.nodes == 40);
    assert(same_move(first.best_move, second.best_move));
    assert(first.score_cp == second.score_cp);
    assert(first.info == second.info);
}

// {
//   責務: [test_engine_time_limit_falls_back: 時間上限が 0 のとき rollout せず、最初の合法手を返すことを確かめる],
//   処理: [1: time_limit を 0 にして探索する 2: nodes が 0 で、先頭の合法手が返ることを確かめる]
// }
void test_engine_time_limit_falls_back() {
    ThompsonSamplingEngine engine;
    const Position start = Position::startpos();
    const std::vector<Move> legal = generate_legal_moves(start);
    SearchLimits limits;
    limits.time_limit = std::chrono::milliseconds(0);
    const SearchResult result = engine.search(start, limits);
    assert(result.nodes == 0);
    assert(same_move(result.best_move, legal.front()));
    assert(result.info.find("stop=time_limit") != std::string::npos);
}

// {
//   責務: [test_fixed_seed_short_game: 固定 seed の短い対局で、全手が合法であることを確かめる],
//   処理: [1: 初期局面から先後同じ設定で 16 手進める 2: 各手が合法手に含まれることを確かめる]
// }
void test_fixed_seed_short_game() {
    ThompsonEngineConfig config;
    config.max_rollout_plies = 30;
    ThompsonSamplingEngine black_engine(config);
    config.seed = 2;
    ThompsonSamplingEngine white_engine(config);

    Position current = Position::startpos();
    SearchLimits limits;
    limits.node_limit = 12;
    for (int ply = 0; ply < 16; ++ply) {
        const std::vector<Move> legal = generate_legal_moves(current);
        assert(!legal.empty());
        const SearchResult result = (current.side_to_move() == Color::Black) ? black_engine.search(current, limits)
                                                                             : white_engine.search(current, limits);
        assert(contains_move(legal, result.best_move));
        current = current.after_move(result.best_move);
    }
}

// {
//   責務: [test_cancel_api: 中断旗で探索が打ち切られ、取り消すと再開できることを確かめる],
//   処理: [1: 旗を立てて探索し stop=cancel と合法 fallback を確かめる 2: 取り消して通常探索に戻ることを確かめる]
// }
void test_cancel_api() {
    ThompsonSamplingEngine engine;
    const Position start = Position::startpos();
    SearchLimits limits;
    limits.node_limit = 10;
    assert(!engine.cancel_requested());
    engine.request_cancel();
    assert(engine.cancel_requested());
    const SearchResult cancelled = engine.search(start, limits);
    assert(cancelled.info.find("stop=cancel") != std::string::npos);
    assert(cancelled.nodes == 0);
    assert(contains_move(generate_legal_moves(start), cancelled.best_move));
    engine.clear_cancel();
    const SearchResult resumed = engine.search(start, limits);
    assert(resumed.info.find("stop=node_limit") != std::string::npos);
    assert(resumed.nodes == 10);
}

// {
//   責務: [test_history_request: 履歴つき探索の検証と、depth_limit が結果へ影響しないことを確かめる],
//   処理: [1: 履歴が空・末尾不一致で例外 2: 正しい履歴で履歴なしと同じ手 3: depth_limit を変えても同じ手]
// }
void test_history_request() {
    ThompsonEngineConfig config;
    config.max_rollout_plies = 40;
    ThompsonSamplingEngine engine(config);
    assert(engine.history_aware());
    const Position start = Position::startpos();
    const Position moved = start.after_move(generate_legal_moves(start).front());
    SearchLimits limits;
    limits.node_limit = 20;

    expect_throws([&] { (void)engine.search(SearchRequest{start, limits, {}}); });
    const Position wrong[1] = {moved};
    expect_throws([&] {
        (void)engine.search(SearchRequest{start, limits, SearchHistoryView{std::span<const Position>(wrong, 1)}});
    });

    const Position right[1] = {start};
    const SearchResult with_history =
        engine.search(SearchRequest{start, limits, SearchHistoryView{std::span<const Position>(right, 1)}});
    const SearchResult without_history = engine.search(start, limits);
    assert(same_move(with_history.best_move, without_history.best_move));

    SearchLimits deep = limits;
    deep.depth_limit = 1;
    assert(same_move(engine.search(start, deep).best_move, without_history.best_move));
}

// {
//   責務: [test_rollout_repetition_history: 履歴つき rollout が千日手判定を通っても合法手と上限内で終わることを確かめる],
//   処理: [1: 初期局面の履歴を作る 2: 履歴つきで探索し合法手と試行数を確かめる 3: Core の千日手判定が履歴で動くことを確かめる]
// }
void test_rollout_repetition_history() {
    // 初期局面だけの履歴から、rollout が履歴を伸ばして千日手判定を通ることを確かめる
    std::vector<Position> history{Position::startpos()};
    ThompsonEngineConfig config;
    config.max_rollout_plies = 60;
    ThompsonSamplingEngine engine(config);
    SearchLimits limits;
    limits.node_limit = 30;
    const SearchResult result =
        engine.search(SearchRequest{history.back(), limits, SearchHistoryView{std::span<const Position>(history)}});
    assert(contains_move(generate_legal_moves(history.back()), result.best_move));
    assert(result.nodes == 30);
    assert(adjudicate_repetition(history).status == RepetitionStatus::None);
}

// {
//   責務: [test_registry_registration: Registry への登録、config hash、重複登録の拒否を確かめる],
//   処理: [1: 登録して ID を検索 2: 設定を変えると hash と ID が変わる 3: 同じ設定の再登録が例外]
// }
void test_registry_registration() {
    kadoka::best::ParticipantRegistry registry;
    const kadoka::best::Participant registered = register_thompson_participant(registry);
    assert(registered.family == "pure_thompson_sampling");
    assert(registered.model_id == "pure_thompson_sampling");
    assert(registered.id.value.rfind("sha256:", 0) == 0);
    assert(registry.find(registered.id) != nullptr);
    assert(make_thompson_participant().id == registered.id);

    ThompsonEngineConfig other;
    other.seed = 99;
    const kadoka::best::Participant different = make_thompson_participant(other);
    assert(different.search_config_hash != registered.search_config_hash);
    assert(!(different.id == registered.id));
    assert(kadoka::best::validate_participant(registered).empty());

    expect_throws([&] { (void)register_thompson_participant(registry); });
}

// {
//   責務: [test_league_harness: ai_league の計画どおりに 2 個体が対局し、不正手が 0 であることを確かめる],
//   処理: [1: seed の違う 2 個体を登録 2: 往復 2 局を短い上限で対局 3: ログと不正手 0 を確かめる]
// }
void test_league_harness() {
    ThompsonEngineConfig first_config;
    first_config.max_rollout_plies = 20;
    ThompsonEngineConfig second_config = first_config;
    second_config.seed = 7;
    ThompsonSamplingEngine first(first_config);
    ThompsonSamplingEngine second(second_config);
    const std::vector<LeagueEntrant> entrants{{make_thompson_participant(first_config), &first},
                                              {make_thompson_participant(second_config), &second}};
    kadoka::shogi::runtime::MatchLimits limits;
    limits.black_search.node_limit = 6;
    limits.white_search.node_limit = 6;
    limits.max_plies = 12;
    const LeagueRun run =
        run_thompson_league(entrants, kadoka::league::SchedulerOptions{}, limits, Position::startpos());
    assert(run.games.size() == 2);
    assert(run.registry_text.find("pure_thompson_sampling") != std::string::npos);
    for (const LeagueGameLog& game : run.games) {
        assert(game.black_illegal == 0 && game.white_illegal == 0);
        assert(game.plies > 0);
    }
    expect_throws([&] { (void)run_thompson_league({entrants.front()}, {}, limits, Position::startpos()); });
}

// {
//   責務: [cycle_history: 4 手の往復を指定回数くり返した局面履歴を作る],
//   引数: [sfen: 開始局面] [cycle: 往復の 4 手] [repeats: くり返し回数],
//   戻り値: [開始局面を含む時系列の局面列]
// }
std::vector<Position> cycle_history(const char* sfen, const std::vector<Move>& cycle, int repeats) {
    std::vector<Position> history{Position::from_sfen(sfen)};
    for (int repeat = 0; repeat < repeats; ++repeat) {
        for (const Move& move : cycle) {
            history.push_back(history.back().after_move(move));
        }
    }
    return history;
}

// {
//   責務: [rollout_once: 上限・中断を指定して rollout を 1 回実行する],
//   引数: [history: 局面履歴] [root: 根の手番] [max_plies: 最大手数] [cancelled: 中断旗] [limit: 時間上限],
//   戻り値: [rollout の結果]
// }
RolloutResult rollout_once(std::vector<Position> history, Color root, std::uint32_t max_plies, bool cancelled = false,
                           std::optional<std::chrono::milliseconds> limit = std::nullopt) {
    DeterministicRng rng(1);
    const std::atomic<bool> cancel{cancelled};
    return run_rollout(history, root, rng, max_plies, cancel, std::chrono::steady_clock::now(), limit);
}

// {
//   責務: [test_rollout_repetition_outcomes: 千日手は真の引き分け、連続王手は反則側の負けになることを先後両方で確かめる],
//   処理: [1: 3 往復した履歴を作る 2: 最大手数 0 でも打ち切りより千日手を優先することを確かめる]
// }
void test_rollout_repetition_outcomes() {
    const auto draw = cycle_history("4k4/9/9/9/9/9/9/9/4K4 b - 1",
                                    {Move{Square{5, 9}, Square{4, 9}, PieceType::None, false},
                                     Move{Square{5, 1}, Square{4, 1}, PieceType::None, false},
                                     Move{Square{4, 9}, Square{5, 9}, PieceType::None, false},
                                     Move{Square{4, 1}, Square{5, 1}, PieceType::None, false}},
                                    3);
    assert(rollout_once(draw, Color::Black, 0).outcome == RolloutOutcome::Draw);

    const auto black_checks = cycle_history("4k4/5R3/9/9/9/9/9/9/K8 b - 1",
                                            {Move{Square{4, 2}, Square{5, 2}, PieceType::None, false},
                                             Move{Square{5, 1}, Square{4, 1}, PieceType::None, false},
                                             Move{Square{5, 2}, Square{4, 2}, PieceType::None, false},
                                             Move{Square{4, 1}, Square{5, 1}, PieceType::None, false}},
                                            3);
    assert(rollout_once(black_checks, Color::Black, 0).outcome == RolloutOutcome::Loss);
    assert(rollout_once(black_checks, Color::White, 0).outcome == RolloutOutcome::Win);

    const auto white_checks = cycle_history("k8/9/9/9/9/9/9/5r3/4K4 w - 1",
                                            {Move{Square{4, 8}, Square{5, 8}, PieceType::None, false},
                                             Move{Square{5, 9}, Square{4, 9}, PieceType::None, false},
                                             Move{Square{5, 8}, Square{4, 8}, PieceType::None, false},
                                             Move{Square{4, 9}, Square{5, 9}, PieceType::None, false}},
                                            3);
    assert(rollout_once(white_checks, Color::White, 0).outcome == RolloutOutcome::Loss);
    assert(rollout_once(white_checks, Color::Black, 0).outcome == RolloutOutcome::Win);
}

// {
//   責務: [test_rollout_limit_and_interrupt: 打ち切り・詰み・中断旗・時間上限が別の終わり方になることを確かめる],
//   処理: [1: 初期局面の打ち切り 2: 最後の手で詰む局面 3: 中断旗と時間上限 0]
// }
void test_rollout_limit_and_interrupt() {
    const std::vector<Position> start{Position::startpos()};
    const RolloutResult limited = rollout_once(start, Color::Black, 3);
    assert(limited.outcome == RolloutOutcome::PlyLimit && limited.plies == 3);

    // 後手玉が詰んでいる局面は、最大手数 0 でも打ち切りにしない
    const std::vector<Position> mate{Position::from_sfen("4k4/4G4/4P4/9/9/9/9/9/4K4 w - 1")};
    assert(rollout_once(mate, Color::Black, 0).outcome == RolloutOutcome::Win);
    assert(rollout_once(mate, Color::White, 0).outcome == RolloutOutcome::Loss);

    assert(rollout_once(start, Color::Black, 3, true).outcome == RolloutOutcome::Cancelled);
    assert(rollout_once(start, Color::Black, 3, false, std::chrono::milliseconds(0)).outcome ==
           RolloutOutcome::TimeLimit);
    expect_throws([] { (void)rollout_once({}, Color::Black, 3); });
}

// {
//   責務: [test_learning_reward: 方式ごとの報酬と、中断が更新されないことを確かめる]
// }
void test_learning_reward() {
    for (const TruncationPolicy policy : {TruncationPolicy::Half, TruncationPolicy::Exclude,
                                          TruncationPolicy::Pessimistic, TruncationPolicy::Optimistic}) {
        assert(learning_reward(RolloutOutcome::Win, policy) == 1.0);
        assert(learning_reward(RolloutOutcome::Loss, policy) == 0.0);
        assert(learning_reward(RolloutOutcome::Draw, policy) == 0.5);
        assert(!learning_reward(RolloutOutcome::TimeLimit, policy));
        assert(!learning_reward(RolloutOutcome::Cancelled, policy));
    }
    assert(learning_reward(RolloutOutcome::PlyLimit, TruncationPolicy::Half) == 0.5);
    assert(!learning_reward(RolloutOutcome::PlyLimit, TruncationPolicy::Exclude));
    assert(learning_reward(RolloutOutcome::PlyLimit, TruncationPolicy::Pessimistic) == 0.0);
    assert(learning_reward(RolloutOutcome::PlyLimit, TruncationPolicy::Optimistic) == 1.0);
}

// {
//   責務: [test_search_report: 候補別の内訳と事後分布が方式どおりで、固定 seed で再現することを確かめる],
//   処理: [1: 最大手数 0 で全 rollout を打ち切る 2: 方式ごとの事後分布と別参加者の ID を確かめる]
// }
void test_search_report() {
    const Position start = Position::startpos();
    const Position history[1] = {start};
    const SearchHistoryView view{std::span<const Position>(history, 1)};
    SearchLimits limits;
    limits.node_limit = 40;
    for (const TruncationPolicy policy : {TruncationPolicy::Half, TruncationPolicy::Exclude,
                                          TruncationPolicy::Pessimistic, TruncationPolicy::Optimistic}) {
        ThompsonEngineConfig config;
        config.max_rollout_plies = 0;
        config.truncation = policy;
        ThompsonSamplingEngine engine(config);
        const ThompsonReport report = engine.search_report(SearchRequest{start, limits, view});
        std::uint64_t attempts = 0;
        std::uint64_t updates = 0;
        for (const ArmStats& arm : report.arms) {
            attempts += arm.attempts();
            updates += arm.posterior.trials;
            assert(arm.ply_limits == arm.attempts());
            assert(arm.draws == 0);
            if (policy == TruncationPolicy::Half) {
                assert(arm.posterior.alpha == arm.posterior.beta);
            }
        }
        assert(attempts == 40 && report.result.nodes == 40);
        assert(updates == (policy == TruncationPolicy::Exclude ? 0U : 40U));
        assert(report.result.info.find("draws=0 ply_limit=40") != std::string::npos);
        if (policy == TruncationPolicy::Exclude) {
            // 完了した rollout が無ければ合法 fallback のままにする
            assert(same_move(report.result.best_move, generate_legal_moves(start).front()));
            assert(report.result.score_cp == 0);
        }
        const ThompsonReport again = engine.search_report(SearchRequest{start, limits, view});
        assert(again.result.info == report.result.info);
        assert(same_move(again.result.best_move, report.result.best_move));
        if (policy != TruncationPolicy::Half) {
            assert(!(make_thompson_participant(config).id == make_thompson_participant().id));
        }
    }
}

} // namespace

int main() {
    test_beta_update();
    test_rejects_invalid_input();
    test_unvisited_arms_are_not_final();
    test_synthetic_fixture_finds_best_arm();
    test_seed_is_deterministic();
    test_beta_sampler_mean();
    test_root_reward_perspective();
    test_engine_returns_legal_move_with_budget();
    test_engine_time_limit_falls_back();
    test_fixed_seed_short_game();
    test_cancel_api();
    test_history_request();
    test_rollout_repetition_history();
    test_registry_registration();
    test_league_harness();
    test_rollout_repetition_outcomes();
    test_rollout_limit_and_interrupt();
    test_learning_reward();
    test_search_report();
    return 0;
}
