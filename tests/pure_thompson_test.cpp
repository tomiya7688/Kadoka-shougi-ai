#undef NDEBUG
#include "kadoka/movegen.hpp"
#include "kadoka/repetition.hpp"
#include "kadoka/thompson/thompson_engine.hpp"
#include "kadoka/thompson/thompson_league.hpp"
#include "kadoka/thompson/thompson_sampling.hpp"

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
//   責務: [test_truncation_policy: 打ち切りの分類と、Exclude が更新から外すことを確かめる（#541）],
//   処理: [1: 手数 1 の上限で全 rollout を打ち切りにし、NeutralHalf では全件を更新に使う 2: Exclude では更新が 0 で fallback を返す 3: 報告と通常の探索結果が一致し、件数の内訳が試行数に合う]
// }
void test_truncation_policy() {
    const Position start = Position::startpos();
    std::vector<Position> history{start};
    const std::vector<Move> moves = generate_legal_moves(start);
    SearchLimits limits;
    limits.node_limit = 40;
    const SearchRequest request{start, limits, SearchHistoryView{std::span<const Position>(history)}};

    // 1: 手数 1 の上限では、どの rollout も Truncated になる
    ThompsonEngineConfig neutral_config;
    neutral_config.max_rollout_plies = 1;
    ThompsonSamplingEngine neutral(neutral_config);
    ThompsonSearchReport neutral_report;
    const SearchResult neutral_result = neutral.search_with_report(request, neutral_report);
    std::uint64_t truncated = 0;
    std::uint64_t updated = 0;
    std::uint64_t completed = 0;
    for (const ArmOutcomeCounts& arm : neutral_report.arms) {
        truncated += arm.truncated;
        updated += arm.updated;
        completed += arm.wins + arm.losses + arm.draws;
    }
    assert(neutral_result.nodes == 40);
    assert(truncated == 40);
    assert(updated == 40);
    assert(completed == 0);
    assert(neutral_report.interrupted == 0);
    assert(neutral_report.posterior_mean.size() == moves.size());

    // 2: Exclude では打ち切りを更新に使わず、試行済みの候補が無いので fallback を返す
    ThompsonEngineConfig exclude_config = neutral_config;
    exclude_config.truncation_policy = TruncationPolicy::Exclude;
    ThompsonSamplingEngine exclude(exclude_config);
    ThompsonSearchReport exclude_report;
    const SearchResult exclude_result = exclude.search_with_report(request, exclude_report);
    updated = 0;
    truncated = 0;
    for (const ArmOutcomeCounts& arm : exclude_report.arms) {
        updated += arm.updated;
        truncated += arm.truncated;
    }
    assert(exclude_result.nodes == 40);
    assert(truncated == 40);
    assert(updated == 0);
    assert(same_move(exclude_result.best_move, moves.front()));
    assert(exclude_result.score_cp == 0);

    // 3: 報告を書いても通常の探索結果は変わらず、内訳は試行数に合う
    ThompsonEngineConfig normal_config;
    normal_config.max_rollout_plies = 200;
    ThompsonSamplingEngine plain(normal_config);
    ThompsonSamplingEngine reported(normal_config);
    ThompsonSearchReport report;
    SearchLimits long_limits;
    long_limits.node_limit = 60;
    const SearchRequest long_request{start, long_limits, SearchHistoryView{std::span<const Position>(history)}};
    const SearchResult plain_result = plain.search(long_request);
    const SearchResult reported_result = reported.search_with_report(long_request, report);
    assert(same_move(plain_result.best_move, reported_result.best_move));
    assert(plain_result.nodes == reported_result.nodes);
    assert(plain_result.score_cp == reported_result.score_cp);
    assert(plain_result.info == reported_result.info);
    assert(report.posterior_mean.size() == moves.size());
    for (const ArmOutcomeCounts& arm : report.arms) {
        assert(arm.trials == arm.wins + arm.losses + arm.draws + arm.truncated + arm.unresolved);
        assert(arm.updated == arm.trials);
    }
    assert(report.interrupted == 0);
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
    test_truncation_policy();
    test_registry_registration();
    test_league_harness();
    return 0;
}
