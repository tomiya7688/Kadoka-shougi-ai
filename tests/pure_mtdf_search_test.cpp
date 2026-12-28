#include "kadoka/alpha_beta/alpha_beta_search.hpp"
#include "kadoka/best/participant_registry.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/mtdf/mtdf_search.hpp"
#include "kadoka/mtdf/pure_mtdf_engine.hpp"
#include "kadoka/repetition.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using kadoka::alpha_beta::AlphaBetaSearch;
using kadoka::alpha_beta::MaterialEvaluator;
using kadoka::alpha_beta::SearchOptions;
using kadoka::mtdf::MtdfOptions;
using kadoka::mtdf::MtdfResult;
using kadoka::mtdf::MtdfSearch;
using kadoka::shogi::Move;
using kadoka::shogi::Position;
using kadoka::shogi::Square;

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
//   処理: [1: 移動元の有無と値を比べる] [2: 移動先・打つ駒・成りを比べる],
//   副作用: [なし],
//   エラー: [なし]
// }
bool same_move(const Move& lhs, const Move& rhs) {
    return lhs.from == rhs.from && lhs.to == rhs.to && lhs.drop_piece == rhs.drop_piece && lhs.promote == rhs.promote;
}

// {
//   責務: [is_legal: 指し手が合法手の一覧に含まれるかを調べる],
//   引数: [position: 局面] [move: 調べる指し手],
//   戻り値: [合法手なら true],
//   処理: [1: Core の合法手を生成する] [2: 移動元・移動先・打つ駒・成りの全てが一致する手があるかを調べる],
//   副作用: [なし],
//   エラー: [なし]
// }
bool is_legal(const Position& position, const Move& move) {
    for (const auto& legal : kadoka::shogi::generate_legal_moves(position)) {
        if (legal.from == move.from && legal.to == move.to && legal.drop_piece == move.drop_piece &&
            legal.promote == move.promote) {
            return true;
        }
    }
    return false;
}

// {
//   責務: [minimax_score: 同じ評価関数のαβ探索（Reference）で、指定の深さの根の値を求める],
//   引数: [position: 局面] [depth: 探索する深さ（1以上）],
//   戻り値: [score: 手番側の視点の値],
//   処理: [1: αβ探索を指定の深さまで行う] [2: 完了した深さの値を返す],
//   副作用: [なし],
//   エラー: [なし]
// }
int minimax_score(const Position& position, int depth) {
    const MaterialEvaluator evaluator;
    SearchOptions options;
    options.max_depth = depth;
    options.node_limit = 100000000;
    return AlphaBetaSearch(evaluator).search(position, options).score;
}

// {
//   責務: [fixtures: 検証に使う固定の局面を返す（起点局面、駒の取り合いがある局面、白番の1手詰みの局面）],
//   戻り値: [positions: 局面の一覧],
//   処理: [1: 固定のSFENから局面を作る],
//   副作用: [なし],
//   エラー: [SFEN が不正なら例外]
// }
std::vector<Position> fixtures() {
    return {
        Position::startpos(),
        Position::from_sfen("k8/9/9/9/4R4/9/9/4b4/K8 b - 1"),
        Position::from_sfen("4k4/9/9/9/9/9/9/9/4KG3 b - 1"),
        Position::from_sfen("8K/r8/7kg/9/9/9/9/9/9 w - 1"),
    };
}

// {
//   責務: [test_matches_alpha_beta_values: MTD(f)の根の値が、同じ評価関数と深さのαβ探索（Reference）と一致することを検証する],
//   処理: [1: 固定の局面と深さ1から3で MTD(f) の値を求める] [2: αβ探索の値と比べる] [3: 不一致なら失敗にする],
//   引数: [なし],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [不一致の時は std::runtime_error]
// }
void test_matches_alpha_beta_values() {
    const MaterialEvaluator evaluator;
    const MtdfSearch search(evaluator);
    for (const auto& position : fixtures()) {
        for (int depth = 1; depth <= 3; ++depth) {
            MtdfOptions options;
            options.max_depth = depth;
            const MtdfResult result = search.search(position, options);
            expect(!result.stopped, "search must complete without limits");
            expect(result.depth_reached == depth, "every depth must complete without limits");
            expect(result.score == minimax_score(position, depth),
                   "MTD(f) root value must equal the alpha-beta reference value");
        }
    }
}

// {
//   責務: [test_best_move_has_reference_value: 返した最善手の値が、その手を指した後のαβ探索の値の符号反転と一致することを検証する],
//   処理: [1: 深さ2と3で最善手を求める] [2: 最善手の後の局面をαβ探索（深さ-1）で評価し、符号を反転する] [3: 根の値と比べる],
//   引数: [なし],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [不一致の時は std::runtime_error]
// }
void test_best_move_has_reference_value() {
    const MaterialEvaluator evaluator;
    const MtdfSearch search(evaluator);
    for (const auto& position : fixtures()) {
        for (int depth = 2; depth <= 3; ++depth) {
            MtdfOptions options;
            options.max_depth = depth;
            const MtdfResult result = search.search(position, options);
            expect(result.best_move.has_value(), "a position with legal moves must return a move");
            expect(is_legal(position, *result.best_move), "the returned move must be legal");
            // 詰みの値は、子を根にする参照探索では手数の起点が1つずれるため比べない（詰みは test_mate_in_one_is_found で確かめる）
            if (result.score >= kadoka::alpha_beta::kMateScore - 1000) {
                continue;
            }
            const Position child = position.after_move(*result.best_move);
            expect(-minimax_score(child, depth - 1) == result.score,
                   "the returned move must have the root value found by the reference");
        }
    }
}

// {
//   責務: [test_transposition_table_is_only_a_cache: 置換表の有無で根の値が変わらないことを検証する（履歴に依らない鍵の確認）],
//   処理: [1: 固定の局面を置換表あり・なしで深さ3まで探索する] [2: 値が一致することを確かめる] [3: ノード数は記録し、大小は検証しない],
//   引数: [なし],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [値が違う時は std::runtime_error]
// }
void test_transposition_table_is_only_a_cache() {
    const MaterialEvaluator evaluator;
    const MtdfSearch search(evaluator);
    for (const auto& position : fixtures()) {
        MtdfOptions with_tt;
        with_tt.max_depth = 3;
        MtdfOptions without_tt = with_tt;
        without_tt.use_transposition_table = false;
        const MtdfResult a = search.search(position, with_tt);
        const MtdfResult b = search.search(position, without_tt);
        expect(a.score == b.score, "the transposition table must not change the root value");
        expect(a.depth_reached == b.depth_reached, "the transposition table must not change the completed depth");
    }
}

// {
//   責務: [test_previous_guess_is_only_a_hint: 前の深さの値を初期推定にしても、しなくても根の値が変わらないことを検証する],
//   処理: [1: 固定の局面で初期推定の使用あり・なしを比べる] [2: 値が一致することを確かめる],
//   引数: [なし],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [値が違う時は std::runtime_error]
// }
void test_previous_guess_is_only_a_hint() {
    const MaterialEvaluator evaluator;
    const MtdfSearch search(evaluator);
    for (const auto& position : fixtures()) {
        MtdfOptions guessed;
        guessed.max_depth = 3;
        MtdfOptions plain = guessed;
        plain.use_previous_guess = false;
        expect(search.search(position, guessed).score == search.search(position, plain).score,
               "the initial guess must not change the converged root value");
    }
}

// {
//   責務: [test_mate_in_one_is_found: 白番の1手詰みを見つけ、詰みの値と手を返すことを検証する],
//   処理: [1: 9b の飛車を 9a に動かす1手詰みの局面で深さ1の探索をする] [2: 値が詰み点から1手を引いた値と一致することを確かめる] [3: 手が 9b から 9a の指し手であることを確かめる],
//   引数: [なし],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [不一致の時は std::runtime_error]
// }
void test_mate_in_one_is_found() {
    const Position position = Position::from_sfen("8K/r8/7kg/9/9/9/9/9/9 w - 1");
    const MaterialEvaluator evaluator;
    MtdfOptions options;
    options.max_depth = 1;
    const MtdfResult result = MtdfSearch(evaluator).search(position, options);
    expect(result.best_move.has_value(), "the mate position must return a move");
    expect(result.score == kadoka::alpha_beta::kMateScore - 1, "mate in one must score as kMateScore minus one ply");
    // 1手詰みの手は複数あり得るため、返した手の後で相手に合法手が無いことを確かめる
    expect(kadoka::shogi::generate_legal_moves(position.after_move(*result.best_move)).empty(),
           "the returned move must leave the opponent without a legal move");
    expect(minimax_score(position, 1) == result.score, "the mate value must equal the alpha-beta reference");
}

// {
//   責務: [test_mated_side_has_no_move: 詰まされた側（合法手なし）の局面で、詰み点と空の手を返すことを検証する],
//   処理: [1: 1手詰みの局面に指した後の局面（黒番で合法手なし）を作る] [2: MTD(f)で探索する] [3: 手が空で、値が詰み点の負の値であることを確かめる],
//   引数: [なし],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [不一致の時は std::runtime_error]
// }
void test_mated_side_has_no_move() {
    const Position before = Position::from_sfen("8K/r8/7kg/9/9/9/9/9/9 w - 1");
    const Move mate{Square{9, 2}, Square{9, 1}, kadoka::shogi::PieceType::None, false};
    const Position mated = before.after_move(mate);
    expect(kadoka::shogi::generate_legal_moves(mated).empty(), "the fixture must be checkmate");
    const MaterialEvaluator evaluator;
    const MtdfResult result = MtdfSearch(evaluator).search(mated, MtdfOptions{});
    expect(!result.best_move.has_value(), "a mated side must return no move");
    expect(result.score == -kadoka::alpha_beta::kMateScore, "a mated side must score as minus kMateScore");
}

// {
//   責務: [test_node_limit_falls_back_to_legal_move: ノード上限で途中終了しても、合法手と上限の遵守を返すことを検証する],
//   処理: [1: 起点局面をノード上限1と40で探索する] [2: 途中終了になり、ノード数が上限以下であることを確かめる] [3: 手が合法であることを確かめる],
//   引数: [なし],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [違反の時は std::runtime_error]
// }
void test_node_limit_falls_back_to_legal_move() {
    const Position position = Position::startpos();
    const MaterialEvaluator evaluator;
    const MtdfSearch search(evaluator);
    for (const std::uint64_t limit : {std::uint64_t{1}, std::uint64_t{40}}) {
        MtdfOptions options;
        options.max_depth = 3;
        options.node_limit = limit;
        const MtdfResult result = search.search(position, options);
        expect(result.stopped, "a small node limit must stop the search");
        expect(result.depth_reached < 3, "a stopped search must not report the full depth");
        expect(result.nodes <= limit, "the search must not exceed the node limit");
        expect(result.best_move.has_value() && is_legal(position, *result.best_move),
               "a stopped search must return a legal move");
    }
}

// {
//   責務: [test_deterministic: 同じ局面と同じ設定なら、同じ結果を返すことを検証する],
//   処理: [1: 同じ設定で2回探索する] [2: 手・値・ノード数・零窓探索の回数が一致することを確かめる],
//   引数: [なし],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [不一致の時は std::runtime_error]
// }
void test_deterministic() {
    const Position position = Position::startpos();
    const MaterialEvaluator evaluator;
    const MtdfSearch search(evaluator);
    MtdfOptions options;
    options.max_depth = 3;
    const MtdfResult a = search.search(position, options);
    const MtdfResult b = search.search(position, options);
    expect(a.best_move.has_value() == b.best_move.has_value() &&
               (!a.best_move || same_move(*a.best_move, *b.best_move)) && a.score == b.score && a.nodes == b.nodes &&
               a.zero_window_searches == b.zero_window_searches,
           "the same input must give the same result");
    expect(a.zero_window_searches >= 1, "MTD(f) must search at least one zero window");
}

// {
//   責務: [test_invalid_options_are_rejected: 不正な設定を invalid_argument で拒否することを検証する],
//   処理: [1: 深さ0・ノード数0・置換表の項目数0（置換表あり）を試す] [2: 例外が出ることを確かめる] [3: 置換表なしなら項目数0でも通ることを確かめる],
//   引数: [なし],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [拒否されない時は std::runtime_error]
// }
void test_invalid_options_are_rejected() {
    const Position position = Position::startpos();
    const MaterialEvaluator evaluator;
    const MtdfSearch search(evaluator);
    MtdfOptions depth_zero;
    depth_zero.max_depth = 0;
    MtdfOptions node_zero;
    node_zero.node_limit = 0;
    MtdfOptions tt_zero;
    tt_zero.tt_max_entries = 0;
    for (const MtdfOptions& options : {depth_zero, node_zero, tt_zero}) {
        bool thrown = false;
        try {
            (void)search.search(position, options);
        } catch (const std::invalid_argument&) {
            thrown = true;
        }
        expect(thrown, "an invalid option must be rejected with invalid_argument");
    }
    MtdfOptions no_table = tt_zero;
    no_table.use_transposition_table = false;
    expect(search.search(position, no_table).depth_reached >= 1, "the table size is not checked without the table");
}

// {
//   責務: [test_engine_adapter: Engine adapter が合法手を返し、Registry の個体を作ることを検証する],
//   処理: [1: 名前と合法手を確かめる] [2: depth_limit で深さを指定する] [3: 個体の ID と hash が空でなく、同じ設定で再現することを確かめる],
//   引数: [なし],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [不一致の時は std::runtime_error]
// }
void test_engine_adapter() {
    const Position position = Position::startpos();
    kadoka::mtdf::PureMtdfSearchEngine engine;
    expect(engine.name() == kadoka::mtdf::kPureMtdfSearchId, "the engine name must be the registry id");
    kadoka::shogi::SearchLimits limits;
    limits.depth_limit = 2;
    const auto result = engine.search(position, limits);
    expect(is_legal(position, result.best_move), "the adapter must return a legal move");
    expect(result.depth == 2, "the adapter must report the depth it completed");
    expect(result.info.find("pure_mtdf_search") != std::string::npos, "the info must name the engine");

    const auto participant = kadoka::mtdf::make_pure_mtdf_participant();
    expect(kadoka::best::validate_participant(participant).empty(), "participant must pass validation");
    expect(participant.id.value.rfind("sha256:", 0) == 0, "participant id must be a sha256 id");
    expect(participant.id == kadoka::mtdf::make_pure_mtdf_participant().id, "the participant id must be stable");

    kadoka::best::ParticipantRegistry registry;
    registry.register_participant(participant);
    const kadoka::best::Participant* found = registry.find(participant.id);
    expect(found != nullptr && found->family == kadoka::mtdf::kPureMtdfSearchId,
           "registry must find the pure_mtdf_search participant");
}

// {
//   責務: [test_out_of_range_depth_uses_default: depth_limit が int の上限を超える時に既定値で探索することを検証する],
//   処理: [1: depth_limit = 2^31 で search し、例外が出ないことを確かめる] [2: 既定の max_depth を depth_limit に指定した結果と一致することを確かめる],
//   引数: [なし],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [不一致の時は std::runtime_error]
// }
void test_out_of_range_depth_uses_default() {
    const Position position = Position::startpos();
    kadoka::mtdf::PureMtdfSearchEngine engine;
    kadoka::shogi::SearchLimits out_of_range;
    out_of_range.depth_limit = 1u << 31;
    const auto by_default = engine.search(position, out_of_range);

    kadoka::shogi::SearchLimits default_depth;
    default_depth.depth_limit = static_cast<unsigned>(kadoka::mtdf::MtdfOptions{}.max_depth);
    const auto expected = engine.search(position, default_depth);
    expect(is_legal(position, by_default.best_move), "an out-of-range depth must still return a legal move");
    expect(by_default.depth == expected.depth && same_move(by_default.best_move, expected.best_move) &&
               by_default.score_cp == expected.score_cp,
           "an out-of-range depth must search with the default max_depth");
}

// {
//   責務: [test_time_limit_returns_completed_result: 期限の内外で、完了した結果と合法手を返すことを検証する],
//   処理: [1: 期限が十分長い時は、時間制限なしと同じ結果になることを確かめる] [2: 期限が1msの時は、合法手を返し、完了していなければ完了した深さだけを報告することを確かめる],
//   引数: [なし],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [違反の時は std::runtime_error]
// }
void test_time_limit_returns_completed_result() {
    const Position position = Position::startpos();
    const MaterialEvaluator evaluator;
    const MtdfSearch search(evaluator);
    MtdfOptions unlimited;
    unlimited.max_depth = 3;
    const MtdfResult expected = search.search(position, unlimited);

    MtdfOptions long_limit = unlimited;
    long_limit.time_limit = std::chrono::milliseconds(60000);
    const MtdfResult completed = search.search(position, long_limit);
    expect(!completed.stopped, "a long time limit must not stop the search");
    expect(completed.depth_reached == expected.depth_reached && completed.score == expected.score &&
               expected.best_move.has_value() && completed.best_move.has_value() &&
               same_move(*completed.best_move, *expected.best_move),
           "a long time limit must return the same result as no limit");

    MtdfOptions short_limit = unlimited;
    short_limit.time_limit = std::chrono::milliseconds(1);
    const MtdfResult cut = search.search(position, short_limit);
    expect(cut.best_move.has_value() && is_legal(position, *cut.best_move),
           "a time-limited search must return a legal move");
    if (cut.stopped) {
        expect(cut.depth_reached < 3, "a stopped search must not report the full depth");
    } else {
        expect(cut.depth_reached == expected.depth_reached && cut.score == expected.score,
               "a search that completed within the time limit must return the full result");
    }
}

// {
//   責務: [test_zero_window_bounds_are_consistent: fail-soft の境界が真の値と整合し、窓に丸めた fail-hard の値とも同じ側になることを検証する],
//   処理: [1: 真の値の前後の beta で零窓探索する] [2: 上界・下界の向きを確かめる] [3: 窓に丸めても同じ判定になることを確かめる],
//   引数: [なし],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [違反の時は std::runtime_error]
// }
void test_zero_window_bounds_are_consistent() {
    const MaterialEvaluator evaluator;
    const MtdfSearch search(evaluator);
    for (const auto& position : fixtures()) {
        for (int depth = 1; depth <= 3; ++depth) {
            const int truth = minimax_score(position, depth);
            for (const int beta : {truth - 100, truth, truth + 1, truth + 100}) {
                const auto value = search.probe(position, depth, beta, MtdfOptions{});
                expect(value.has_value(), "an unlimited probe must complete");
                expect(*value < beta ? truth <= *value : truth >= *value, "the fail-soft value must bound the truth");
                const int hard = std::clamp(*value, beta - 1, beta);
                expect((hard < beta) == (truth < beta), "the fail-hard value must agree with the truth");
            }
        }
    }
}

// {
//   責務: [test_aspiration_matches_mtdf: aspiration の対照が MTD(f) と同じ値を返すことを検証する],
//   処理: [1: 固定の局面を狭い窓と広い窓の aspiration で探索する] [2: MTD(f)の値と比べる] [3: 窓の半幅0を拒否することを確かめる],
//   引数: [なし],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [違反の時は std::runtime_error]
// }
void test_aspiration_matches_mtdf() {
    const MaterialEvaluator evaluator;
    const MtdfSearch search(evaluator);
    for (const auto& position : fixtures()) {
        const int expected = search.search(position, MtdfOptions{}).score;
        for (const int window : {1, 100000}) {
            MtdfOptions options;
            options.driver = kadoka::mtdf::Driver::Aspiration;
            options.aspiration_window = window;
            const MtdfResult result = search.search(position, options);
            expect(result.score == expected && result.depth_reached == 3, "aspiration must find the same value");
        }
    }
    MtdfOptions invalid;
    invalid.driver = kadoka::mtdf::Driver::Aspiration;
    invalid.aspiration_window = 0;
    bool thrown = false;
    try {
        (void)search.search(Position::startpos(), invalid);
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    expect(thrown, "a zero aspiration window must be rejected");
}

// {
//   責務: [test_cancel_stops_with_legal_move: 取り消し済みのフラグで、合法手を返して止まることを検証する],
//   処理: [1: フラグを立てて探索する] [2: 途中終了・深さ0・合法手を確かめる] [3: Engine の設定からも同じであることを確かめる],
//   引数: [なし],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [違反の時は std::runtime_error]
// }
void test_cancel_stops_with_legal_move() {
    const Position position = Position::startpos();
    const std::atomic<bool> cancel{true};
    const MaterialEvaluator evaluator;
    MtdfOptions options;
    options.cancel = &cancel;
    const MtdfResult result = MtdfSearch(evaluator).search(position, options);
    expect(result.stopped && result.depth_reached == 0 && result.nodes == 1, "a cancelled search must stop at once");
    expect(result.best_move.has_value() && is_legal(position, *result.best_move),
           "a cancelled search must return a legal move");
    kadoka::mtdf::PureMtdfOptions engine_options;
    engine_options.cancel = &cancel;
    kadoka::mtdf::PureMtdfSearchEngine engine(engine_options);
    const auto out = engine.search(position, kadoka::shogi::SearchLimits{});
    expect(out.depth == 0 && is_legal(position, out.best_move), "a cancelled engine must return a legal move");
}

// {
//   責務: [cycle_history: 両者の玉が往復する局面列を作る（最初の局面に戻る4手を cycles 回）],
//   引数: [start: 起点の局面] [plies: 指す手数],
//   戻り値: [history: 起点を含む局面列],
//   処理: [1: 先手玉 9i-8i、後手玉 9a-8a を往復させる],
//   副作用: [なし],
//   エラー: [なし]
// }
std::vector<Position> cycle_history(const Position& start, int plies) {
    const auto none = kadoka::shogi::PieceType::None;
    const Move cycle[] = {Move{Square{9, 9}, Square{8, 9}, none, false}, Move{Square{9, 1}, Square{8, 1}, none, false},
                          Move{Square{8, 9}, Square{9, 9}, none, false}, Move{Square{8, 1}, Square{9, 1}, none, false}};
    std::vector<Position> history{start};
    for (int ply = 0; ply < plies; ++ply) {
        history.push_back(history.back().after_move(cycle[ply % 4]));
    }
    return history;
}

// {
//   責務: [test_repetition_uses_history: 駒損の側が、4回目になる手で千日手の引き分けを選び、置換表と履歴なしの値に影響されないことを検証する],
//   処理: [1: 先手に飛車がある往復の局面列を11手作る（手番は駒損の後手）] [2: 履歴つきで値0と引き分けの手を確かめる] [3: 置換表なしでも同じことを確かめる]
//   [4: 4回目が済んだ根は手を返さないことを確かめる] [5: Engine の履歴つき探索と末尾の不一致の拒否を確かめる],
//   引数: [なし],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [違反の時は std::runtime_error]
// }
void test_repetition_uses_history() {
    const Position start = Position::from_sfen("k8/9/9/4R4/9/9/9/9/K8 b - 1");
    const auto history = cycle_history(start, 11);
    const Position& position = history.back();
    const MaterialEvaluator evaluator;
    const MtdfSearch search(evaluator);
    MtdfOptions options;
    options.max_depth = 3;
    expect(search.search(position, options).score < 0, "without history the material deficit must remain");
    options.history = history;
    for (const bool use_tt : {true, false}) {
        options.use_transposition_table = use_tt;
        const MtdfResult result = search.search(position, options);
        expect(result.score == 0 && result.depth_reached == 3, "the repetition draw must be found");
        expect(result.best_move.has_value() && is_legal(position, *result.best_move), "a move must be returned");
        std::vector<Position> extended = history;
        extended.push_back(position.after_move(*result.best_move));
        expect(kadoka::shogi::adjudicate_repetition(extended).status == kadoka::shogi::RepetitionStatus::Draw,
               "the returned move must complete the fourth occurrence");
    }

    const auto finished = cycle_history(start, 12);
    MtdfOptions over;
    over.history = finished;
    const MtdfResult ended = search.search(finished.back(), over);
    expect(!ended.best_move.has_value() && ended.score == 0, "a finished repetition must return no move");

    kadoka::mtdf::PureMtdfSearchEngine engine;
    expect(engine.history_aware(), "the engine must declare that it uses history");
    const kadoka::shogi::SearchRequest request{position, {}, {history}};
    expect(engine.search(request).score_cp == 0, "the engine must use the history");
    bool thrown = false;
    try {
        const kadoka::shogi::SearchRequest wrong{start, {}, {history}};
        (void)engine.search(wrong);
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    expect(thrown, "a history that ends elsewhere must be rejected");
}

} // namespace

// {
//   責務: [main: MTD(f)探索の純粋アルゴリズムと Engine adapter の契約を検証する],
//   戻り値: [全検証成功時0、失敗時1],
//   処理: [1: 値の一致と最善手の値を検証する] [2: 置換表・初期推定が値を変えないことを検証する] [3: 詰みと合法fallbackを検証する] [4: 決定性・不正な設定・adapter・範囲外の深さを検証する] [5: 期限・零窓の境界・aspiration・取り消し・千日手を検証する],
//   引数: [なし]
// }
int main() {
    try {
        test_matches_alpha_beta_values();
        test_best_move_has_reference_value();
        test_transposition_table_is_only_a_cache();
        test_previous_guess_is_only_a_hint();
        test_mate_in_one_is_found();
        test_mated_side_has_no_move();
        test_node_limit_falls_back_to_legal_move();
        test_deterministic();
        test_invalid_options_are_rejected();
        test_engine_adapter();
        test_out_of_range_depth_uses_default();
        test_time_limit_returns_completed_result();
        test_zero_window_bounds_are_consistent();
        test_aspiration_matches_mtdf();
        test_cancel_stops_with_legal_move();
        test_repetition_uses_history();
    } catch (const std::exception& error) {
        std::cerr << error.what() << "\n";
        return 1;
    }
    return 0;
}
