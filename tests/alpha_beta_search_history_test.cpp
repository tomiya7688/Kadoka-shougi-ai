#include "kadoka/alpha_beta/alpha_beta_search.hpp"
#include "kadoka/engine.hpp"
#include "kadoka/position.hpp"
#include "kadoka/usi.hpp"

#include <exception>
#include <iostream>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {

using kadoka::alpha_beta::AlphaBetaEngine;
using kadoka::alpha_beta::AlphaBetaSearch;
using kadoka::alpha_beta::Evaluator;
using kadoka::alpha_beta::kMateScore;
using kadoka::alpha_beta::SearchOptions;
using kadoka::alpha_beta::SearchResult;
using kadoka::shogi::Color;
using kadoka::shogi::Move;
using kadoka::shogi::Position;
using kadoka::shogi::SearchHistoryView;
using kadoka::shogi::SearchLimits;
using kadoka::shogi::SearchRequest;

// {
//   責務: [require: Releaseでも回帰条件を評価し、失敗理由を報告する],
//   処理: [1: 条件が偽なら例外を送出する],
//   引数: [condition: 期待条件] [message: 失敗理由],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [期待条件が偽ならruntime_error]
// }
void require(const bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

// {
//   責務: [without_ply: SFEN から手数の欄を除き、盤面・持ち駒・手番だけを残す（千日手の同一性に合わせる）],
//   処理: [1: 末尾の空白の後ろ（手数）を切り落とす],
//   引数: [sfen: SFEN 文字列],
//   戻り値: [key: 手数を除いた文字列],
//   副作用: [なし],
//   エラー: [なし]
// }
std::string without_ply(const std::string& sfen) {
    const auto last = sfen.rfind(' ');
    return last == std::string::npos ? sfen : sfen.substr(0, last);
}

// {
//   責務: [play: 局面に USI の指し手を1手進める（合法でなければ例外）],
//   処理: [1: 指し手を合法手から探す] [2: 見つかれば指した後の局面を返す],
//   引数: [position: 指す前の局面] [text: USI の指し手],
//   戻り値: [next: 指した後の局面],
//   副作用: [なし],
//   エラー: [合法手でなければ std::runtime_error]
// }
Position play(const Position& position, const std::string& text) {
    const auto move = kadoka::shogi::move_from_usi(position, text);
    require(move.has_value(), "move must be legal: " + text);
    return position.after_move(*move);
}

// {
//   責務: [ply_sequence: 初期局面から、同一局面が4回現れる4手周期の指し手（5i5h・5a5b・5h5i・5b5a の繰り返し）で局面の列を作る],
//   処理: [1: 初期局面を入れる] [2: 4手の周期を3回繰り返して各手で局面を足す],
//   引数: [],
//   戻り値: [positions: 初期局面から12手後までの13局面（先頭と12手後が同一局面）],
//   副作用: [なし],
//   エラー: [指し手が非合法なら std::runtime_error]
// }
std::vector<Position> repetition_sequence() {
    const std::vector<std::string> cycle{"5i5h", "5a5b", "5h5i", "5b5a"};
    std::vector<Position> positions{Position::startpos()};
    for (int round = 0; round < 3; ++round) {
        for (const auto& text : cycle)
            positions.push_back(play(positions.back(), text));
    }
    return positions;
}

// {
//   責務: [TestEvaluator: 手番で符号が決まる評価関数で、千日手の回避と履歴の裁定を試験する],
//   処理: [1: 手番が後手なら +500、先手なら -500 を基準にする] [2: 初期局面と同じ局面（手数を除く）なら、さらに -1500 する],
//   フィールド: [start_key_: 初期局面の盤面・持ち駒・手番（手数を除く）],
//   補足: [初期局面は手番側から見て -2000 になる。千日手の4回目を選ぶかどうかを、履歴の有無で区別するため]
// }
class TestEvaluator final : public Evaluator {
  public:
    // {
    //   責務: [TestEvaluator: 初期局面のキーを受け取って評価関数を作る],
    //   引数: [start_key: 初期局面の盤面・持ち駒・手番（手数を除く）],
    //   戻り値: [evaluator: 作った評価関数],
    //   副作用: [なし],
    //   エラー: [なし]
    // }
    explicit TestEvaluator(std::string start_key) : start_key_(std::move(start_key)) {}

    // {
    //   責務: [evaluate: 手番側の視点の評価値を返す],
    //   引数: [position: 評価する局面（変更しない）],
    //   戻り値: [score: 手番側の視点の評価値],
    //   副作用: [なし],
    //   エラー: [なし]
    // }
    [[nodiscard]] int evaluate(const Position& position) const override {
        int score = position.side_to_move() == Color::White ? 500 : -500;
        if (without_ply(position.to_sfen()) == start_key_)
            score -= 1500;
        return score;
    }

  private:
    std::string start_key_;
};

// {
//   責務: [test_v1_prefers_repetition_without_history: 履歴がなければ、初期局面への手（千日手）が高い評価で選ばれることを確かめる],
//   処理: [1: 4回目の局面へ進める手を含む局面を作る] [2: 履歴なしの v1 で深さ1の探索をする] [3: 4回目への手が最善で評価値2000になることを確かめる],
//   引数: [],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [条件が崩れたら std::runtime_error]
// }
void test_v1_prefers_repetition_without_history() {
    const auto positions = repetition_sequence();
    const Position& root = positions[11];
    const TestEvaluator evaluator(without_ply(Position::startpos().to_sfen()));
    SearchOptions options;
    options.max_depth = 1;
    const SearchResult found = AlphaBetaSearch(evaluator).search(root, options);
    require(found.best_move.has_value(), "v1 must return a move");
    const Move repetition = *kadoka::shogi::move_from_usi(root, "5b5a");
    require(found.best_move->to == repetition.to && found.best_move->from == repetition.from,
            "without history the repeating move must be preferred (test precondition)");
    require(found.score == 2000, "without history the repeating move must score 2000");
}

// {
//   責務: [test_history_scores_fourth_occurrence_as_draw: 履歴つきの v2 は、同一局面の4回目を引き分け（0）として裁定し、その手を選ばないことを確かめる],
//   処理: [1: 履歴を初期局面から根まで渡す] [2: 深さ1で v2 を探索する] [3: 最善手が4回目への手でなく、評価値が500になることを確かめる],
//   引数: [],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [条件が崩れたら std::runtime_error]
// }
void test_history_scores_fourth_occurrence_as_draw() {
    const auto positions = repetition_sequence();
    const Position& root = positions[11];
    const TestEvaluator evaluator(without_ply(Position::startpos().to_sfen()));
    SearchOptions options;
    options.max_depth = 1;
    const SearchRequest request{root, SearchLimits{},
                                SearchHistoryView{std::span<const Position>(positions.data(), 12)}};
    // 履歴の末尾は根の局面でなければならないので、根を含む列（0..11）を渡す。
    const SearchResult found = AlphaBetaSearch(evaluator).search(request, options);
    require(found.best_move.has_value(), "v2 must return a move");
    const Move repetition = *kadoka::shogi::move_from_usi(root, "5b5a");
    require(!(found.best_move->to == repetition.to && found.best_move->from == repetition.from),
            "with history the fourth occurrence must not be the best move");
    require(found.score == 500, "with history the best score must be 500 (the draw line scores 0)");
}

// {
//   責務: [test_short_history_matches_v1: 13局面未満の履歴は千日手の裁定に影響せず、v1 と同じ結果になることを確かめる],
//   処理: [1: 根だけの履歴で v2 を探索する] [2: v1 の結果と最善手・評価値・深さ・ノード数が一致することを確かめる],
//   引数: [],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [条件が崩れたら std::runtime_error]
// }
void test_short_history_matches_v1() {
    const Position root = Position::startpos();
    const TestEvaluator evaluator(without_ply(root.to_sfen()));
    SearchOptions options;
    options.max_depth = 2;
    const std::vector<Position> history{root};
    const SearchRequest request{root, SearchLimits{}, SearchHistoryView{std::span<const Position>(history)}};
    const SearchResult v2 = AlphaBetaSearch(evaluator).search(request, options);
    const SearchResult v1 = AlphaBetaSearch(evaluator).search(root, options);
    require(v2.best_move.has_value() && v1.best_move.has_value(), "both must return a move");
    require(v2.best_move->from == v1.best_move->from && v2.best_move->to == v1.best_move->to,
            "short history must keep the v1 best move");
    require(v2.score == v1.score, "short history must keep the v1 score");
    require(v2.depth_reached == v1.depth_reached, "short history must keep the v1 depth");
    require(v2.nodes == v1.nodes, "short history must keep the v1 node count");
}

// {
//   責務: [test_invalid_history_throws: 履歴が空、または末尾が探索対象の局面と一致しない時に拒否することを確かめる],
//   処理: [1: 空の履歴を拒否する] [2: 末尾が違う履歴を拒否する],
//   引数: [],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [条件が崩れたら std::runtime_error]
// }
void test_invalid_history_throws() {
    const auto positions = repetition_sequence();
    const TestEvaluator evaluator(without_ply(Position::startpos().to_sfen()));
    const AlphaBetaSearch searcher(evaluator);
    SearchOptions options;
    options.max_depth = 1;
    const std::vector<Position> empty;
    bool rejected_empty = false;
    try {
        (void)searcher.search(
            SearchRequest{positions[11], SearchLimits{}, SearchHistoryView{std::span<const Position>(empty)}}, options);
    } catch (const std::invalid_argument&) {
        rejected_empty = true;
    }
    require(rejected_empty, "empty history must be rejected");

    bool rejected_mismatch = false;
    try {
        (void)searcher.search(SearchRequest{positions[10], SearchLimits{},
                                            SearchHistoryView{std::span<const Position>(positions.data(), 12)}},
                              options);
    } catch (const std::invalid_argument&) {
        rejected_mismatch = true;
    }
    require(rejected_mismatch, "history not ending at the position must be rejected");
}

// {
//   責務: [test_request_limits_merge_with_options: 要求の深さ上限が設定より小さい時に、小さい方が使われることを確かめる],
//   処理: [1: 設定の深さを3、要求の深さを1にして探索する] [2: 完了した深さが1であることを確かめる] [3: 要求の深さ0は不正として拒否することを確かめる],
//   引数: [],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [条件が崩れたら std::runtime_error]
// }
void test_request_limits_merge_with_options() {
    const Position root = Position::startpos();
    const TestEvaluator evaluator(without_ply(root.to_sfen()));
    const AlphaBetaSearch searcher(evaluator);
    const std::vector<Position> history{root};
    SearchOptions options;
    options.max_depth = 3;
    const SearchRequest shallow{root, SearchLimits{std::nullopt, std::nullopt, 1U},
                                SearchHistoryView{std::span<const Position>(history)}};
    require(searcher.search(shallow, options).depth_reached == 1, "request depth limit must cap the search depth");

    bool rejected_zero = false;
    const SearchRequest zero{root, SearchLimits{std::nullopt, std::nullopt, 0U},
                             SearchHistoryView{std::span<const Position>(history)}};
    try {
        (void)searcher.search(zero, options);
    } catch (const std::invalid_argument&) {
        rejected_zero = true;
    }
    require(rejected_zero, "zero depth limit in the request must be rejected");
}

// {
//   責務: [test_engine_contract: AlphaBetaEngine が名前・履歴対応・履歴つき探索の結果を Engine 契約どおりに返すことを確かめる],
//   処理: [1: 名前と history_aware を確かめる] [2: 履歴つきの要求の最善手が v2 の探索と一致することを確かめる] [3: 制限を写した深さを確かめる],
//   引数: [],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [条件が崩れたら std::runtime_error]
// }
void test_engine_contract() {
    const auto positions = repetition_sequence();
    const Position& root = positions[11];
    const TestEvaluator evaluator(without_ply(Position::startpos().to_sfen()));
    SearchOptions options;
    options.max_depth = 1;
    AlphaBetaEngine engine(evaluator, options);
    require(engine.name() == "alpha_beta_v2", "engine name must be alpha_beta_v2");
    require(engine.history_aware(), "engine must be history aware");

    const SearchRequest request{root, SearchLimits{},
                                SearchHistoryView{std::span<const Position>(positions.data(), 12)}};
    const auto via_engine = engine.search(request);
    const SearchResult direct = AlphaBetaSearch(evaluator).search(request, options);
    require(via_engine.best_move.from == direct.best_move->from && via_engine.best_move.to == direct.best_move->to,
            "engine must return the v2 best move");
    require(via_engine.score_cp == direct.score, "engine must return the v2 score");
    require(via_engine.depth == 1U, "engine must report the completed depth");
    require(via_engine.action == kadoka::shogi::EngineAction::Move, "engine must return a move action");

    const auto legacy = engine.search(root, SearchLimits{std::nullopt, std::nullopt, 1U});
    require(legacy.depth == 1U, "legacy search must apply the depth limit");

    bool rejected = false;
    try {
        (void)engine.search(root, SearchLimits{std::nullopt, std::nullopt, 0U});
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "engine must reject a zero depth limit");
}

} // namespace

int main() {
    try {
        test_v1_prefers_repetition_without_history();
        test_history_scores_fourth_occurrence_as_draw();
        test_short_history_matches_v1();
        test_invalid_history_throws();
        test_request_limits_merge_with_options();
        test_engine_contract();
    } catch (const std::exception& error) {
        std::cerr << "alpha_beta_search_history_test failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "alpha_beta_search_history_test passed\n";
    return 0;
}
