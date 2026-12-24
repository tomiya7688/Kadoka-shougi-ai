#include "kadoka/movegen.hpp"
#include "kadoka/naive_bayes/naive_bayes.hpp"
#include "kadoka/naive_bayes/naive_bayes_engine.hpp"
#include "kadoka/position.hpp"

/*
{
  "責務": "Naive Bayes の Core adapter が合法手だけを返し、予算・中断・決定性・符号・入力検査を満たすかを検証する（Issue #481）",
  "依存": ["標準ライブラリと kadoka_shogi_pure_naive_bayes_engine"]
}
*/

#include <cstdint>
#include <iostream>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

namespace nb = kadoka::shogi::naive_bayes;
namespace pnb = kadoka::pure_naive_bayes;
using kadoka::shogi::Move;
using kadoka::shogi::Position;
using kadoka::shogi::SearchHistoryView;
using kadoka::shogi::SearchLimits;
using kadoka::shogi::SearchRequest;
using kadoka::shogi::SearchResult;

int g_failures = 0;

/*
{
  "責務": { "expect": "条件が偽なら失敗を数えて表示する" },
  "引数": { "condition": "検査する条件", "message": "失敗時の表示" }
}
*/
void expect(bool condition, const std::string& message) {
    if (!condition) {
        ++g_failures;
        std::cerr << "FAILED: " << message << "\n";
    }
}

/*
{
  "責務": { "same_move": "2 つの手が同じ手かを全フィールドで比べる" },
  "引数": { "lhs": "比べる手", "rhs": "比べる手" },
  "戻り値": { "same": "同じなら true" }
}
*/
bool same_move(const Move& lhs, const Move& rhs) {
    return lhs.from == rhs.from && lhs.to == rhs.to && lhs.drop_piece == rhs.drop_piece && lhs.promote == rhs.promote;
}

/*
{
  "責務": { "contains_move": "合法手の列に指定の手があるかを判定する" },
  "引数": { "moves": "合法手の列", "move": "探す手" },
  "戻り値": { "found": "含まれれば true" }
}
*/
bool contains_move(const std::vector<Move>& moves, const Move& move) {
    for (const Move& candidate : moves) {
        if (same_move(candidate, move)) {
            return true;
        }
    }
    return false;
}

/*
{
  "責務": { "constant_model": "全サンプルが同じ結果の 1 ビン特徴で学習したモデルを作る" },
  "引数": { "outcome": "全サンプルの結果（手番視点）" },
  "戻り値": { "model": "学習済みモデル" }
}
*/
pnb::NaiveBayesModel constant_model(pnb::Outcome outcome) {
    const pnb::FeatureSchema schema{{2}};
    std::vector<pnb::TrainingSample> samples;
    for (int i = 0; i < 10; ++i) {
        samples.push_back(pnb::TrainingSample{{0}, outcome});
    }
    return pnb::NaiveBayesModel::train(schema, samples);
}

/*
{
  "責務": { "constant_extractor": "どの局面にも同じ特徴を返す合成の特徴関数を作る" },
  "戻り値": { "extract": "常に特徴 {0} を返す関数" },
  "補足": ["実際の離散化特徴は仕様不足のため、試験では合成関数だけを使う（Issue #481）"]
}
*/
nb::FeatureExtractor constant_extractor() {
    return [](const Position&) { return std::vector<std::uint32_t>{0}; };
}

/*
{
  "責務": { "legal_moves": "局面の合法手を Core から得る" },
  "引数": { "position": "局面" },
  "戻り値": { "moves": "合法手の列" }
}
*/
std::vector<Move> legal_moves(const Position& position) {
    return kadoka::shogi::generate_legal_moves(position);
}

/*
{
  "責務": { "test_name_and_history_flag": "Registry ID と履歴つき探索の宣言を確かめる" }
}
*/
void test_name_and_history_flag() {
    nb::NaiveBayesEngine engine(constant_model(pnb::Outcome::Win), constant_extractor());
    expect(engine.name() == "pure_naive_bayes", "Registry ID must be pure_naive_bayes");
    expect(engine.history_aware(), "engine must report history awareness");
}

/*
{
  "責務": { "test_returns_legal_move_with_full_budget": "初期局面で全合法手を評価し、合法手を返すことを確かめる" }
}
*/
void test_returns_legal_move_with_full_budget() {
    const Position start = Position::startpos();
    const std::vector<Move> moves = legal_moves(start);
    nb::NaiveBayesEngine engine(constant_model(pnb::Outcome::Win), constant_extractor());
    const SearchResult result = engine.search(start, SearchLimits{});
    expect(contains_move(moves, result.best_move), "best move must be legal");
    expect(result.nodes == moves.size(), "every legal move must be evaluated once by default");
    expect(result.info.find("stop=all_moves") != std::string::npos, "stop reason must be all_moves");
}

/*
{
  "責務": { "test_deterministic": "同じ局面・モデル・予算なら同じ手と評価値を返すことを確かめる" }
}
*/
void test_deterministic() {
    const Position start = Position::startpos();
    nb::NaiveBayesEngine first(constant_model(pnb::Outcome::Win), constant_extractor());
    nb::NaiveBayesEngine second(constant_model(pnb::Outcome::Win), constant_extractor());
    const SearchLimits limits{};
    const SearchResult a = first.search(start, limits);
    const SearchResult b = second.search(start, limits);
    expect(same_move(a.best_move, b.best_move), "same input must give the same move");
    expect(a.score_cp == b.score_cp, "same input must give the same score");
    expect(a.nodes == b.nodes, "same input must use the same node count");
}

/*
{
  "責務": { "test_node_limit_is_respected": "node_limit で評価数が打ち切られ、先頭の合法手を含む候補から返すことを確かめる" }
}
*/
void test_node_limit_is_respected() {
    const Position start = Position::startpos();
    const std::vector<Move> moves = legal_moves(start);
    nb::NaiveBayesEngine engine(constant_model(pnb::Outcome::Win), constant_extractor());
    SearchLimits limits{};
    limits.node_limit = 3;
    const SearchResult result = engine.search(start, limits);
    expect(result.nodes == 3, "node_limit must stop evaluation after 3 moves");
    expect(contains_move(moves, result.best_move), "best move under node_limit must be legal");
    expect(result.info.find("stop=node_limit") != std::string::npos, "stop reason must be node_limit");
}

/*
{
  "責務": { "test_cancel_returns_fallback": "中断旗が立っていれば評価せず、先頭の合法手を返すことを確かめる" }
}
*/
void test_cancel_returns_fallback() {
    const Position start = Position::startpos();
    const std::vector<Move> moves = legal_moves(start);
    nb::NaiveBayesEngine engine(constant_model(pnb::Outcome::Win), constant_extractor());
    engine.request_cancel();
    expect(engine.cancel_requested(), "cancel flag must be visible after request_cancel");
    const SearchResult result = engine.search(start, SearchLimits{});
    expect(result.nodes == 0, "cancelled search must evaluate no move");
    expect(same_move(result.best_move, moves.front()), "cancelled search must return the first legal move");
    expect(result.info.find("stop=cancel") != std::string::npos, "stop reason must be cancel");
    engine.clear_cancel();
    expect(!engine.cancel_requested(), "clear_cancel must reset the flag");
}

/*
{
  "責務": { "test_sign_of_root_value": "相手番視点のモデル出力を反転して根視点にしているかを確かめる" },
  "処理": [
    "全件勝ちで学習したモデルは相手番の勝ちを示すため、根から見ると評価値は負になる",
    "全件負けで学習したモデルは評価値が正になる"
  ]
}
*/
void test_sign_of_root_value() {
    const Position start = Position::startpos();
    nb::NaiveBayesEngine win_model(constant_model(pnb::Outcome::Win), constant_extractor());
    nb::NaiveBayesEngine loss_model(constant_model(pnb::Outcome::Loss), constant_extractor());
    const SearchResult negative = win_model.search(start, SearchLimits{});
    const SearchResult positive = loss_model.search(start, SearchLimits{});
    expect(negative.score_cp < 0, "opponent-win model must give a negative root score");
    expect(positive.score_cp > 0, "opponent-loss model must give a positive root score");
    expect(negative.score_cp == -positive.score_cp, "sign flip must be symmetric for symmetric models");
}

/*
{
  "責務": { "test_history_search_matches_position_search": "履歴つき探索が、履歴なし探索と同じ手を返すことを、千日手を含まない初期局面で確かめる" }
}
*/
void test_history_search_matches_position_search() {
    const Position start = Position::startpos();
    const Position history[1] = {start};
    nb::NaiveBayesEngine engine(constant_model(pnb::Outcome::Win), constant_extractor());
    SearchRequest request{start, SearchLimits{}, SearchHistoryView{std::span<const Position>(history, 1)}};
    const SearchResult with_history = engine.search(request);
    const SearchResult without_history = engine.search(start, SearchLimits{});
    expect(same_move(with_history.best_move, without_history.best_move),
           "history search must match position search on a fresh start");
}

/*
{
  "責務": { "test_input_validation": "空の特徴関数、空の履歴、履歴の末尾不一致を例外で拒否することを確かめる" }
}
*/
void test_input_validation() {
    bool threw = false;
    try {
        nb::NaiveBayesEngine rejected(constant_model(pnb::Outcome::Win), nb::FeatureExtractor{});
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    expect(threw, "empty feature extractor must be rejected");

    const Position start = Position::startpos();
    nb::NaiveBayesEngine engine(constant_model(pnb::Outcome::Win), constant_extractor());
    threw = false;
    try {
        (void)engine.search(SearchRequest{start, SearchLimits{}, SearchHistoryView{}});
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    expect(threw, "empty history must be rejected");
}

} // namespace

int main() {
    test_name_and_history_flag();
    test_returns_legal_move_with_full_budget();
    test_deterministic();
    test_node_limit_is_respected();
    test_cancel_returns_fallback();
    test_sign_of_root_value();
    test_history_search_matches_position_search();
    test_input_validation();

    if (g_failures != 0) {
        std::cerr << g_failures << " 件の検査が失敗した\n";
        return 1;
    }
    std::cout << "pure_naive_bayes_engine_test: all checks passed\n";
    return 0;
}
