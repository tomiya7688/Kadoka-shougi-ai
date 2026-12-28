#include "kadoka/movegen.hpp"
#include "kadoka/tabu/pure_tabu_engine.hpp"
#include "kadoka/tabu/tabu_search.hpp"

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <iostream>
#include <optional>
#include <span>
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

/* {
  "責務": "test_time_check_and_depth: 時間確認の反復境界・深さ制限の変換・履歴つき要求の契約を検証する（#542）",
  "引数": "なし",
  "戻り値": "なし",
  "処理": [
    "1: 評価済みの候補だけで進む反復でも time_up が止めることを確かめる",
    "2: 深さ制限の0は既定値、巨大値は上限に丸め、報告する深さを確かめる",
    "3: 期限切れの時間上限では評価せず合法fallbackを返すことを確かめる",
    "4: 履歴つき要求で履歴の末尾が局面と合わない・空の時は例外にすることを確かめる",
    "5: ノード上限で評価の一部が終わった時は stop=node_limit と書き、fallback にしないことを確かめる（時間上限と区別する）"
  ]
}
*/
void test_time_check_and_depth() {
    using namespace kadoka::tabu;
    using namespace kadoka::shogi;

    // 1: 評価関数を呼ばない反復でも、反復の先頭の停止判定で止まる
    {
        TabuConfig config;
        config.neighborhood_size = 1;
        config.tenure = 0;
        config.max_iterations = 100;
        std::size_t time_checks = 0;
        config.time_up = [&time_checks]() { return ++time_checks >= 3; };
        const std::vector<int> scores{5, 4, 3};
        std::size_t calls = 0;
        const RootScorer scorer = make_scorer(scores, 100, calls);
        const TabuResult result = run_tabu_search(3, config, scorer);
        expect(result.stop == StopReason::BudgetExhausted, "time_up must stop the search as budget exhausted");
        expect(result.iterations == 2, "time_up at the third check must stop after two iterations");
    }

    const Position start = Position::startpos();
    const auto legal = generate_legal_moves(start);
    PureTabuSearchEngine engine;

    // 2: 深さ制限の0は既定値（2）に置き換え、巨大値は上限（8）に丸めて報告する
    SearchLimits zero_depth;
    zero_depth.node_limit = 3000;
    zero_depth.depth_limit = 0U;
    const SearchResult zero = engine.search(start, zero_depth);
    expect(zero.depth == 2, "depth_limit 0 must fall back to the configured depth");
    expect(is_legal_move(legal, zero.best_move), "depth_limit 0 must still return a legal move");
    // 停止理由: 評価が一部終わった後にノード上限で止まったら node_limit と書く（時間上限と区別する）。
    // 1根手の評価は約31ノードなので、上限100では数手だけ評価して止まる
    SearchLimits small_nodes;
    small_nodes.node_limit = 100;
    const SearchResult partial = engine.search(start, small_nodes);
    expect(partial.info.find("stop=node_limit") != std::string::npos,
           "node budget stop must be reported as node_limit");
    expect(partial.info.find("stop=fallback") == std::string::npos,
           "a partly evaluated search must not report fallback");
    expect(is_legal_move(legal, partial.best_move), "node budget stop must return a legal move");

    // 評価が終わる条件では、上限8を超える深さは上限に丸める（持ち駒の無い玉だけの局面）
    SearchLimits capped_depth;
    capped_depth.node_limit = 2000000;
    capped_depth.depth_limit = 0xFFFFFFFFU;
    PureTabuOptions one_evaluation;
    one_evaluation.max_evaluations = 1;
    PureTabuSearchEngine single(one_evaluation);
    const SearchResult capped = single.search(Position::from_sfen("4k4/9/9/9/9/9/9/9/4K4 b - 1"), capped_depth);
    expect(capped.depth == 8, "huge depth_limit must be clamped to the depth cap");

    SearchLimits huge_depth;
    huge_depth.node_limit = 3000;
    huge_depth.depth_limit = 0xFFFFFFFFU;
    const SearchResult huge = engine.search(start, huge_depth);
    // 深さ8は3000ノードで1手も評価できないので、実際の深さは0と報告する
    expect(huge.depth == 0, "a fallback must report no evaluated depth");
    expect(huge.info.find(" depth=0 ") != std::string::npos, "info must report the evaluated depth");
    expect(is_legal_move(legal, huge.best_move), "clamped depth must still return a legal move");

    // 3: 時間上限が0なら、反復の先頭で止まり評価せず合法fallbackを返す
    SearchLimits expired;
    expired.time_limit = std::chrono::milliseconds(0);
    const SearchResult timed = engine.search(start, expired);
    expect(timed.nodes == 0, "an expired time limit must stop before any evaluation");
    expect(is_legal_move(legal, timed.best_move), "expired time limit must return a legal fallback move");
    expect(timed.info.find("stop=fallback") != std::string::npos, "expired time limit must report fallback");

    // 4: 履歴つき要求は末尾が局面と一致する時だけ受け付け、同じ結果を返す
    SearchLimits limits;
    limits.node_limit = 5000;
    expect(engine.history_aware(), "pure tabu engine must report history awareness");
    const std::vector<Position> history{start};
    const SearchRequest request{start, limits, SearchHistoryView{std::span<const Position>(history)}};
    const SearchResult with_history = engine.search(request);
    const SearchResult plain = engine.search(start, limits);
    expect(same_move(with_history.best_move, plain.best_move) && with_history.nodes == plain.nodes,
           "a one-position history must give the same result as the plain search");

    bool empty_rejected = false;
    try {
        const SearchRequest empty{start, limits, SearchHistoryView{}};
        (void)engine.search(empty);
    } catch (const std::invalid_argument&) {
        empty_rejected = true;
    }
    expect(empty_rejected, "empty history must be rejected");

    const Position other = Position::from_sfen("4k4/9/9/9/9/9/9/9/4K4 b - 1");
    bool mismatch_rejected = false;
    try {
        const SearchRequest mismatch{other, limits, SearchHistoryView{std::span<const Position>(history)}};
        (void)engine.search(mismatch);
    } catch (const std::invalid_argument&) {
        mismatch_rejected = true;
    }
    expect(mismatch_rejected, "history not ending at the position must be rejected");
}

/* {
  "責務": "test_structured_and_random: 構造的近傍・ランダム非復元の決定性・予算・再訪・aspirationの契約を検証する（#542）",
  "引数": "なし",
  "戻り値": "なし",
  "処理": [
    "1: ランダム非復元が各候補を1回だけ評価し評価回数上限で止まることを確かめる",
    "2: 構造的近傍の移動が移動元か移動先の共有か再出発であることを確かめる",
    "3: aspiration が tabu の候補を大域最良の更新時だけ許すことを確かめる",
    "4: Engine の各方法が合法手を返し決定的であることを確かめる"
  ]
}
*/
void test_structured_and_random() {
    using namespace kadoka::tabu;
    using namespace kadoka::shogi;

    const std::vector<int> scores{1, 2, 3, 4, 5, 6, 7, 8, 9};
    // 3x3 の格子（移動元が行、移動先が列）
    std::vector<CandidateAttributes> grid;
    for (int i = 0; i < 9; ++i) {
        grid.push_back({i / 3, i % 3, false});
    }
    TabuConfig config;
    config.seed = 3;
    config.neighborhood_size = 2;
    config.max_iterations = 20;

    std::size_t calls = 0;
    TabuConfig limited = config;
    limited.max_evaluations = 4;
    const TabuResult random = run_random_search(9, limited, make_scorer(scores, 100, calls));
    expect(random.stop == StopReason::BudgetExhausted && calls == 4, "random search must stop at the evaluation cap");
    for (std::size_t i = 0; i < random.trace.size(); ++i) {
        for (std::size_t j = i + 1; j < random.trace.size(); ++j) {
            expect(random.trace[i] != random.trace[j], "random search must not revisit");
        }
    }

    std::size_t structured_calls = 0;
    const TabuResult walk = run_structured_tabu_search(grid, config, make_scorer(scores, 100, structured_calls));
    expect(walk.evaluations == structured_calls && structured_calls <= 9, "each candidate is evaluated once");
    expect(walk.best_score == 9, "enough iterations must reach the best candidate");
    expect(walk.trace_scores.size() == walk.trace.size(), "trace scores must match the trace");
    if (walk.restarts == 0) {
        for (std::size_t i = 1; i < walk.trace.size(); ++i) {
            const auto& a = grid[walk.trace[i - 1]];
            const auto& b = grid[walk.trace[i]];
            expect(a.origin == b.origin || a.target == b.target, "a move must stay in the neighbourhood");
        }
    }

    std::size_t limited_calls = 0;
    const TabuResult stopped = run_structured_tabu_search(grid, limited, make_scorer(scores, 100, limited_calls));
    expect(stopped.stop == StopReason::BudgetExhausted && limited_calls == 4, "structured search must obey the cap");

    // aspiration: 全候補が同じ移動先で、移動元が属性。長い tenure でも大域最良の更新なら tabu へ移れる
    bool aspiration_matters = false;
    for (std::uint64_t seed = 0; seed < 50 && !aspiration_matters; ++seed) {
        TabuConfig on = config;
        on.seed = seed;
        on.tenure = 8;
        on.stagnation_limit = 0;
        TabuConfig off = on;
        off.aspiration_on_best_update = false;
        std::size_t on_calls = 0;
        std::size_t off_calls = 0;
        aspiration_matters = run_structured_tabu_search(grid, on, make_scorer(scores, 100, on_calls)).trace !=
                             run_structured_tabu_search(grid, off, make_scorer(scores, 100, off_calls)).trace;
    }
    expect(aspiration_matters, "aspiration must change at least one walk");

    const Position start = Position::startpos();
    const auto legal = generate_legal_moves(start);
    SearchLimits limits;
    limits.node_limit = 5000;
    for (const SearchMethod method : {SearchMethod::StructuredTabu, SearchMethod::Random}) {
        PureTabuOptions options;
        options.method = method;
        options.max_evaluations = 8;
        PureTabuSearchEngine engine(options);
        const SearchResult first = engine.search(start, limits);
        const SearchResult second = engine.search(start, limits);
        expect(is_legal_move(legal, first.best_move), "every method must return a legal move");
        expect(same_move(first.best_move, second.best_move) && first.info == second.info, "methods must be stable");
        expect(first.info.find("stop=evaluation_limit") != std::string::npos, "evaluation cap must be reported");
    }
}

/* {
  "責務": "test_repetition: 根手の評価が千日手（引き分け）と連続王手（反則側の負け）を履歴で判定することを検証する（#542）",
  "引数": "なし",
  "戻り値": "なし",
  "処理": [
    "1: 王手の無い往復を4回目の直前まで積み、戻す手の値が0になることを確かめる",
    "2: 飛車の連続王手の往復で、玉を戻す後手には勝ち、王手を掛け直す先手には負けの値になることを確かめる"
  ]
}
*/
void test_repetition() {
    using namespace kadoka::tabu;
    using namespace kadoka::shogi;

    const auto square = [](int file, int rank) {
        return Square{static_cast<std::uint8_t>(file), static_cast<std::uint8_t>(rank)};
    };
    const auto step = [&square](int from_file, int from_rank, int to_file, int to_rank) {
        Move move;
        move.from = square(from_file, from_rank);
        move.to = square(to_file, to_rank);
        return move;
    };
    // 往復の手順を length 手積み、次に target を指した時の根手の評価値を返す
    const auto score_of = [](const std::string& sfen, const std::vector<Move>& cycle, std::size_t length) {
        std::vector<Position> history{Position::from_sfen(sfen)};
        for (std::size_t i = 0; i < length; ++i) {
            expect(is_legal_move(generate_legal_moves(history.back()), cycle[i % cycle.size()]),
                   "cycle move must be legal");
            history.push_back(history.back().after_move(cycle[i % cycle.size()]));
        }
        PureTabuOptions options;
        options.method = SearchMethod::Random;
        options.minimax_depth = 1;
        const PureTabuSearchEngine engine(options);
        SearchLimits limits;
        limits.node_limit = 1000000;
        const TabuAnalysis analysis = engine.analyze(history.back(), limits, history);
        const auto legal = generate_legal_moves(history.back());
        for (std::size_t i = 0; i < legal.size(); ++i) {
            if (same_move(legal[i], cycle[length % cycle.size()])) {
                return analysis.root_scores[i].value();
            }
        }
        throw std::runtime_error("repeating move must be legal");
    };

    const std::vector<Move> quiet{step(5, 9, 4, 9), step(5, 1, 4, 1), step(4, 9, 5, 9), step(4, 1, 5, 1)};
    expect(score_of("4k4/9/9/9/9/9/9/8R/4K4 b - 1", quiet, 11) == 0, "fourfold repetition must score as a draw");

    const std::vector<Move> checks{step(4, 8, 5, 8), step(5, 1, 4, 1), step(5, 8, 4, 8), step(4, 1, 5, 1)};
    const std::string checking = "4k4/9/9/9/9/9/9/5R3/K8 b - 1";
    expect(score_of(checking, checks, 11) > 20000, "the checked side must win by perpetual check");
    expect(score_of(checking, checks, 12) < -20000, "the checking side must lose by perpetual check");
}

} // namespace

// {
//   責務: [main: Tabu Searchの純粋アルゴリズムとCore adapterの契約を検証する],
//   戻り値: [全検証成功時0、失敗時1],
//   処理: [1: 純粋アルゴリズムを検証する] [2: tenure と aspiration の効果を検証する] [3: Engine adapter を検証する]
//   [4: 合法手ゼロの局面を検証する] [5: 時間確認・深さ制限・履歴つき要求を検証する] [6: 構造的近傍・ランダム非復元・千日手を検証する],
//   引数: [なし]
// }
int main() {
    try {
        test_pure_algorithm();
        test_tenure_and_aspiration();
        test_engine_adapter();
        test_no_legal_moves();
        test_time_check_and_depth();
        test_structured_and_random();
        test_repetition();
    } catch (const std::exception& error) {
        std::cerr << error.what() << "\n";
        return 1;
    }
    return 0;
}
