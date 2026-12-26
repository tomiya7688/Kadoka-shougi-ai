#include "kadoka/movegen.hpp"
#include "kadoka/tabu/pure_tabu_engine.hpp"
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

/* {
  "責務": "test_time_limit_hard_stop: 時間上限（hard deadline）で探索が直ちに止まり、合法手を返すことを検証する",
  "引数": "なし",
  "戻り値": "なし",
  "処理": [
    "1: 時間上限0msと大きなノード上限を与えて探索する",
    "2: 合法手を返し、停止理由が予算切れか合法fallbackであることを確認する",
    "3: 時計の確認間隔（256ノード）の内側でノード数が止まることを確認する"
  ]
}
*/
void test_time_limit_hard_stop() {
    using namespace kadoka::tabu;
    using namespace kadoka::shogi;

    const Position start = Position::startpos();
    const auto legal = generate_legal_moves(start);

    PureTabuSearchEngine engine;
    SearchLimits limits;
    limits.node_limit = 1000000;
    limits.time_limit = std::chrono::milliseconds(0);
    const SearchResult result = engine.search(start, limits);
    expect(is_legal_move(legal, result.best_move), "time-limited move must be legal");
    expect(result.info.find("stop=budget_exhausted") != std::string::npos ||
               result.info.find("stop=fallback") != std::string::npos,
           "time limit 0 must stop by budget or use the fallback");
    // 時計は256ノードごとに確認する（src/pure_tabu_engine.cpp の kClockCheckInterval）。上限0msなので最初の確認で止まる
    expect(result.nodes <= 256, "time limit 0 must stop at the first clock check");
}

/* {
  "責務": "test_score_sign_perspective: 評価値が手番側の視点で符号を反転することを検証する",
  "引数": "なし",
  "戻り値": "なし",
  "処理": [
    "1: 先手が持ち駒の飛を持つ局面を、先手番と後手番で探索する",
    "2: 先手番では評価値が正、後手番では評価値が負になることを確認する"
  ]
}
*/
void test_score_sign_perspective() {
    using namespace kadoka::tabu;
    using namespace kadoka::shogi;

    // 先手だけが飛を持つ局面。手番側の評価は先手番で正、後手番で負になる（#485）
    const Position black_to_move = Position::from_sfen("4k4/9/9/9/9/9/9/9/4K4 b R 1");
    const Position white_to_move = Position::from_sfen("4k4/9/9/9/9/9/9/9/4K4 w R 1");

    PureTabuSearchEngine engine;
    SearchLimits limits;
    limits.node_limit = 20000;
    const SearchResult black = engine.search(black_to_move, limits);
    const SearchResult white = engine.search(white_to_move, limits);
    expect(black.score_cp > 0, "side to move with the extra rook must get a positive score");
    expect(white.score_cp < 0, "side to move without the extra rook must get a negative score");
}

/* {
  "責務": "test_cancel_hook_stops_search: 中断の口（cancel_check）が真を返すと探索が止まり、合法手を返すことを検証する",
  "引数": "なし",
  "戻り値": "なし",
  "処理": [
    "1: 常に中断を要求する cancel_check を設定して探索する",
    "2: 合法手を返し、停止理由が予算切れか合法fallbackであることを確認する",
    "3: 中断の確認間隔（256ノード）の内側で止まることを確認する"
  ],
  "補足": "cancel は SearchLimits に無いため、口の試験だけを行う（本番の中断の接続は #305 に依存）"
}
*/
void test_cancel_hook_stops_search() {
    using namespace kadoka::tabu;
    using namespace kadoka::shogi;

    const Position start = Position::startpos();
    const auto legal = generate_legal_moves(start);

    PureTabuOptions options;
    options.cancel_check = [] { return true; };
    PureTabuSearchEngine engine(options);
    SearchLimits limits;
    limits.node_limit = 1000000;
    const SearchResult result = engine.search(start, limits);
    expect(is_legal_move(legal, result.best_move), "cancelled move must be legal");
    expect(result.info.find("stop=budget_exhausted") != std::string::npos ||
               result.info.find("stop=fallback") != std::string::npos,
           "cancel hook must stop by budget or use the fallback");
    expect(result.nodes <= 256, "cancel hook must stop at the first check");
}

/* {
  "責務": "test_convergence_record: 直前の探索の最良値の推移が単調で、最後の値が結果の評価値と一致することを検証する",
  "引数": "なし",
  "戻り値": "なし",
  "処理": [
    "1: 通常の探索をして収束の記録を得る",
    "2: 記録が空でなく、値が減らないことを確認する",
    "3: 記録の最後の値が結果の評価値と一致することを確認する"
  ]
}
*/
void test_convergence_record() {
    using namespace kadoka::tabu;
    using namespace kadoka::shogi;

    PureTabuSearchEngine engine;
    SearchLimits limits;
    limits.node_limit = 20000;
    const SearchResult result = engine.search(Position::startpos(), limits);
    const auto& history = engine.last_best_history();
    expect(!history.empty(), "convergence record must not be empty after a search");
    for (std::size_t i = 1; i < history.size(); ++i) {
        expect(history[i] >= history[i - 1], "convergence record must be monotone");
    }
    expect(history.back() == result.score_cp, "last convergence value must equal the result score");
}

} // namespace

// {
//   責務: [main: Tabu Searchの純粋アルゴリズムとCore adapterの契約を検証する],
//   戻り値: [全検証成功時0、失敗時1],
//   処理: [1: 純粋アルゴリズムを検証する] [2: tenure と aspiration の効果を検証する] [3: Engine adapter を検証する] [4: 合法手ゼロと時間上限の停止を検証する] [5: 評価値の視点と符号を検証する] [6: 中断の口と収束の記録を検証する],
//   引数: [なし]
// }
int main() {
    try {
        test_pure_algorithm();
        test_tenure_and_aspiration();
        test_engine_adapter();
        test_no_legal_moves();
        test_time_limit_hard_stop();
        test_score_sign_perspective();
        test_cancel_hook_stops_search();
        test_convergence_record();
    } catch (const std::exception& error) {
        std::cerr << error.what() << "\n";
        return 1;
    }
    return 0;
}
