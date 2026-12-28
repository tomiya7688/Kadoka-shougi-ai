#include "kadoka/movegen.hpp"
#include "kadoka/repetition.hpp"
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

    SearchLimits huge_depth;
    huge_depth.node_limit = 3000;
    huge_depth.depth_limit = 0xFFFFFFFFU;
    const SearchResult huge = engine.search(start, huge_depth);
    expect(huge.depth == 8, "huge depth_limit must be clamped to the depth cap");
    expect(huge.info.find(" depth=8 ") != std::string::npos, "info must report the applied depth");
    expect(is_legal_move(legal, huge.best_move), "clamped depth must still return a legal move");

    // 3: 時間上限が0なら、反復の先頭で止まり評価せず合法fallbackを返す
    SearchLimits expired;
    expired.time_limit = std::chrono::milliseconds(0);
    const SearchResult timed = engine.search(start, expired);
    expect(timed.nodes == 0, "an expired time limit must stop before any evaluation");
    expect(is_legal_move(legal, timed.best_move), "expired time limit must return a legal fallback move");
    expect(timed.info.find("stop=fallback") != std::string::npos, "expired time limit must report fallback");

    // 6: 短い時間上限（1ms）と最大の深さでも、毎ノードの時間確認のため予算を大きく超えない（#542）。
    //    測定: 1 では約1.03ms で止まった（256 では約110ms）。上限50msは測定値の約50倍で、256 の超過を検出できる値
    SearchLimits short_budget;
    short_budget.node_limit = 1000000000;
    short_budget.depth_limit = 8U;
    short_budget.time_limit = std::chrono::milliseconds(1);
    const auto short_begin = std::chrono::steady_clock::now();
    const SearchResult shortened = engine.search(start, short_budget);
    const auto short_elapsed = std::chrono::steady_clock::now() - short_begin;
    expect(short_elapsed < std::chrono::milliseconds(50), "a 1ms time limit must not be overrun by more than 50ms");
    expect(is_legal_move(legal, shortened.best_move), "a short time limit must return a legal move");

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

// {
//   責務: [board_of: 局面のSFENのうち盤面部分（手番・持ち駒・手数を除く）を返す],
//   引数: [position: 対象の局面],
//   戻り値: [board: 盤面部分の文字列],
//   処理: [1: SFENを先頭の空白の手前まで切る],
//   副作用: [なし],
//   エラー: [なし]
// }
std::string board_of(const kadoka::shogi::Position& position) {
    const std::string sfen = position.to_sfen();
    return sfen.substr(0, sfen.find(' '));
}

// {
//   責務: [build_repetition_history: 玉2枚と先手の飛車の局面で、玉の往復を3周して同一局面が4回そろう履歴を作る],
//   処理: [1: 4手1周の盤面列を3周ぶん決める] [2: 各段で、次の盤面になる合法手を選んで局面を進める] [3: 進んだ局面を履歴に積む],
//   引数: [なし],
//   戻り値: [history: 初期局面から末尾までの局面列（13局面）],
//   副作用: [なし],
//   エラー: [盤面に合う合法手が無い時は std::runtime_error]
// }
std::vector<kadoka::shogi::Position> build_repetition_history() {
    using namespace kadoka::shogi;
    const std::vector<std::string> cycle{
        "4k4/9/9/9/9/9/9/9/R4K3", // 先手の玉が4i
        "5k3/9/9/9/9/9/9/9/R4K3", // 後手の玉が4a
        "5k3/9/9/9/9/9/9/9/R3K4", // 先手の玉が5i
        "4k4/9/9/9/9/9/9/9/R3K4", // 後手の玉が5a（初期局面と同じ盤面）
    };
    std::vector<Position> history{Position::from_sfen("4k4/9/9/9/9/9/9/9/R3K4 b - 1")};
    for (std::size_t step = 0; step < 12; ++step) {
        const std::string& target = cycle[step % cycle.size()];
        bool found = false;
        for (const Move& move : generate_legal_moves(history.back())) {
            const Position child = history.back().after_move(move);
            if (board_of(child) == target) {
                history.push_back(child);
                found = true;
                break;
            }
        }
        if (!found) {
            throw std::runtime_error("repetition history could not be built");
        }
    }
    return history;
}

/* {
  "責務": "test_repetition_history: 履歴で千日手が成立する根手を、探索が選ばないことを検証する（#542）",
  "引数": "なし",
  "戻り値": "なし",
  "処理": [
    "1: 玉の往復で同一局面が4回そろう履歴を作り、千日手になる根手の存在を Core の adjudicate_repetition で確かめる",
    "2: 履歴つき要求で探索すると、千日手になる根手（玉を5iから4iへ動かす手）を選ばないことを確かめる",
    "3: 選んだ根手の評価値が正（先手の飛車の利得）であることを確かめる"
  ]
}
*/
void test_repetition_history() {
    using namespace kadoka::tabu;
    using namespace kadoka::shogi;

    const std::vector<Position> history = build_repetition_history();
    const Position& root = history.back();
    const auto root_moves = generate_legal_moves(root);

    // 1: 千日手になる根手（先手の玉を5iから4iへ動かす手）を探し、履歴に足すと Draw になることを確かめる
    const std::string repeated_board = board_of(history[1]);
    std::optional<Move> drawing;
    for (const Move& move : root_moves) {
        if (board_of(root.after_move(move)) == repeated_board) {
            drawing = move;
            break;
        }
    }
    expect(drawing.has_value(), "the repeating king move must be legal at the root");
    std::vector<Position> extended = history;
    extended.push_back(root.after_move(*drawing));
    expect(adjudicate_repetition(extended).status == RepetitionStatus::Draw,
           "the repeating king move must complete a fourfold repetition");

    // 2: 履歴つき要求で探索し、千日手になる根手を選ばないことを確かめる
    SearchLimits limits;
    limits.node_limit = 200000;
    PureTabuSearchEngine engine;
    const SearchRequest request{root, limits, SearchHistoryView{std::span<const Position>(history)}};
    const SearchResult result = engine.search(request);
    expect(is_legal_move(root_moves, result.best_move), "the repetition search must return a legal move");
    expect(!same_move(result.best_move, *drawing), "the search must avoid the move that completes a repetition");

    // 3: 先手は飛車の分だけ優勢なので、選んだ根手の評価値は正になる
    expect(result.score_cp > 0, "the chosen move must keep the material advantage of the side to move");
}

} // namespace

// {
//   責務: [main: Tabu Searchの純粋アルゴリズムとCore adapterの契約を検証する],
//   戻り値: [全検証成功時0、失敗時1],
//   処理: [1: 純粋アルゴリズムを検証する] [2: tenure と aspiration の効果を検証する] [3: Engine adapter を検証する]
//   [4: 合法手ゼロの局面を検証する] [5: 時間確認・深さ制限・履歴つき要求を検証する] [6: 千日手になる根手を避けることを検証する],
//   引数: [なし]
// }
int main() {
    try {
        test_pure_algorithm();
        test_tenure_and_aspiration();
        test_engine_adapter();
        test_no_legal_moves();
        test_time_check_and_depth();
        test_repetition_history();
    } catch (const std::exception& error) {
        std::cerr << error.what() << "\n";
        return 1;
    }
    return 0;
}
