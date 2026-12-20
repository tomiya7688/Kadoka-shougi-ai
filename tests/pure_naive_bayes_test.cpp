#include "kadoka/best/participant_registry.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/naive_bayes/naive_bayes_model.hpp"
#include "kadoka/naive_bayes/pure_naive_bayes_engine.hpp"
#include "kadoka/naive_bayes/pure_naive_bayes_league.hpp"
#include "kadoka/terminal.hpp"

#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using kadoka::naive_bayes::LabeledExample;
using kadoka::naive_bayes::NaiveBayesModel;
using kadoka::shogi::Move;
using kadoka::shogi::Position;
using kadoka::shogi::pure_naive_bayes::LeagueEntrant;
using kadoka::shogi::pure_naive_bayes::LeagueRun;
using kadoka::shogi::pure_naive_bayes::NaiveBayesCheckpoint;
using kadoka::shogi::pure_naive_bayes::PureNaiveBayesEngine;
using kadoka::shogi::pure_naive_bayes::PureNaiveBayesOptions;

// {
//   責務: [expect: 成立を期待する条件が偽なら、理由を付けてテストを失敗させる],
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
//   責務: [expect_throws: 関数が std::invalid_argument を送出することを確かめる],
//   引数: [action: 呼び出す処理],
//   処理: [1: 処理を呼ぶ] [2: invalid_argument が出なければ失敗にする],
//   戻り値: [なし]
// }
template <typename Action>
void expect_throws(Action action) {
    try {
        action();
    } catch (const std::invalid_argument&) {
        return;
    }
    throw std::runtime_error("expected std::invalid_argument");
}

// {
//   責務: [is_legal: 指し手が局面の合法手に含まれるかを調べる],
//   引数: [position: 局面] [move: 調べる指し手],
//   戻り値: [含まれればtrue],
//   処理: [1: Core の合法手を列挙する] [2: 移動元・移動先・打つ駒・成りを比べる]
// }
bool is_legal(const Position& position, const Move& move) {
    for (const Move& legal : kadoka::shogi::generate_legal_moves(position)) {
        if (legal.from == move.from && legal.to == move.to && legal.drop_piece == move.drop_piece &&
            legal.promote == move.promote) {
            return true;
        }
    }
    return false;
}

// {
//   責務: [test_model_matches_hand_computation: 加算平滑化の対数オッズが手計算と一致することを確かめる],
//   処理: [1: 正例3・負例1の学習データを fit する] [2: 手計算の log(4.8) と比べる] [3: 空のモデルは 0 を返す]
// }
void test_model_matches_hand_computation() {
    std::vector<LabeledExample> examples{
        {{0}, true}, {{0}, true}, {{0}, true}, {{1}, false},
    };
    const NaiveBayesModel model = NaiveBayesModel::fit({2}, examples, 1.0);
    expect(model.positive_count() == 3 && model.negative_count() == 1, "counts are wrong");
    // 事前 log(4/2)、値0 の尤度比 log(0.8 / (1/3)) を足すと log(4.8)
    expect(std::fabs(model.log_odds({0}) - std::log(4.8)) < 1e-9, "log odds does not match hand computation");
    expect(model.log_odds({1}) < 0.0, "the negative value must lean negative");

    const NaiveBayesModel empty;
    expect(empty.log_odds({}) == 0.0, "empty model must return zero log odds");
}

// {
//   責務: [test_model_rejects_invalid_input: 不正な学習データと入力を拒むことを確かめる],
//   処理: [1: alpha が0以下・カテゴリ数0を拒む] [2: 範囲外のカテゴリ番号と特徴数の不一致を拒む]
// }
void test_model_rejects_invalid_input() {
    const std::vector<LabeledExample> examples{{{0}, true}};
    expect_throws([&] { (void)NaiveBayesModel::fit({2}, examples, 0.0); });
    expect_throws([&] { (void)NaiveBayesModel::fit({0}, examples, 1.0); });
    expect_throws([&] { (void)NaiveBayesModel::fit({2}, {{{2}, true}}, 1.0); });
    const NaiveBayesModel model = NaiveBayesModel::fit({2}, examples, 1.0);
    expect_throws([&] { (void)model.log_odds({0, 0}); });
    expect_throws([&] { (void)model.log_odds({5}); });
}

// {
//   責務: [test_features_have_declared_shape: 局面の特徴が宣言したカテゴリ数の範囲に収まり、視点で入れ替わることを確かめる],
//   処理: [1: 初期局面の特徴数を宣言と比べる] [2: 各値がカテゴリ数未満か確かめる] [3: 先手視点で自駒20・相手駒20を数える]
// }
void test_features_have_declared_shape() {
    using namespace kadoka::shogi::pure_naive_bayes;
    const std::vector<std::size_t> counts = feature_category_counts();
    const Position start = Position::startpos();
    const std::vector<std::size_t> black_view = extract_features(start, kadoka::shogi::Color::Black);
    expect(black_view.size() == counts.size(), "feature count does not match the declared categories");
    expect(counts.size() == 95, "feature layout must be 81 board + 14 hand features");
    for (std::size_t i = 0; i < black_view.size(); ++i) {
        expect(black_view[i] < counts[i], "feature value out of its category range");
    }
    std::size_t own = 0;
    std::size_t opponent = 0;
    for (std::size_t i = 0; i < 81; ++i) {
        if (black_view[i] >= 1 && black_view[i] <= 14) {
            ++own;
        } else if (black_view[i] >= 15) {
            ++opponent;
        }
    }
    expect(own == 20 && opponent == 20, "startpos must have 20 pieces per side from the mover view");
    const std::vector<std::size_t> white_view = extract_features(start, kadoka::shogi::Color::White);
    expect(white_view != black_view, "the feature view must depend on the mover");
}

// {
//   責務: [test_training_is_reproducible: 同じ設定の学習が同じ記録とモデルになり、heldout 評価が有効であることを確かめる],
//   処理: [1: 同じ設定で2回学習する] [2: 記録を比べる] [3: 初期局面の対数オッズを比べる] [4: 勝敗付きの対局があることを確かめる]
// }
void test_training_is_reproducible() {
    using namespace kadoka::shogi::pure_naive_bayes;
    PureNaiveBayesOptions options;
    options.training_games = 16;
    const NaiveBayesCheckpoint first = train_checkpoint(options);
    const NaiveBayesCheckpoint second = train_checkpoint(options);
    expect(first.report.decisive_games == second.report.decisive_games, "decisive games differ between runs");
    expect(first.report.train_positions == second.report.train_positions, "train size differs between runs");
    expect(first.report.heldout_accuracy == second.report.heldout_accuracy, "heldout accuracy differs between runs");
    const auto features = extract_features(Position::startpos(), kadoka::shogi::Color::Black);
    expect(first.model.log_odds(features) == second.model.log_odds(features), "model differs between runs");
    expect(first.report.decisive_games > 0, "self-play produced no decisive game");
    expect(first.report.train_positions > 0, "train split is empty");
    expect(first.report.heldout_accuracy >= 0.0 && first.report.heldout_accuracy <= 1.0, "accuracy out of range");
    expect_throws([&] {
        PureNaiveBayesOptions broken;
        broken.heldout_modulus = 0;
        (void)train_checkpoint(broken);
    });
}

// {
//   責務: [test_engine_returns_legal_moves_in_a_game: 固定予算の対局で、毎手が合法手であることを確かめる],
//   処理: [1: 同じ Engine で両側を指す] [2: 合法手でない時は失敗にする] [3: 終局で止める]
// }
void test_engine_returns_legal_moves_in_a_game() {
    PureNaiveBayesEngine engine;
    kadoka::shogi::SearchLimits limits;
    limits.node_limit = 24;
    Position current = Position::startpos();
    for (int ply = 0; ply < 24; ++ply) {
        if (kadoka::shogi::adjudicate_terminal_position(current).status !=
            kadoka::shogi::TerminalPositionStatus::Ongoing) {
            break;
        }
        const auto result = engine.search(current, limits);
        expect(is_legal(current, result.best_move), "engine returned an illegal move");
        expect(result.nodes == 24 || result.nodes == kadoka::shogi::generate_legal_moves(current).size(),
               "node count does not follow the node limit");
        current = current.after_move(result.best_move);
    }
}

// {
//   責務: [test_engine_is_deterministic: 同じ局面・同じ設定の探索が同じ手と評価を返すことを確かめる],
//   処理: [1: 同じ設定の2つの Engine で同じ局面を探索する] [2: 手と評価値を比べる]
// }
void test_engine_is_deterministic() {
    PureNaiveBayesEngine first;
    PureNaiveBayesEngine second;
    kadoka::shogi::SearchLimits limits;
    limits.node_limit = 40;
    const Position start = Position::startpos();
    const auto a = first.search(start, limits);
    const auto b = second.search(start, limits);
    expect(a.best_move.from == b.best_move.from && a.best_move.to == b.best_move.to &&
               a.best_move.drop_piece == b.best_move.drop_piece && a.best_move.promote == b.best_move.promote,
           "same seed must choose the same move");
    expect(a.score_cp == b.score_cp, "same seed must give the same score");
}

// {
//   責務: [test_time_limit_falls_back_to_legal_move: 時間上限が0なら評価せず合法手の先頭を返すことを確かめる],
//   処理: [1: time_limit を0にして探索する] [2: 合法手で、評価0・nodes 0・fallback を確かめる]
// }
void test_time_limit_falls_back_to_legal_move() {
    PureNaiveBayesEngine engine;
    kadoka::shogi::SearchLimits limits;
    limits.time_limit = std::chrono::milliseconds(0);
    const Position start = Position::startpos();
    const auto result = engine.search(start, limits);
    expect(is_legal(start, result.best_move), "fallback move must be legal");
    expect(result.nodes == 0, "no root move should be evaluated under a zero time limit");
    expect(result.info.find("fallback=yes") != std::string::npos, "fallback reason missing from info");
}

// {
//   責務: [test_registry_registration: 個体の ID と Registry ID と登録が正しいことを確かめる],
//   処理: [1: 名前と個体の family を確かめる] [2: Registry へ登録し、同じIDの再登録を拒むことを確かめる]
// }
void test_registry_registration() {
    using namespace kadoka::shogi::pure_naive_bayes;
    PureNaiveBayesEngine engine;
    expect(engine.name() == "pure_naive_bayes", "engine name must be the registry id");
    const auto participant = make_pure_naive_bayes_participant();
    expect(participant.family == "pure_naive_bayes", "participant family must be the registry id");
    expect(!participant.id.value.empty(), "participant id must not be empty");
    kadoka::best::ParticipantRegistry registry;
    registry.register_participant(participant);
    expect_throws([&] { registry.register_participant(participant); });
    PureNaiveBayesOptions other;
    other.seed = 2;
    expect(make_pure_naive_bayes_participant(other).id.value != participant.id.value,
           "a different config must give a different id");
    expect(engine.training_report().train_positions > 0, "training report must be filled");
}

// {
//   責務: [test_league_harness: 2個体の固定条件の対局でリーグ登録と合法性を確かめる],
//   処理: [1: 2つの個体（seed が違う）を作る] [2: 短い対局を回す] [3: 2局・不正出力ゼロ・Registry 登録を確かめる] [4: 1個体は拒む]
// }
void test_league_harness() {
    using namespace kadoka::shogi::pure_naive_bayes;
    PureNaiveBayesOptions first_options;
    first_options.training_games = 8;
    PureNaiveBayesOptions second_options = first_options;
    second_options.seed = 7;
    PureNaiveBayesEngine first(first_options);
    PureNaiveBayesEngine second(second_options);
    const std::vector<LeagueEntrant> entrants{{make_pure_naive_bayes_participant(first_options), &first},
                                              {make_pure_naive_bayes_participant(second_options), &second}};
    kadoka::shogi::runtime::MatchLimits limits;
    limits.black_search.node_limit = 6;
    limits.white_search.node_limit = 6;
    limits.max_plies = 12;
    const LeagueRun run =
        run_pure_naive_bayes_league(entrants, kadoka::league::SchedulerOptions{}, limits, Position::startpos());
    expect(run.games.size() == 2, "round robin of two entrants must play two games");
    expect(run.registry_text.find("pure_naive_bayes") != std::string::npos, "registry text lacks the registry id");
    for (const auto& game : run.games) {
        expect(game.black_illegal == 0 && game.white_illegal == 0, "illegal output in league game");
        expect(game.plies > 0, "league game has no plies");
    }
    expect_throws([&] {
        (void)run_pure_naive_bayes_league({entrants.front()}, {}, limits, Position::startpos());
    });
}

} // namespace

int main() {
    try {
        test_model_matches_hand_computation();
        test_model_rejects_invalid_input();
        test_features_have_declared_shape();
        test_training_is_reproducible();
        test_engine_returns_legal_moves_in_a_game();
        test_engine_is_deterministic();
        test_time_limit_falls_back_to_legal_move();
        test_registry_registration();
        test_league_harness();
    } catch (const std::exception& error) {
        std::cerr << "pure_naive_bayes_test failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "pure_naive_bayes_test passed\n";
    return 0;
}
