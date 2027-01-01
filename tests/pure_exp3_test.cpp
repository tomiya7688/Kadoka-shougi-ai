#undef NDEBUG
#include "kadoka/exp3/exp3_engine.hpp"
#include "kadoka/exp3/exp3_league.hpp"
#include "kadoka/exp3/exp3_rollout.hpp"
#include "kadoka/exp3/exp3_selector.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/repetition.hpp"

#include <algorithm>
#include <cassert>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <limits>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

using namespace kadoka::shogi;
using namespace kadoka::shogi::exp3;

namespace {

// 浮動小数の比較の許容誤差
constexpr double kEps = 1e-12;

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
//   責務: [check_distribution: 混合確率の和が 1、各要素が γ / K 以上、対数重みが有限であることを確かめる],
//   引数: [selector: 確かめる選択器]
// }
void check_distribution(const Exp3Selector& selector) {
    const std::vector<double> probs = selector.probabilities();
    assert(probs.size() == selector.arm_count());
    double total = 0.0;
    const double floor = selector.gamma() / static_cast<double>(selector.arm_count());
    for (std::size_t i = 0; i < probs.size(); ++i) {
        assert(std::isfinite(probs[i]));
        assert(probs[i] >= floor - kEps);
        assert(std::isfinite(selector.log_weight(i)));
        total += probs[i];
    }
    assert(std::fabs(total - 1.0) < kEps);
}

// {
//   責務: [test_initial_distribution_is_uniform: 初期の対数重みが 0 で、混合確率が一様になることを確かめる],
//   処理: [1: K=4 の選択器を作る 2: 全候補の確率が 1/4 で和が 1 であることを確かめる]
// }
void test_initial_distribution_is_uniform() {
    Exp3Selector selector(4, 1);
    assert(std::fabs(selector.gamma() - 0.1) < kEps);
    for (std::size_t i = 0; i < 4; ++i) {
        assert(std::fabs(selector.probability(i) - 0.25) < kEps);
        assert(selector.log_weight(i) == 0.0);
        assert(selector.trials(i) == 0);
    }
    check_distribution(selector);
    assert(!selector.best_mean_arm().has_value());
}

// {
//   責務: [test_update_step_is_importance_weighted: 1 回の更新幅が γ r / (K p) と一致し、r 以下に有界であることを確かめる],
//   処理: [1: K=2 で候補 0 に報酬 1 を与える 2: 候補 0 と 1 の対数重みの差が γ / (K * 0.5) = 0.1 になることを確かめる]
// }
void test_update_step_is_importance_weighted() {
    Exp3Selector selector(2, 3);
    selector.update(0, 1.0);
    const double step = selector.log_weight(0) - selector.log_weight(1);
    assert(std::fabs(step - 0.1) < kEps);
    assert(step <= 1.0);
    check_distribution(selector);
    // 報酬 0 の更新は重みを変えない（max の寄せ直し後も差は 0 のまま、追加の差を作らない）
    Exp3Selector zero(2, 3);
    zero.update(1, 0.0);
    assert(std::fabs(zero.log_weight(0) - zero.log_weight(1)) < kEps);
    assert(zero.trials(1) == 1);
    assert(std::fabs(zero.mean_reward(1)) < kEps);
}

// {
//   責務: [test_adversarial_reward_sequence: 敵対的な報酬列でも和が 1、下限が γ / K、重みが有限のままであることを確かめる],
//   処理: [
//     1: K=5 で 20000 回、引いた候補に「その回だけ 1、他は 0」の報酬を与える（最悪の交互列）
//     2: 毎回、確率の和・下限・有限性を確かめる
//     3: 最後に対数重みの最大値が 0 であることを確かめる
//   ]
// }
void test_adversarial_reward_sequence() {
    Exp3Selector selector(5, 42);
    for (std::uint64_t step = 0; step < 20000; ++step) {
        const std::size_t arm = selector.select_arm();
        // 報酬は選ばれた候補を罰する向き（重要度補正が大きくなる側）に与える
        const double reward = (step % 2 == 0) ? 1.0 : 0.0;
        selector.update(arm, reward);
        if (step % 997 == 0) {
            check_distribution(selector);
        }
    }
    check_distribution(selector);
    double max_log = -std::numeric_limits<double>::infinity();
    for (std::size_t i = 0; i < selector.arm_count(); ++i) {
        max_log = std::max(max_log, selector.log_weight(i));
    }
    assert(std::fabs(max_log) < kEps);
}

// {
//   責務: [test_rejects_invalid_input: 不正な引数を例外で拒否することを確かめる],
//   処理: [1: 候補 0・γ の範囲外・報酬の範囲外・添字の範囲外・空の添字範囲を拒否する]
// }
void test_rejects_invalid_input() {
    expect_throws([] { Exp3Selector empty(0, 1); });
    expect_throws([] { Exp3Selector zero_gamma(2, 1, 0.0); });
    expect_throws([] { Exp3Selector large_gamma(2, 1, 1.5); });
    expect_throws([] { Exp3Selector nan_gamma(2, 1, std::numeric_limits<double>::quiet_NaN()); });
    Exp3Selector selector(3, 7);
    expect_throws([&] { selector.update(3, 0.5); });
    expect_throws([&] { selector.update(0, 1.5); });
    expect_throws([&] { selector.update(0, -0.1); });
    expect_throws([&] { selector.update(0, std::numeric_limits<double>::infinity()); });
    expect_throws([&] { (void)selector.probability(9); });
    expect_throws([&] { (void)selector.mean_reward(9); });
    expect_throws([&] { (void)selector.log_weight(9); });
    expect_throws([&] { (void)selector.trials(9); });
    expect_throws([&] { (void)selector.rng().next_index(0); });
}

// {
//   責務: [test_synthetic_fixture_prefers_best_arm: 報酬が固定の合成列で、最良の候補が最も多く選ばれ、平均報酬の最大で最終選択されることを確かめる],
//   処理: [
//     1: 候補の報酬を 0.2・0.1・0.9 に固定して 3000 回引く
//     2: 候補 2 の混合確率が最大であることを確かめる
//     3: best_mean_arm が 2 であることを確かめる
//   ]
// }
void test_synthetic_fixture_prefers_best_arm() {
    const std::vector<double> rewards{0.2, 0.1, 0.9};
    Exp3Selector selector(3, 11);
    for (int round = 0; round < 3000; ++round) {
        const std::size_t arm = selector.select_arm();
        selector.update(arm, rewards[arm]);
    }
    const std::vector<double> probs = selector.probabilities();
    assert(probs[2] > probs[0] && probs[2] > probs[1]);
    const std::optional<std::size_t> best = selector.best_mean_arm();
    assert(best.has_value() && *best == 2);
    assert(std::fabs(selector.mean_reward(2) - 0.9) < kEps);
    check_distribution(selector);
}

// {
//   責務: [test_seed_is_deterministic: 同じ seed と同じ報酬列なら、選ばれる候補の列が一致することを確かめる],
//   処理: [1: 2 つの選択器を同じ seed で 500 回回す 2: 引いた候補の列が同じであることを確かめる]
// }
void test_seed_is_deterministic() {
    Exp3Selector first(4, 99);
    Exp3Selector second(4, 99);
    for (int round = 0; round < 500; ++round) {
        const std::size_t a = first.select_arm();
        const std::size_t b = second.select_arm();
        assert(a == b);
        first.update(a, 0.3);
        second.update(b, 0.3);
    }
}

// {
//   責務: [test_root_reward_perspective: 勝者・敗者・引分の報酬を根の手番から正しく変換し、先後を入れ替えると符号が反転することを確かめる],
//   処理: [1: 勝者が黒の終端を黒と白の根で評価 2: 敗者の指定を同様に評価 3: 引分を評価]
// }
void test_root_reward_perspective() {
    TerminalPositionResult black_wins;
    black_wins.status = TerminalPositionStatus::Checkmate;
    black_wins.winner = Color::Black;
    black_wins.loser = Color::White;
    assert(root_reward(black_wins, Color::Black) == 1.0);
    assert(root_reward(black_wins, Color::White) == 0.0);
    assert(root_reward(black_wins, Color::Black) + root_reward(black_wins, Color::White) == 1.0);

    TerminalPositionResult white_loses;
    white_loses.status = TerminalPositionStatus::Checkmate;
    white_loses.loser = Color::White;
    assert(root_reward(white_loses, Color::White) == 0.0);
    assert(root_reward(white_loses, Color::Black) == 1.0);

    // 勝者も敗者も無い終端（引分）は、既定の Ongoing 結果で表す
    TerminalPositionResult draw;
    assert(root_reward(draw, Color::Black) == 0.5);
    assert(root_reward(draw, Color::White) == 0.5);
}

// {
//   責務: [test_uniform_rollout_contract: 打ち切り・最大手数・報酬の範囲を確かめる],
//   処理: [
//     1: 常に打ち切る判定で空を返すことを確かめる
//     2: 最大手数 0 で引分 0.5 を返すことを確かめる
//     3: 同じ seed の rollout が同じ報酬を返し、報酬が [0,1] に入ることを確かめる
//   ]
// }
void test_uniform_rollout_contract() {
    const std::vector<Position> history{Position::startpos()};
    std::vector<Position> stopped = history;
    Exp3Rng rng_a(5);
    const std::optional<double> cut = run_uniform_rollout(stopped, Color::Black, rng_a, 50, [] { return true; });
    assert(!cut.has_value());

    std::vector<Position> zero_plies = history;
    Exp3Rng rng_zero(5);
    const std::optional<double> draw = run_uniform_rollout(zero_plies, Color::Black, rng_zero, 0, [] { return false; });
    assert(draw.has_value() && *draw == 0.5);

    std::vector<Position> first = history;
    std::vector<Position> second = history;
    Exp3Rng rng_first(77);
    Exp3Rng rng_second(77);
    const std::optional<double> a = run_uniform_rollout(first, Color::White, rng_first, 60, [] { return false; });
    const std::optional<double> b = run_uniform_rollout(second, Color::White, rng_second, 60, [] { return false; });
    assert(a.has_value() && b.has_value());
    assert(*a == *b);
    assert(*a >= 0.0 && *a <= 1.0);
}

// {
//   責務: [test_engine_returns_legal_move_with_budget: 合法手を返し、rollout 数が node_limit に一致し、同じ入力で同じ結果になることを確かめる],
//   処理: [1: 初期局面で node_limit 40 を 2 回呼ぶ 2: 合法性・rollout 数・決定性を確かめる]
// }
void test_engine_returns_legal_move_with_budget() {
    Exp3EngineConfig config;
    config.max_rollout_plies = 40;
    Exp3Engine engine(config);
    assert(engine.name() == "pure_exp3");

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
    assert(first.info.find("top_prob=") != std::string::npos);
}

// {
//   責務: [test_engine_time_limit_falls_back: 時間上限が 0 のとき rollout せず、合法な fallback を返すことを確かめる],
//   処理: [1: time_limit を 0 にして探索する 2: nodes が 0 で、先頭の合法手が返ることを確かめる]
// }
void test_engine_time_limit_falls_back() {
    Exp3Engine engine;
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
//   責務: [test_cancel_api: 中断要求で探索が止まり、取り消すと再び探索できることを確かめる],
//   処理: [1: 中断を立てて探索し stop=cancel を確かめる 2: 取り消して nodes が上限まで進むことを確かめる]
// }
void test_cancel_api() {
    Exp3Engine engine;
    const Position start = Position::startpos();
    SearchLimits limits;
    limits.node_limit = 20;
    engine.request_cancel();
    assert(engine.cancel_requested());
    const SearchResult cancelled = engine.search(start, limits);
    assert(cancelled.nodes == 0);
    assert(cancelled.info.find("stop=cancel") != std::string::npos);
    engine.clear_cancel();
    assert(!engine.cancel_requested());
    const SearchResult normal = engine.search(start, limits);
    assert(normal.nodes == 20);
}

// {
//   責務: [test_history_request: 履歴つきの要求を受け付け、履歴が不正なら拒否することを確かめる],
//   処理: [1: 空の履歴を拒否 2: 末尾が局面と違う履歴を拒否 3: 末尾が局面と一致する履歴を受け付ける]
// }
void test_history_request() {
    Exp3Engine engine;
    assert(engine.history_aware());
    const Position start = Position::startpos();
    SearchLimits limits;
    limits.node_limit = 10;

    const std::vector<Position> empty;
    expect_throws([&] { (void)engine.search(SearchRequest{start, limits, SearchHistoryView{empty}}); });

    const Position other = start.after_move(generate_legal_moves(start).front());
    const std::vector<Position> mismatched{other};
    expect_throws([&] { (void)engine.search(SearchRequest{start, limits, SearchHistoryView{mismatched}}); });

    const std::vector<Position> matched{start};
    const SearchResult result = engine.search(SearchRequest{start, limits, SearchHistoryView{matched}});
    assert(result.nodes == 10);
    assert(contains_move(generate_legal_moves(start), result.best_move));
}

// {
//   責務: [test_engine_config_rejects_invalid_gamma: 不正な混合率で Engine を作れないことを確かめる],
//   処理: [1: γ=0 と γ=2 で Engine の作成が例外になることを確かめる]
// }
void test_engine_config_rejects_invalid_gamma() {
    Exp3EngineConfig zero;
    zero.gamma = 0.0;
    expect_throws([&] { Exp3Engine engine(zero); });
    Exp3EngineConfig large;
    large.gamma = 2.0;
    expect_throws([&] { Exp3Engine engine(large); });
}

// {
//   責務: [test_registry_registration: Registry への登録、config hash、重複登録の拒否を確かめる],
//   処理: [1: 登録して ID を検索 2: 設定を変えると hash と ID が変わる 3: 同じ設定の再登録が例外]
// }
void test_registry_registration() {
    kadoka::best::ParticipantRegistry registry;
    const kadoka::best::Participant registered = register_exp3_participant(registry);
    assert(registered.family == "pure_exp3");
    assert(registered.model_id == "pure_exp3");
    assert(registered.id.value.rfind("sha256:", 0) == 0);
    assert(registry.find(registered.id) != nullptr);
    assert(make_exp3_participant().id == registered.id);

    Exp3EngineConfig other;
    other.gamma = 0.2;
    const kadoka::best::Participant different = make_exp3_participant(other);
    assert(different.search_config_hash != registered.search_config_hash);
    assert(!(different.id == registered.id));
    assert(kadoka::best::validate_participant(registered).empty());

    expect_throws([&] { (void)register_exp3_participant(registry); });
}

// {
//   責務: [test_league_harness: ai_league の計画どおりに 2 個体が対局し、不正手が 0 であることを確かめる],
//   処理: [1: seed の違う 2 個体を登録 2: 往復 2 局を短い上限で対局 3: ログと不正手 0 を確かめる]
// }
void test_league_harness() {
    Exp3EngineConfig first_config;
    first_config.max_rollout_plies = 20;
    Exp3EngineConfig second_config = first_config;
    second_config.seed = 7;
    Exp3Engine first(first_config);
    Exp3Engine second(second_config);
    const std::vector<LeagueEntrant> entrants{{make_exp3_participant(first_config), &first},
                                              {make_exp3_participant(second_config), &second}};
    kadoka::shogi::runtime::MatchLimits limits;
    limits.black_search.node_limit = 6;
    limits.white_search.node_limit = 6;
    limits.max_plies = 12;
    const LeagueRun run = run_exp3_league(entrants, kadoka::league::SchedulerOptions{}, limits, Position::startpos());
    assert(run.games.size() == 2);
    assert(run.registry_text.find("pure_exp3") != std::string::npos);
    for (const LeagueGameLog& game : run.games) {
        assert(game.black_illegal == 0 && game.white_illegal == 0);
        assert(game.plies > 0);
    }
    expect_throws([&] { (void)run_exp3_league({entrants.front()}, {}, limits, Position::startpos()); });
}

} // namespace

int main() {
    test_initial_distribution_is_uniform();
    test_update_step_is_importance_weighted();
    test_adversarial_reward_sequence();
    test_rejects_invalid_input();
    test_synthetic_fixture_prefers_best_arm();
    test_seed_is_deterministic();
    test_root_reward_perspective();
    test_uniform_rollout_contract();
    test_engine_returns_legal_move_with_budget();
    test_engine_time_limit_falls_back();
    test_cancel_api();
    test_history_request();
    test_engine_config_rejects_invalid_gamma();
    test_registry_registration();
    test_league_harness();
    return 0;
}
