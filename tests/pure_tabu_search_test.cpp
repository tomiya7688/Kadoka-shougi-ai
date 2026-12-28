#include "kadoka/movegen.hpp"
#include "kadoka/tabu/pure_tabu_engine.hpp"
#include "kadoka/tabu/strategy_engine.hpp"
#include "kadoka/tabu/tabu_search.hpp"

#include <algorithm>
#include <chrono>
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
//   責務: [make_scorer: 固定の評価表を候補の評価関数にし、評価回数の上限を課す],
//   引数: [scores: 候補ごとの評価値] [budget: 評価できる回数（超えたらnullopt）] [calls: 呼ばれた回数の記録先],
//   戻り値: [評価関数],
//   処理: [1: 予算が残っていれば評価表の値を返す] [2: 予算切れならnullopt],
//   副作用: [calls を増やす]
// }
kadoka::tabu::RootScorer make_scorer(const std::vector<int>& scores, std::size_t budget, std::size_t& calls) {
    return [&scores, budget, &calls](std::size_t index) -> std::optional<int> {
        if (calls >= budget) {
            return std::nullopt;
        }
        ++calls;
        return scores.at(index);
    };
}

// {
//   責務: [run_fixture: 固定の評価表でTabu Searchを1回走らせる],
//   引数: [scores: 候補ごとの評価値] [config: 探索の設定],
//   戻り値: [結果],
//   処理: [1: 十分な予算の評価関数を作る] [2: run_tabu_searchを呼ぶ]
// }
kadoka::tabu::TabuResult run_fixture(const std::vector<int>& scores, const kadoka::tabu::TabuConfig& config) {
    std::size_t calls = 0;
    return kadoka::tabu::run_tabu_search(scores.size(), config, make_scorer(scores, 1000000, calls));
}

// {
//   責務: [test_pure_algorithm: 純粋アルゴリズムの停止・単調性・決定性・循環回避・予算を検証する],
//   引数: [なし],
//   戻り値: [なし],
//   処理: [1: 候補なし・不正設定を確認する] [2: best_historyが単調で評価は候補ごとに1回なのを確認する]
//   [3: 同じseedは同じ結果、tabu無効の時は直近の候補が繰り返されないのを確認する] [4: 予算切れで止まるのを確認する]
// }
void test_pure_algorithm() {
    using namespace kadoka::tabu;

    const TabuResult empty = run_tabu_search(0, TabuConfig{}, [](std::size_t) { return std::optional<int>(0); });
    expect(empty.stop == StopReason::NoCandidates, "no candidates must stop with NoCandidates");
    expect(!empty.best_index.has_value(), "no candidates must not have a best index");

    bool rejected = false;
    try {
        TabuConfig bad;
        bad.neighborhood_size = 0;
        (void)run_tabu_search(3, bad, [](std::size_t) { return std::optional<int>(0); });
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    expect(rejected, "neighborhood_size 0 must be rejected");

    const std::vector<int> scores{4, 9, 2, 7, 9, 1, 6, 3};
    TabuConfig config;
    config.seed = 11;
    config.neighborhood_size = 3;
    config.tenure = 2;
    config.max_iterations = 12;
    config.aspiration_on_best_update = false;

    std::size_t calls = 0;
    const TabuResult first = run_tabu_search(scores.size(), config, make_scorer(scores, 1000000, calls));
    expect(first.stop == StopReason::IterationLimit, "fixture must stop at the iteration limit");
    expect(first.iterations == 12, "iterations must equal max_iterations");
    expect(calls == first.evaluations, "scorer calls must equal reported evaluations");
    expect(first.evaluations <= scores.size(), "each candidate must be evaluated at most once");
    expect(first.best_index && first.best_score == 9, "best must be the highest evaluated score");
    for (std::size_t i = 1; i < first.best_history.size(); ++i) {
        expect(first.best_history[i] >= first.best_history[i - 1], "best_history must be monotone");
    }

    const TabuResult again = run_fixture(scores, config);
    expect(again.trace == run_fixture(scores, config).trace, "same seed must give the same trace");
    expect(again.trace == first.trace, "same inputs must give the same trace");

    // 直近 tenure 回の反復で同じ候補を選ばない（aspiration を使わない時の循環回避）
    for (std::size_t i = 0; i < first.trace.size(); ++i) {
        for (std::size_t j = i + 1; j < first.trace.size() && j <= i + config.tenure; ++j) {
            expect(first.trace[i] != first.trace[j], "a chosen candidate must not repeat within tenure");
        }
    }

    // 予算切れは評価済みの中の最良を返して止まる
    std::size_t budget_calls = 0;
    const TabuResult limited = run_tabu_search(scores.size(), config, make_scorer(scores, 2, budget_calls));
    expect(limited.stop == StopReason::BudgetExhausted, "exhausted budget must stop with BudgetExhausted");
    expect(limited.evaluations == 2, "evaluations must stop at the budget");
    expect(limited.best_index.has_value(), "budget stop after evaluations must keep the best");
}

// {
//   責務: [test_tenure_and_aspiration: tabu tenure と aspiration が探索の経路を変えることを固定の評価表で確認する],
//   引数: [なし],
//   戻り値: [なし],
//   処理: [1: tenure 0 と 5 の経路が違うことを確認する] [2: aspiration の有無で経路が違うことを確認する]
// }
void test_tenure_and_aspiration() {
    using namespace kadoka::tabu;

    // 同じ評価表で、tenure と aspiration の有無だけを変えると経路が変わる固定の評価表（探索で見つけた例）
    const std::vector<int> scores{8, 9, 4, 11, 1, 0, 6};
    TabuConfig base;
    base.seed = 21;
    base.neighborhood_size = 2;
    base.max_iterations = 10;

    TabuConfig no_tabu = base;
    no_tabu.tenure = 0;
    no_tabu.aspiration_on_best_update = false;
    TabuConfig with_tabu = base;
    with_tabu.tenure = 3;
    with_tabu.aspiration_on_best_update = false;
    TabuConfig with_aspiration = with_tabu;
    with_aspiration.aspiration_on_best_update = true;

    const TabuResult a = run_fixture(scores, no_tabu);
    const TabuResult b = run_fixture(scores, with_tabu);
    const TabuResult c = run_fixture(scores, with_aspiration);
    expect(a.trace != b.trace, "tenure must change the chosen trace on this fixture");
    expect(b.trace != c.trace, "aspiration must change the chosen trace on this fixture");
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
    using namespace kadoka::tabu;
    using namespace kadoka::shogi;

    const Position start = Position::startpos();
    const auto legal = generate_legal_moves(start);
    expect(!legal.empty(), "start position must have legal moves");

    PureTabuSearchEngine engine;
    expect(engine.name() == "pure_tabu_search", "engine name must be the registry id");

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

    const auto participant = make_pure_tabu_participant();
    expect(kadoka::best::validate_participant(participant).empty(), "participant must pass validation");
    expect(participant.id.value.rfind("sha256:", 0) == 0, "participant id must be a sha256 id");

    kadoka::best::ParticipantRegistry registry;
    registry.register_participant(participant);
    const kadoka::best::Participant* found = registry.find(participant.id);
    expect(found != nullptr && found->family == kPureTabuSearchId,
           "registry must find the pure_tabu_search participant");
    bool duplicate_rejected = false;
    try {
        registry.register_participant(participant);
    } catch (const std::invalid_argument&) {
        duplicate_rejected = true;
    }
    expect(duplicate_rejected, "registry must reject a duplicate participant");
}

/* {
  "責務": "test_no_legal_moves: 合法手ゼロ（詰み）の局面でEngineが合法手を捏造せず、終局を示すことを検証する",
  "引数": "なし",
  "戻り値": "なし",
  "処理": [
    "1: 後手玉が詰んだ局面で合法手が空なのを確認する",
    "2: ノード上限を変えても空の結果と最低評価を返すのを確認する",
    "3: 手番側の評価値が詰みの負値になるのを確認する"
  ]
}
*/
void test_no_legal_moves() {
    using namespace kadoka::tabu;
    using namespace kadoka::shogi;

    // 後手の5一玉を、5二の金（5三の歩が支える）が詰ませている局面（#485）
    const Position mated = Position::from_sfen("4k4/4G4/4P4/9/9/9/9/9/4K4 w - 1");
    expect(generate_legal_moves(mated).empty(), "fixture position must have no legal moves");

    PureTabuSearchEngine engine;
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
//   責務: [make_problem: 固定の葉の表から戦略空間を作る],
//   引数: [table: 根・応手・返し手の葉の値] [roots: 展開結果の置き場] [budget: 葉の評価回数の上限] [calls: 呼び出し回数],
//   戻り値: [戦略空間],
//   処理: [1: 応手と返し手の識別子に番号を使う] [2: 上限を超えたら空を返す]
// }
kadoka::tabu::StrategyProblem make_problem(const std::vector<std::vector<std::vector<int>>>& table,
                                           std::vector<kadoka::tabu::StrategyRoot>& roots, std::size_t budget,
                                           std::size_t& calls) {
    roots.assign(table.size(), {});
    for (std::size_t m = 0; m < table.size(); ++m) {
        for (std::size_t r = 0; r < table[m].size(); ++r) {
            kadoka::tabu::StrategyReply reply;
            reply.key = r;
            for (std::size_t a = 0; a < table[m][r].size(); ++a) {
                reply.answer_keys.push_back(a);
            }
            roots[m].replies.push_back(reply);
        }
    }
    kadoka::tabu::StrategyProblem problem;
    problem.root_count = table.size();
    problem.expand = [&roots](std::size_t m) { return &roots[m]; };
    problem.leaf = [&table, &calls, budget](std::size_t m, std::size_t r, std::size_t a) -> std::optional<int> {
        if (calls >= budget) {
            return std::nullopt;
        }
        ++calls;
        return table[m][r][a];
    };
    return problem;
}

// {
//   責務: [test_strategy_algorithm: 戦略探索の保証値・非協力・非再評価・予算・未評価の扱い・禁止の効果を検証する],
//   引数: [なし],
//   戻り値: [なし],
//   処理: [1: 相手が協力する葉を選ばないことを確認する] [2: 全方式が正解と一致し再評価しないことを確認する]
//   [3: 予算切れと時間切れを確認する] [4: 禁止の有無で再訪が変わる表があることを確認する]
// }
void test_strategy_algorithm() {
    using namespace kadoka::tabu;

    // 根0は相手が協力すれば100だが保証は0。根1の保証は5
    const std::vector<std::vector<std::vector<int>>> table{{{100, 90}, {0, 0}}, {{5, 1}, {2, 7}}};
    for (const auto mode :
         {StrategyMode::StructuredTabu, StrategyMode::NoTabu, StrategyMode::RandomWithoutReplacement}) {
        std::vector<StrategyRoot> roots;
        std::size_t calls = 0;
        StrategyConfig config;
        config.mode = mode;
        config.root_neighborhood = 2;
        const auto result = run_strategy_search(make_problem(table, roots, 1000, calls), config);
        expect(result.best_root == std::optional<std::size_t>(1) && result.best_value == 5,
               "guaranteed value must not assume opponent cooperation");
        expect(calls == result.evaluations && calls <= 8, "each leaf must be evaluated at most once");

        std::size_t one = 0;
        const auto limited = run_strategy_search(make_problem(table, roots, 1, one), config);
        expect(limited.stop == StrategyStop::BudgetExhausted && !limited.best_root,
               "a partially evaluated root must not be reported as evaluated");

        std::size_t none = 0;
        auto timed = make_problem(table, roots, 1000, none);
        timed.should_stop = [] { return true; };
        const auto stopped = run_strategy_search(timed, config);
        expect(stopped.stop == StrategyStop::TimeLimit && none == 0, "time limit must stop before evaluation");
    }

    // 擬似乱数で作った表の中に、禁止の有無で経路が変わる例がある
    bool differs = false;
    for (std::uint64_t seed = 1; seed <= 30 && !differs; ++seed) {
        std::vector<std::vector<std::vector<int>>> random_table(4, std::vector<std::vector<int>>(3));
        std::uint64_t state = seed;
        for (auto& root : random_table) {
            for (auto& reply : root) {
                for (int a = 0; a < 5; ++a) {
                    state = state * 6364136223846793005ULL + 1442695040888963407ULL;
                    reply.push_back(static_cast<int>((state >> 40U) % 100));
                }
            }
        }
        StrategyConfig with;
        with.seed = seed;
        StrategyConfig without = with;
        without.mode = StrategyMode::NoTabu;
        std::vector<StrategyRoot> roots;
        std::size_t a = 0;
        std::size_t b = 0;
        const auto tabu = run_strategy_search(make_problem(random_table, roots, 1000, a), with);
        const auto plain = run_strategy_search(make_problem(random_table, roots, 1000, b), without);
        differs = tabu.revisits != plain.revisits;
    }
    expect(differs, "tabu must change the revisit count on some fixture");
}

// {
//   責務: [test_limits_and_strategy_engine: 制限の検証・停止理由・履歴つき評価・戦略Engineの合法性を検証する],
//   引数: [なし],
//   戻り値: [なし],
//   処理: [1: depth_limit の0と巨大値、時間0を確認する] [2: 評価済みだけの反復でも停止を確認する]
//   [3: 千日手の引分が評価に出ることを確認する] [4: 戦略Engineの決定性とfallbackを確認する]
// }
void test_limits_and_strategy_engine() {
    using namespace kadoka::tabu;
    using namespace kadoka::shogi;

    const Position start = Position::startpos();
    const auto legal = generate_legal_moves(start);

    PureTabuSearchEngine control;
    SearchLimits limits;
    limits.node_limit = 3000;
    limits.depth_limit = 0U;
    expect(control.search(start, limits).depth == 2, "depth_limit 0 must use the default depth");
    limits.depth_limit = 4294967295U;
    const SearchResult huge = control.search(start, limits);
    expect(is_legal_move(legal, huge.best_move) && huge.nodes <= 3000 && huge.depth <= kMaxMinimaxDepth,
           "huge depth_limit must be clamped");

    SearchLimits no_time;
    no_time.time_limit = std::chrono::milliseconds(0);
    const SearchResult expired = control.search(start, no_time);
    expect(expired.nodes == 0 && expired.depth == 0 && expired.info.find("cause=time_limit") != std::string::npos,
           "expired time must report a time_limit fallback");

    TabuConfig config;
    int checks = 0;
    config.should_stop = [&checks] { return ++checks > 5; };
    const auto timed = run_tabu_search(2, config, [](std::size_t) { return std::optional<int>(1); });
    expect(timed.stop == StopReason::TimeLimit && timed.iterations == 5,
           "cached-only iterations must still check the time limit");

    // 玉の往復を3巡した履歴。現局面から玉を戻すと同じ局面が4回目になる
    Position position = Position::from_sfen("4k4/9/9/9/9/9/9/9/R3K4 b - 1");
    std::vector<Position> history{position};
    const auto play = [&](int from_file, int from_rank, int to_file, int to_rank) {
        for (const auto& move : generate_legal_moves(position)) {
            if (move.from && static_cast<int>(move.from->file) == from_file &&
                static_cast<int>(move.from->rank) == from_rank && static_cast<int>(move.to.file) == to_file &&
                static_cast<int>(move.to.rank) == to_rank && !move.promote) {
                position = position.after_move(move);
                history.push_back(position);
                return;
            }
        }
        throw std::runtime_error("fixture move must be legal");
    };
    const Position first = position;
    const auto king = [&]() {
        for (const auto& move : generate_legal_moves(first)) {
            const auto& piece = first.at(*move.from);
            if (piece.type == PieceType::King) {
                return move;
            }
        }
        throw std::runtime_error("king move must exist");
    }();
    Move reply{};
    {
        const Position after = first.after_move(king);
        reply = generate_legal_moves(after).front();
    }
    const int kf = static_cast<int>(king.from->file);
    const int kr = static_cast<int>(king.from->rank);
    const int kt = static_cast<int>(king.to.file);
    const int ks = static_cast<int>(king.to.rank);
    const int wf = static_cast<int>(reply.from->file);
    const int wr = static_cast<int>(reply.from->rank);
    const int wt = static_cast<int>(reply.to.file);
    const int ws = static_cast<int>(reply.to.rank);
    for (int cycle = 0; cycle < 2; ++cycle) {
        play(kf, kr, kt, ks);
        play(wf, wr, wt, ws);
        play(kt, ks, kf, kr);
        play(wt, ws, wf, wr);
    }
    play(kf, kr, kt, ks);
    play(wf, wr, wt, ws);
    play(kt, ks, kf, kr);
    // 後手番。後手が玉を戻すと初期局面が4回目で引分。飛車の分だけ劣勢の後手は引分(0)を選ぶ
    SearchLimits wide;
    wide.node_limit = 2000000;
    wide.depth_limit = 1U;
    PureTabuOptions all;
    all.neighborhood_size = 100;
    PureTabuSearchEngine aware(all);
    const SearchResult drawn = aware.search(SearchRequest{position, wide, {history}});
    expect(drawn.score_cp == 0, "history must turn the repeating move into a draw");
    const SearchResult blind = aware.search(position, wide);
    expect(blind.score_cp < 0, "without history the same position must stay losing");

    PureTabuStrategyEngine strategy;
    SearchLimits budget;
    budget.node_limit = 5000;
    const SearchResult a = strategy.search(start, budget);
    const SearchResult b = strategy.search(start, budget);
    expect(is_legal_move(legal, a.best_move) && a.nodes <= 5000 && a.depth == 3, "strategy result must be legal");
    expect(same_move(a.best_move, b.best_move) && a.info == b.info && a.nodes == b.nodes,
           "strategy search must be deterministic");
    budget.node_limit = 1;
    const SearchResult fallback = strategy.search(start, budget);
    expect(is_legal_move(legal, fallback.best_move) && fallback.depth == 0 &&
               fallback.info.find("stop=fallback cause=node_limit") != std::string::npos,
           "strategy fallback must be explicit");
    const SearchResult strategy_drawn = strategy.search(SearchRequest{position, wide, {history}});
    expect(strategy_drawn.score_cp == 0, "strategy search must use the history");
}

} // namespace

// {
//   責務: [main: Tabu Searchの純粋アルゴリズムとCore adapterの契約を検証する],
//   戻り値: [全検証成功時0、失敗時1],
//   処理: [1: 純粋アルゴリズムを検証する] [2: tenure と aspiration の効果を検証する] [3: Engine adapter を検証する] [4: 戦略探索と制限・履歴を検証する],
//   引数: [なし]
// }
int main() {
    try {
        test_pure_algorithm();
        test_tenure_and_aspiration();
        test_engine_adapter();
        test_no_legal_moves();
        test_strategy_algorithm();
        test_limits_and_strategy_engine();
    } catch (const std::exception& error) {
        std::cerr << error.what() << "\n";
        return 1;
    }
    return 0;
}
