#undef NDEBUG
#include "kadoka/movegen.hpp"
#include "kadoka/repetition.hpp"
#include "kadoka/thompson/thompson_engine.hpp"
#include "kadoka/thompson/thompson_league.hpp"
#include "kadoka/thompson/thompson_sampling.hpp"
#include "kadoka/usi.hpp"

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
//   責務: [test_record_outcomes: 結果の種類ごとに件数と事後分布が規則どおり変わり、中断は集計しないことを確かめる（#541）],
//   処理: [1: 完了・未完了・中断を record で数える 2: 件数・α・β・下界・上界を確かめる 3: 範囲外の添字を拒否する]
// }
void test_record_outcomes() {
    ThompsonSelector selector(2, 3);
    selector.record(0, RolloutOutcome::Win, IncompletePolicy::NeutralHalf);
    selector.record(0, RolloutOutcome::TrueDraw, IncompletePolicy::NeutralHalf);
    selector.record(0, RolloutOutcome::Truncated, IncompletePolicy::NeutralHalf);
    selector.record(0, RolloutOutcome::Undetermined, IncompletePolicy::NeutralHalf);
    selector.record(0, RolloutOutcome::Cancelled, IncompletePolicy::NeutralHalf);

    const ArmTally& counts = selector.tally(0);
    assert(counts.wins == 1 && counts.true_draws == 1 && counts.truncated == 1 && counts.undetermined == 1);
    assert(counts.cancelled == 1);
    assert(counts.completed() == 2 && counts.incomplete() == 2);
    // Win は α に 1、TrueDraw と未完了 2 件は 0.5 ずつ（NeutralHalf）。中断は更新しない
    assert(std::abs(selector.posterior(0).alpha - 3.5) < 1e-12);
    assert(std::abs(selector.posterior(0).beta - 2.5) < 1e-12);
    assert(selector.posterior(0).trials == 4);
    // 下界は未完了を 0、上界は 1 とした平均。中断は分母にも入れない
    const std::optional<ValueBounds> bounds = selector.value_bounds(0);
    assert(bounds.has_value());
    assert(std::abs(bounds->lower - 1.5 / 4.0) < 1e-12);
    assert(std::abs(bounds->upper - 3.5 / 4.0) < 1e-12);

    // 試行の無い候補は件数 0、下界上界なし、事後分布は初期値のまま
    assert(selector.tally(1).selected == 0 && selector.tally(1).completed() == 0);
    assert(!selector.value_bounds(1).has_value());
    assert(selector.posterior(1).trials == 0);

    bool rejected = false;
    try {
        selector.record(2, RolloutOutcome::Win, IncompletePolicy::NeutralHalf);
    } catch (const std::out_of_range&) {
        rejected = true;
    }
    assert(rejected);
    rejected = false;
    try {
        (void)selector.tally(2);
    } catch (const std::out_of_range&) {
        rejected = true;
    }
    assert(rejected);
}

// {
//   責務: [test_exclude_policy: Exclude では未完了を事後分布へ入れず、完了した結果だけで更新することを確かめる（#541）],
//   処理: [1: 未完了だけを記録し、更新と最終候補の対象外を確かめる 2: 完了を 1 件足し、事後分布と下界上界を確かめる]
// }
void test_exclude_policy() {
    ThompsonSelector selector(2, 5);
    selector.record(1, RolloutOutcome::Truncated, IncompletePolicy::Exclude);
    assert(selector.tally(1).truncated == 1);
    assert(selector.posterior(1).trials == 0);
    assert(std::abs(selector.posterior(1).alpha - 1.0) < 1e-12);
    assert(std::abs(selector.posterior(1).beta - 1.0) < 1e-12);
    assert(!selector.best_mean_arm().has_value());

    selector.record(1, RolloutOutcome::Win, IncompletePolicy::Exclude);
    assert(selector.posterior(1).trials == 1);
    assert(std::abs(selector.posterior(1).alpha - 2.0) < 1e-12);
    assert(std::abs(selector.posterior(1).beta - 1.0) < 1e-12);
    assert(selector.best_mean_arm().has_value() && *selector.best_mean_arm() == 1);
    // 完了 1 件（勝ち）と未完了 1 件の下界 0.5、上界 1.0
    const std::optional<ValueBounds> bounds = selector.value_bounds(1);
    assert(bounds.has_value());
    assert(std::abs(bounds->lower - 0.5) < 1e-12);
    assert(std::abs(bounds->upper - 1.0) < 1e-12);
}

// {
//   責務: [test_selection_counts: select_arm の選択回数が候補別に数えられ、合計が選択回数に一致することを確かめる（#541）],
//   処理: [1: 3 候補で 30 回選ぶ 2: 候補別の selected の合計を確かめる]
// }
void test_selection_counts() {
    ThompsonSelector selector(3, 9);
    for (int round = 0; round < 30; ++round) {
        (void)selector.select_arm();
    }
    std::uint64_t total = 0;
    for (std::size_t arm = 0; arm < 3; ++arm) {
        total += selector.tally(arm).selected;
    }
    assert(total == 30);
    // 選ぶだけでは事後分布は変わらない
    assert(selector.posterior(0).trials == 0 && selector.posterior(1).trials == 0);
}

// {
//   責務: [test_truncation_policies: 最大手数の打ち切りを真の引分にせず、既定の対照と Exclude の違いを確かめる（#541）],
//   処理: [1: max_rollout_plies 0 で全 rollout を打ち切る 2: NeutralHalf では 0.5 補完で更新し、下界 0・上界 1 を持つ 3: Exclude では更新せず既定の手を返す]
// }
void test_truncation_policies() {
    ThompsonEngineConfig config;
    config.max_rollout_plies = 0;
    SearchLimits limits;
    limits.node_limit = 20;
    std::vector<Position> history{Position::startpos()};
    const SearchRequest request{history.back(), limits, SearchHistoryView{std::span<const Position>(history)}};

    // 既定の対照（NeutralHalf）: 20 回の打ち切りは 0.5 補完として 10 の更新になる
    ThompsonSamplingEngine neutral(config);
    const ThompsonSearchReport neutral_report = neutral.search_report(request);
    assert(neutral_report.result.nodes == 20);
    double total_alpha_gain = 0.0;
    std::uint64_t total_truncated = 0;
    std::uint64_t total_trials = 0;
    double total_selection = 0.0;
    for (const ArmReport& arm : neutral_report.arms) {
        total_alpha_gain += arm.alpha - 1.0;
        total_truncated += arm.tally.truncated;
        total_trials += arm.tally.selected;
        total_selection += arm.selection_share;
        assert(arm.tally.true_draws == 0 && arm.tally.wins == 0 && arm.tally.losses == 0);
        if (arm.tally.selected > 0) {
            // 完了は無く、打ち切りだけなので下界 0・上界 1、完了率 0、打ち切り率 1
            assert(arm.bounds.has_value());
            assert(std::abs(arm.bounds->lower) < 1e-12 && std::abs(arm.bounds->upper - 1.0) < 1e-12);
            assert(arm.completion_rate.has_value() && std::abs(*arm.completion_rate) < 1e-12);
            assert(arm.truncation_rate.has_value() && std::abs(*arm.truncation_rate - 1.0) < 1e-12);
        }
    }
    assert(total_truncated == 20);
    assert(total_trials == 20);
    assert(std::abs(total_alpha_gain - 10.0) < 1e-9);
    assert(std::abs(total_selection - 1.0) < 1e-9);

    // Exclude: 打ち切りは更新に使わず、試行済みの候補が無いので fallback の先頭手を返す
    config.incomplete_policy = IncompletePolicy::Exclude;
    ThompsonSamplingEngine exclude(config);
    const ThompsonSearchReport exclude_report = exclude.search_report(request);
    assert(exclude_report.result.nodes == 20);
    assert(exclude_report.result.info.find("trials=20") != std::string::npos);
    for (const ArmReport& arm : exclude_report.arms) {
        assert(arm.alpha == 1.0 && arm.beta == 1.0);
        assert(!arm.bounds || arm.tally.selected > 0);
    }
    const std::vector<Move> legal = generate_legal_moves(history.back());
    assert(same_move(exclude_report.result.best_move, legal.front()));
    assert(exclude_report.result.score_cp == 0);
}

// {
//   責務: [test_repetition_counts_as_true_draw: Core の千日手判定が出た rollout を真の引分として数え、打ち切りとは別にすることを確かめる（#541）],
//   処理: [1: 玉の往復で 4 回目の同一局面の履歴を作る 2: 千日手判定が引分であることを確かめる 3: 探索報告で真の引分の件数を確かめる]
// }
void test_repetition_counts_as_true_draw() {
    std::vector<Position> history{Position::startpos()};
    const char* cycle[4] = {"5i5h", "5a5b", "5h5i", "5b5a"};
    for (int round = 0; round < 3; ++round) {
        for (const char* text : cycle) {
            const std::optional<Move> move = move_from_usi(history.back(), text);
            assert(move.has_value());
            history.push_back(history.back().after_move(*move));
        }
    }
    assert(history.size() == 13);
    assert(adjudicate_repetition(history).status == RepetitionStatus::Draw);

    // 根から 5i5h を指すと 4 回目の同一局面になる。その候補の rollout は千日手の引分になる
    const std::optional<Move> repeating_move = move_from_usi(history.back(), "5i5h");
    assert(repeating_move.has_value());

    ThompsonEngineConfig config;
    config.max_rollout_plies = 50;
    ThompsonSamplingEngine engine(config);
    SearchLimits limits;
    limits.node_limit = 400;
    const ThompsonSearchReport report = engine.search_report(
        SearchRequest{history.back(), limits, SearchHistoryView{std::span<const Position>(history)}});
    assert(report.result.nodes == 400);
    bool found = false;
    for (const ArmReport& arm : report.arms) {
        if (!same_move(arm.move, *repeating_move)) {
            continue;
        }
        found = true;
        // 千日手の候補は選ばれた回数のすべてが真の引分で、打ち切りには入らない
        assert(arm.tally.selected > 0);
        assert(arm.tally.true_draws == arm.tally.selected);
        assert(arm.tally.truncated == 0 && arm.tally.undetermined == 0);
    }
    assert(found);
    assert(contains_move(generate_legal_moves(history.back()), report.result.best_move));
}

// {
//   責務: [test_cancel_leaves_no_record: 中断された探索は件数も事後分布も残さないことを確かめる（#541）],
//   処理: [1: 中断旗を立てて探索する 2: 件数が 0、事後分布が初期値のままであることを確かめる 3: 旗を下ろす]
// }
void test_cancel_leaves_no_record() {
    ThompsonSamplingEngine engine;
    engine.request_cancel();
    SearchLimits limits;
    limits.node_limit = 10;
    std::vector<Position> history{Position::startpos()};
    const ThompsonSearchReport report = engine.search_report(
        SearchRequest{history.back(), limits, SearchHistoryView{std::span<const Position>(history)}});
    assert(report.result.info.find("stop=cancel") != std::string::npos);
    assert(report.result.nodes == 0);
    for (const ArmReport& arm : report.arms) {
        assert(arm.tally.selected == 0 && arm.tally.cancelled == 0 && arm.tally.completed() == 0);
        assert(arm.alpha == 1.0 && arm.beta == 1.0);
        assert(!arm.bounds.has_value());
    }
    engine.clear_cancel();
}

// {
//   責務: [test_report_is_reproducible: 同じ設定と seed なら候補別の報告も同じになることを確かめる（#541）],
//   処理: [1: 同じ入力で 2 回探索する 2: 件数・事後分布・下界上界の一致を確かめる]
// }
void test_report_is_reproducible() {
    ThompsonEngineConfig config;
    config.max_rollout_plies = 30;
    SearchLimits limits;
    limits.node_limit = 40;
    std::vector<Position> history{Position::startpos()};
    const SearchRequest request{history.back(), limits, SearchHistoryView{std::span<const Position>(history)}};
    ThompsonSamplingEngine first_engine(config);
    ThompsonSamplingEngine second_engine(config);
    const ThompsonSearchReport first = first_engine.search_report(request);
    const ThompsonSearchReport second = second_engine.search_report(request);
    assert(first.result.info == second.result.info);
    assert(first.arms.size() == second.arms.size());
    for (std::size_t index = 0; index < first.arms.size(); ++index) {
        const ArmReport& lhs = first.arms[index];
        const ArmReport& rhs = second.arms[index];
        assert(lhs.tally.selected == rhs.tally.selected);
        assert(lhs.tally.wins == rhs.tally.wins && lhs.tally.losses == rhs.tally.losses);
        assert(lhs.tally.true_draws == rhs.tally.true_draws && lhs.tally.truncated == rhs.tally.truncated);
        assert(lhs.alpha == rhs.alpha && lhs.beta == rhs.beta);
        assert(lhs.bounds.has_value() == rhs.bounds.has_value());
        if (lhs.bounds) {
            assert(lhs.bounds->lower == rhs.bounds->lower && lhs.bounds->upper == rhs.bounds->upper);
        }
    }
}

// {
//   責務: [perpetual_history: 飛車の王手と玉の往復を繰り返す局面履歴を作る（#541）],
//   引数: [sfen: 開始局面] [cycle: 1周4手の指し手] [plies: 進める手数],
//   戻り値: [開始局面を含む履歴]
// }
std::vector<Position> perpetual_history(const char* sfen, const std::vector<const char*>& cycle, std::size_t plies) {
    std::vector<Position> history{Position::from_sfen(sfen)};
    for (std::size_t ply = 0; ply < plies; ++ply) {
        const std::optional<Move> move = move_from_usi(history.back(), cycle[ply % cycle.size()]);
        assert(move.has_value());
        history.push_back(history.back().after_move(*move));
    }
    return history;
}

// {
//   責務: [check_perpetual_arm: 千日手を完成させる候補の rollout が、指定の勝敗だけになることを確かめる（#541）],
//   引数: [history: 根までの履歴] [move_text: 完成させる手] [root_wins: 根の手番が勝つ側なら true]
// }
void check_perpetual_arm(const std::vector<Position>& history, const char* move_text, bool root_wins) {
    const std::optional<Move> repeating = move_from_usi(history.back(), move_text);
    assert(repeating.has_value());
    ThompsonEngineConfig config;
    config.max_rollout_plies = 20;
    ThompsonSamplingEngine engine(config);
    SearchLimits limits;
    limits.node_limit = 400;
    const ThompsonSearchReport report = engine.search_report(
        SearchRequest{history.back(), limits, SearchHistoryView{std::span<const Position>(history)}});
    bool found = false;
    for (const ArmReport& arm : report.arms) {
        if (!same_move(arm.move, *repeating)) {
            continue;
        }
        found = true;
        assert(arm.tally.selected > 0);
        assert((root_wins ? arm.tally.wins : arm.tally.losses) == arm.tally.selected);
        assert(arm.tally.true_draws == 0 && arm.tally.truncated == 0);
    }
    assert(found);
}

// {
//   責務: [test_perpetual_check: 連続王手の千日手を、引分ではなく王手側の負けとして数えることを確かめる（#541）],
//   処理: [1: 王手される側が根で4回目を完成させると Win になる] [2: 王手する側が根で完成させると Loss になる]
// }
void test_perpetual_check() {
    const std::vector<Position> evading =
        perpetual_history("4k4/9/9/9/9/9/9/9/K4R3 b - 1", {"4i5i", "5a4a", "5i4i", "4a5a"}, 11);
    check_perpetual_arm(evading, "4a5a", true);
    const std::vector<Position> checking =
        perpetual_history("4k4/9/9/9/9/9/9/9/K3R4 w - 1", {"5a4a", "5i4i", "4a5a", "4i5i"}, 11);
    check_perpetual_arm(checking, "4i5i", false);
}

// {
//   責務: [test_stop_reason_and_policy_id: 停止理由が rollout の結果と別の状態になり、扱いごとに個体 ID が変わることを確かめる（#541）]
// }
void test_stop_reason_and_policy_id() {
    const std::vector<Position> history{Position::startpos()};
    SearchLimits limits;
    limits.node_limit = 3;
    ThompsonEngineConfig config;
    config.max_rollout_plies = 2;
    ThompsonSamplingEngine engine(config);
    const SearchRequest request{history.back(), limits, SearchHistoryView{std::span<const Position>(history)}};
    const ThompsonSearchReport limited = engine.search_report(request);
    assert(limited.stop == StopReason::NodeLimit);
    assert(!limited.sensitivity.robust || limited.sensitivity.best_if_loss == limited.sensitivity.best_if_win);
    limits.time_limit = std::chrono::milliseconds(0);
    const ThompsonSearchReport timed = engine.search_report(
        SearchRequest{history.back(), limits, SearchHistoryView{std::span<const Position>(history)}});
    assert(timed.stop == StopReason::TimeLimit);
    for (const ArmReport& arm : timed.arms) {
        assert(arm.tally.selected == 0 && arm.tally.truncated == 0 && arm.tally.cancelled == 0);
    }
    engine.request_cancel();
    assert(engine.search_report(request).stop == StopReason::Cancel);

    std::vector<std::string> ids;
    for (const IncompletePolicy policy : {IncompletePolicy::NeutralHalf, IncompletePolicy::Exclude,
                                          IncompletePolicy::AsLoss, IncompletePolicy::AsWin}) {
        ThompsonEngineConfig other;
        other.incomplete_policy = policy;
        const std::string id = make_thompson_participant(other).id.value;
        for (const std::string& existing : ids) {
            assert(existing != id);
        }
        ids.push_back(id);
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
    test_record_outcomes();
    test_exclude_policy();
    test_selection_counts();
    test_truncation_policies();
    test_repetition_counts_as_true_draw();
    test_cancel_leaves_no_record();
    test_report_is_reproducible();
    test_perpetual_check();
    test_stop_reason_and_policy_id();
    test_registry_registration();
    test_league_harness();
    return 0;
}
