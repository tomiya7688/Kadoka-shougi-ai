#include "kadoka/annealing/pure_annealing_engine.hpp"
#include "kadoka/annealing/simulated_annealing.hpp"
#include "kadoka/movegen.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iostream>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

// {
//   責務: [expect: 失敗した契約検証を位置と共にテスト失敗へ変換する],
//   引数: [condition: 成立を期待する条件] [message: 失敗理由],
//   処理: [1: 条件が偽なら例外を送出する],
//   戻り値: [なし]
// }
void expect(bool condition, const char* message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

// {
//   責務: [same_move: 2つの指し手が移動元・移動先・打つ駒・成りの全てで一致するかを調べる],
//   引数: [lhs: 比較する一方の指し手] [rhs: 比較するもう一方の指し手],
//   戻り値: [全て一致すればtrue],
//   処理: [1: 移動元の有無と値を比べる] [2: 移動先・打つ駒・成りを比べる]
// }
bool same_move(const kadoka::shogi::Move& lhs, const kadoka::shogi::Move& rhs) {
    return lhs.from == rhs.from && lhs.to == rhs.to && lhs.drop_piece == rhs.drop_piece && lhs.promote == rhs.promote;
}

// {
//   責務: [is_legal_move: 指し手が合法手の一覧に含まれるかを調べる],
//   引数: [legal: 合法手の一覧] [move: 調べる指し手],
//   戻り値: [含まれればtrue],
//   処理: [1: 一覧を先頭から same_move で比べる]
// }
bool is_legal_move(const std::vector<kadoka::shogi::Move>& legal, const kadoka::shogi::Move& move) {
    return std::any_of(legal.begin(), legal.end(),
                       [&move](const kadoka::shogi::Move& candidate) { return same_move(candidate, move); });
}

// {
//   責務: [run_table: 固定の評価表を候補の評価関数にして焼きなましを走らせ、評価を呼んだ回数も記録する],
//   引数: [scores: 候補ごとの評価値] [config: 探索の設定] [budget: 評価できる回数（超えたらnullopt）] [calls: 候補ごとの評価回数の記録先],
//   戻り値: [結果],
//   処理: [1: 候補ごとの呼び出し回数を数える] [2: 予算が残っていれば評価表の値を返す] [3: run_simulated_annealingを呼ぶ],
//   副作用: [calls を書き換える]
// }
kadoka::annealing::AnnealingResult run_table(const std::vector<int>& scores,
                                             const kadoka::annealing::AnnealingConfig& config, std::size_t budget,
                                             std::vector<std::size_t>& calls) {
    calls.assign(scores.size(), 0);
    std::size_t total = 0;
    const kadoka::annealing::RootScorer scorer = [&](std::size_t index) -> std::optional<int> {
        if (total >= budget) {
            return std::nullopt;
        }
        ++total;
        ++calls.at(index);
        return scores.at(index);
    };
    return kadoka::annealing::run_simulated_annealing(scores.size(), config, scorer);
}

// {
//   責務: [replay_is_consistent: 記録された提案と受理の列が、初期状態から矛盾なく辿れることを確認する],
//   引数: [result: 焼きなましの結果] [scores: 候補ごとの評価値],
//   戻り値: [矛盾が無ければtrue],
//   処理: [1: 提案が現在の状態と別かを確認する] [2: 改善の提案が受理されているかを確認する] [3: 温度0で悪化が受理されていないかを確認する] [4: 受理なら現在の状態を更新する],
//   副作用: [なし]
// }
bool replay_is_consistent(const kadoka::annealing::AnnealingResult& result, const std::vector<int>& scores) {
    if (result.proposals.empty()) {
        return true;
    }
    if (!result.initial_index) {
        return false;
    }
    std::size_t current = *result.initial_index;
    for (std::size_t i = 0; i < result.proposals.size(); ++i) {
        if (result.proposals[i] == current) {
            return false;
        }
        const bool accepted = result.accepted[i];
        if (!accepted && scores[result.proposals[i]] > scores[current]) {
            return false; // 改善は必ず受理する
        }
        if (accepted && result.temperatures[i] == 0.0 && scores[result.proposals[i]] < scores[current]) {
            return false; // 温度0では悪化を受理しない
        }
        if (accepted) {
            current = result.proposals[i];
        }
    }
    return true;
}

// {
//   責務: [test_pure_algorithm: 純粋アルゴリズムの停止・単調性・近傍・予算・設定の検証を行う],
//   引数: [なし],
//   戻り値: [なし],
//   処理: [1: 候補なし・1つだけ・不正設定を確認する] [2: best_historyの単調性と評価の回数を確認する]
//   [3: 同じseedは同じ結果になるのを確認する] [4: 予算切れで止まるのを確認する]
// }
void test_pure_algorithm() {
    using namespace kadoka::annealing;

    std::vector<std::size_t> calls;
    AnnealingConfig config;
    config.initial_temperature = 0.0;
    const AnnealingResult none = run_simulated_annealing(0, config, [](std::size_t) { return std::optional<int>(0); });
    expect(none.stop == StopReason::NoCandidates && !none.best_index && none.evaluations == 0,
           "zero candidates must stop with NoCandidates");

    const AnnealingResult single =
        run_simulated_annealing(1, config, [](std::size_t) { return std::optional<int>(42); });
    expect(single.stop == StopReason::SingleCandidate && single.best_index == 0 && single.best_score == 42,
           "one candidate must be returned as the best");

    AnnealingConfig bad = config;
    bad.cooling_rate = 1.5;
    bool rejected = false;
    try {
        (void)run_simulated_annealing(3, bad, [](std::size_t) { return std::optional<int>(0); });
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    expect(rejected, "cooling_rate above 1 must be rejected");

    rejected = false;
    AnnealingConfig negative = config;
    negative.initial_temperature = -1.0;
    try {
        (void)run_simulated_annealing(3, negative, [](std::size_t) { return std::optional<int>(0); });
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    expect(rejected, "negative initial temperature must be rejected");

    const std::vector<int> scores{12, -4, 30, 7, 30, 15, -9};
    AnnealingConfig base;
    base.seed = 5;
    base.max_iterations = 40;
    const AnnealingResult first = run_table(scores, base, 1000000, calls);
    expect(first.iterations == 40 && first.stop == StopReason::IterationLimit, "must run to the iteration limit");
    expect(first.best_history.size() == first.iterations, "best_history must have one entry per iteration");
    expect(std::is_sorted(first.best_history.begin(), first.best_history.end()), "best_history must never decrease");
    expect(first.evaluations <= scores.size(), "each candidate must be evaluated at most once");
    for (const std::size_t count : calls) {
        expect(count <= 1, "scorer must not be called twice for the same candidate");
    }
    expect(first.best_index && scores[*first.best_index] == 30, "best candidate must have the table maximum");
    expect(first.best_score == 30, "best score must be the table maximum");

    const AnnealingResult again = run_table(scores, base, 1000000, calls);
    expect(again.proposals == first.proposals && again.accepted == first.accepted &&
               again.best_index == first.best_index && again.best_history == first.best_history,
           "same seed and table must give the same result");

    const AnnealingResult limited = run_table(scores, base, 2, calls);
    expect(limited.stop == StopReason::BudgetExhausted, "budget exhaustion must stop the search");
    expect(limited.evaluations == 2 && limited.best_index.has_value(), "budget must allow only 2 evaluations");

    const AnnealingResult none_budget = run_table(scores, base, 0, calls);
    expect(!none_budget.best_index && none_budget.stop == StopReason::BudgetExhausted,
           "zero budget must return no best candidate");
}

// {
//   責務: [test_independence: 最良が全候補の最大と一致すること、近傍が現在と別であることを、固定の評価表で多数のseedについて確認する],
//   引数: [なし],
//   戻り値: [なし],
//   処理: [1: 評価表の最大を全候補の比較で求める] [2: seedを変えて最良が最大と一致するか確認する]
//   [3: 提案と受理の記録を初期状態から辿り、近傍と受理の規則に矛盾しないか確認する]
// }
void test_independence() {
    using namespace kadoka::annealing;

    const std::vector<int> scores{-20, 5, 18, 3, 44, 44, 12, -7, 0, 21};
    const int maximum = *std::max_element(scores.begin(), scores.end());
    std::vector<std::size_t> calls;
    for (std::uint64_t seed = 0; seed < 40; ++seed) {
        AnnealingConfig config;
        config.seed = seed;
        config.max_iterations = 60;
        const AnnealingResult result = run_table(scores, config, 1000000, calls);
        expect(result.best_index.has_value(), "a run with budget must keep a best candidate");
        expect(result.best_score == scores[*result.best_index], "best score must match the best candidate");
        expect(result.best_score == maximum, "best score must equal the maximum of all candidates");
        expect(result.proposals.size() == result.accepted.size() &&
                   result.proposals.size() == result.temperatures.size(),
               "trace vectors must have the same length");
        expect(replay_is_consistent(result, scores), "proposals and acceptances must follow the annealing rules");
    }

    // 初期温度を指定すると、受理の判定が温度つきの規則で行われる
    for (std::uint64_t seed = 0; seed < 40; ++seed) {
        AnnealingConfig config;
        config.seed = seed;
        config.max_iterations = 30;
        config.initial_temperature = 4.0;
        const AnnealingResult result = run_table(scores, config, 1000000, calls);
        expect(replay_is_consistent(result, scores), "warm acceptances must follow the annealing rules");
    }
}

// {
//   責務: [test_temperature: 温度0が貪欲法になること、冷却と校正の値が設定どおりになることを確認する],
//   引数: [なし],
//   戻り値: [なし],
//   処理: [1: 温度0では悪化を受理しないことを確認する] [2: 温度が cooling_rate 倍で下がることを確認する]
//   [3: 評価が全て同じなら校正の値が1になることを確認する]
// }
void test_temperature() {
    using namespace kadoka::annealing;

    const std::vector<int> scores{10, 2, 14, -3, 8, 14, 1};
    std::vector<std::size_t> calls;
    AnnealingConfig greedy;
    greedy.seed = 9;
    greedy.initial_temperature = 0.0;
    greedy.max_iterations = 50;
    const AnnealingResult result = run_table(scores, greedy, 1000000, calls);
    expect(replay_is_consistent(result, scores), "temperature 0 must accept only non-worsening moves");
    for (const double temperature : result.temperatures) {
        expect(temperature == 0.0, "temperature 0 must stay 0");
    }
    expect(result.final_temperature == 0.0, "final temperature must stay 0 at temperature 0");
    expect(std::is_sorted(result.best_history.begin(), result.best_history.end()), "greedy best must not decrease");

    AnnealingConfig cooled;
    cooled.seed = 3;
    cooled.max_iterations = 20;
    cooled.cooling_rate = 0.5;
    cooled.initial_temperature = 8.0;
    const AnnealingResult halved = run_table(scores, cooled, 1000000, calls);
    expect(halved.initial_temperature == 8.0, "a given initial temperature must be used as is");
    expect(halved.temperatures.size() == 20, "every iteration must record its temperature");
    for (std::size_t i = 0; i < halved.temperatures.size(); ++i) {
        const double expected = 8.0 * std::pow(0.5, static_cast<double>(i));
        expect(std::abs(halved.temperatures[i] - expected) < 1e-12, "temperature must decay by cooling_rate");
    }
    expect(std::abs(halved.final_temperature - 8.0 * std::pow(0.5, 20.0)) < 1e-12,
           "final temperature must be the last cooled value");

    const std::vector<int> flat{5, 5, 5, 5};
    AnnealingConfig calibrated;
    calibrated.seed = 1;
    calibrated.max_iterations = 1;
    const AnnealingResult floor_case = run_table(flat, calibrated, 1000000, calls);
    expect(floor_case.initial_temperature == 1.0, "calibration on equal scores must use the floor of 1");
    expect(floor_case.evaluations == 4, "calibration must evaluate the samples and the start");
}

// {
//   責務: [test_engine_adapter: CoreのEngineとしての合法性・予算・決定性・fallback・登録を検証する],
//   引数: [なし],
//   戻り値: [なし],
//   処理: [1: 初期局面の最善手が合法なのを確認する] [2: ノード上限を超えないのを確認する]
//   [3: 同じ設定は同じ結果になるのを確認する] [4: 上限が極小でも合法fallbackを返すのを確認する]
//   [5: Registry個体が検証を通るのを確認する]
// }
void test_engine_adapter() {
    using namespace kadoka::annealing;
    using namespace kadoka::shogi;

    const Position start = Position::startpos();
    const auto legal = generate_legal_moves(start);
    expect(!legal.empty(), "start position must have legal moves");

    PureAnnealingEngine engine;
    expect(engine.name() == "pure_simulated_annealing", "engine name must be the registry id");

    SearchLimits limits;
    limits.node_limit = 5000;
    const SearchResult result = engine.search(start, limits);
    expect(is_legal_move(legal, result.best_move), "best move must be legal");
    expect(result.nodes <= 5000, "nodes must not exceed node_limit");
    expect(result.depth == 2, "depth must be the configured minimax depth");

    const SearchResult again = engine.search(start, limits);
    expect(same_move(again.best_move, result.best_move) && again.nodes == result.nodes && again.info == result.info &&
               again.score_cp == result.score_cp,
           "same position and limits must give the same result");

    SearchLimits tiny;
    tiny.node_limit = 1;
    const SearchResult fallback = engine.search(start, tiny);
    expect(is_legal_move(legal, fallback.best_move), "fallback move must be legal");
    expect(fallback.info.find("stop=fallback") != std::string::npos, "tiny budget must use the fallback");

    bool rejected = false;
    PureAnnealingOptions wrong;
    wrong.cooling_rate = -0.1;
    try {
        PureAnnealingEngine invalid(wrong);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    expect(rejected, "engine must reject an invalid cooling_rate");

    const auto participant = make_pure_annealing_participant();
    expect(kadoka::best::validate_participant(participant).empty(), "participant must pass validation");
    expect(participant.id.value.rfind("sha256:", 0) == 0, "participant id must be a sha256 id");

    kadoka::best::ParticipantRegistry registry;
    registry.register_participant(participant);
    const kadoka::best::Participant* found = registry.find(participant.id);
    expect(found != nullptr && found->family == kPureSimulatedAnnealingId,
           "registry must find the pure_simulated_annealing participant");
    bool duplicate_rejected = false;
    try {
        registry.register_participant(participant);
    } catch (const std::invalid_argument&) {
        duplicate_rejected = true;
    }
    expect(duplicate_rejected, "registry must reject a duplicate participant");
}

// {
//   責務: [test_no_legal_moves: 合法手ゼロ（詰み）の局面でEngineが合法手を捏造せず、終局を示すことを検証する],
//   引数: [なし],
//   戻り値: [なし],
//   処理: [1: 後手玉が詰んだ局面で合法手が空なのを確認する] [2: ノード上限を変えても空の結果と最低評価を返すのを確認する]
// }
void test_no_legal_moves() {
    using namespace kadoka::annealing;
    using namespace kadoka::shogi;

    // 後手の5一玉を、5二の金（5三の歩が支える）が詰ませている局面（#485 と同じ形）
    const Position mated = Position::from_sfen("4k4/4G4/4P4/9/9/9/9/9/4K4 w - 1");
    expect(generate_legal_moves(mated).empty(), "fixture position must have no legal moves");

    PureAnnealingEngine engine;
    for (const std::uint64_t nodes : {1ULL, 5000ULL, 20000ULL}) {
        SearchLimits limits;
        limits.node_limit = nodes;
        const SearchResult result = engine.search(mated, limits);
        expect(result.info.find("no_legal_moves") != std::string::npos, "mated position must report no_legal_moves");
        expect(result.nodes == 0, "mated position must not consume nodes");
        expect(result.score_cp < -20000, "mated side must get the mate score");
    }
}

// {
//   責務: [test_time_limit_ten_seconds: 持ち時間1手10秒（10000ms）の設定で、Engineが合法手を返すことを検証する],
//   引数: [なし],
//   戻り値: [なし],
//   処理: [1: 初期局面を time_limit=10000ms で探索する] [2: 返した手が合法手の一覧に含まれるのを確認する]
//   [3: 時間内に打ち切られても、結果が合法手であることを確認する],
//   副作用: [なし],
//   エラー: [検証に失敗したら std::runtime_error を送出する]
// }
void test_time_limit_ten_seconds() {
    using namespace kadoka::annealing;
    using namespace kadoka::shogi;

    const Position start = Position::startpos();
    const auto legal = generate_legal_moves(start);
    expect(!legal.empty(), "start position must have legal moves");

    PureAnnealingEngine engine;
    SearchLimits limits;
    limits.time_limit = std::chrono::milliseconds(10000);
    const SearchResult result = engine.search(start, limits);
    expect(is_legal_move(legal, result.best_move), "a 10 second time_limit must still return a legal move");
}

// {
//   責務: [test_time_expired_returns_legal_move: time_limit を0msにして時間切れで止まる時も、Engineが合法手を返すことを検証する],
//   引数: [なし],
//   戻り値: [なし],
//   処理: [1: 反復上限を十分大きくし、ノード上限も大きくして時間切れだけで止まる設定にする] [2: 初期局面を探索する]
//   [3: 時間切れで止まった（budget_exhausted または fallback）ことを確認する] [4: 返した手が合法手の一覧に含まれるのを確認する],
//   副作用: [なし],
//   エラー: [検証に失敗したら std::runtime_error を送出する]
// }
void test_time_expired_returns_legal_move() {
    using namespace kadoka::annealing;
    using namespace kadoka::shogi;

    const Position start = Position::startpos();
    const auto legal = generate_legal_moves(start);
    expect(!legal.empty(), "start position must have legal moves");

    PureAnnealingOptions options;
    options.max_iterations = 1000000;
    PureAnnealingEngine engine(options);
    SearchLimits limits;
    limits.time_limit = std::chrono::milliseconds(0);
    limits.node_limit = 1000000000ULL;
    const SearchResult result = engine.search(start, limits);
    const bool stopped_by_budget = result.info.find("budget_exhausted") != std::string::npos ||
                                   result.info.find("stop=fallback") != std::string::npos;
    expect(stopped_by_budget, "a zero time_limit must stop the search by the time budget");
    expect(is_legal_move(legal, result.best_move), "a time-expired search must still return a legal move");
}

} // namespace

// {
//   責務: [main: Simulated Annealingの純粋アルゴリズムとCore adapterの契約を検証する],
//   引数: [なし],
//   戻り値: [全検証成功時0、失敗時1],
//   処理: [1: 純粋アルゴリズムを検証する] [2: 最良の独立性と近傍を検証する] [3: 温度0と校正を検証する] [4: Engine adapter を検証する]
// }
int main() {
    try {
        test_pure_algorithm();
        test_independence();
        test_temperature();
        test_engine_adapter();
        test_no_legal_moves();
        test_time_limit_ten_seconds();
        test_time_expired_returns_legal_move();
    } catch (const std::exception& error) {
        std::cerr << error.what() << "\n";
        return 1;
    }
    return 0;
}
