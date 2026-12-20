#include "kadoka/knn/knn.hpp"
#include "kadoka/movegen.hpp"

#include <algorithm>
#include <atomic>
#include <cassert>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <stdexcept>
#include <vector>

using namespace kadoka::shogi;
using namespace kadoka::shogi::knn;

namespace {

/*
{
  "責務": {
    "expect_throws": "関数が例外を投げることを確かめる"
  },
  "引数": {
    "action": "試す処理"
  }
}
*/
template <typename Action> void expect_throws(Action&& action) {
    bool rejected = false;
    try {
        action();
    } catch (const std::exception&) {
        rejected = true;
    }
    assert(rejected);
}

/*
{
  "責務": {
    "same_move": "2 つの手が同じ手（移動元・移動先・打つ駒・成り）かを判定する"
  },
  "引数": {
    "lhs": "比較する手",
    "rhs": "比較する手"
  },
  "戻り値": {
    "same": "一致すれば true"
  }
}
*/
bool same_move(const Move& lhs, const Move& rhs) {
    return lhs.from == rhs.from && lhs.to == rhs.to && lhs.drop_piece == rhs.drop_piece && lhs.promote == rhs.promote;
}

/*
{
  "責務": {
    "contains_move": "合法手の列に手が含まれるかを判定する"
  },
  "引数": {
    "moves": "合法手の列",
    "move": "確かめる手"
  },
  "戻り値": {
    "found": "含まれれば true"
  }
}
*/
bool contains_move(const std::vector<Move>& moves, const Move& move) {
    return std::any_of(moves.begin(), moves.end(), [&](const Move& legal) { return same_move(legal, move); });
}

/*
{
  "責務": {
    "unit_index": "次元 0 だけが 1 のベクトルを作る（距離の試験に使う）"
  },
  "引数": {
    "value": "次元 0 の値"
  },
  "戻り値": {
    "feature": "標準化済みの特徴（恒等の平均 0・尺度 1 の索引で使う）"
  }
}
*/
std::vector<double> unit_feature(double value) {
    std::vector<double> feature(kKnnFeatureDim, 0.0);
    feature[0] = value;
    return feature;
}

/*
{
  "責務": {
    "identity_index": "平均 0・尺度 1 の索引を、与えた試料から作る（試験用の固定索引）"
  },
  "引数": {
    "samples": "標準化済みの試料列"
  },
  "戻り値": {
    "index": "恒等変換の索引"
  }
}
*/
KnnIndex identity_index(std::vector<KnnSample> samples) {
    KnnIndex index;
    index.mean.assign(kKnnFeatureDim, 0.0);
    index.scale.assign(kKnnFeatureDim, 1.0);
    index.samples = std::move(samples);
    return index;
}

/*
{
  "責務": {
    "sample": "次元 0 に値を持つ試料を作る"
  },
  "引数": {
    "value": "次元 0 の値",
    "label": "手番側視点の結果",
    "game_id": "出所の局 ID"
  },
  "戻り値": {
    "sample": "試料"
  }
}
*/
KnnSample make_sample(double value, double label, std::uint32_t game_id) {
    KnnSample sample;
    sample.feature = unit_feature(value);
    sample.label = label;
    sample.game_id = game_id;
    return sample;
}

/*
{
  "責務": {
    "test_feature_shape": "固定特徴の次元・駒数・持ち駒・手番の符号を確かめる"
  },
  "処理": [
    "1: 次元が kKnnFeatureDim 2: 平手の盤上の駒は 40 3: 持ち駒は 0 4: 先手番は末尾 1"
  ]
}
*/
void test_feature_shape() {
    const std::vector<double> feature = knn_feature(Position::startpos());
    assert(feature.size() == kKnnFeatureDim);
    double board_total = 0.0;
    double hand_total = 0.0;
    for (std::size_t dim = 0; dim < 2 * 14; ++dim) {
        board_total += feature[dim];
    }
    for (std::size_t dim = 2 * 14; dim < 2 * 14 + 2 * 7; ++dim) {
        hand_total += feature[dim];
    }
    assert(board_total == 40.0);
    assert(hand_total == 0.0);
    assert(feature[kKnnFeatureDim - 1] == 1.0);
    const Position white_to_move =
        Position::from_sfen("lnsgkgsnl/1r5b1/ppppppppp/9/9/9/PPPPPPPPP/1B5R1/LNSGKGSNL w - 1");
    assert(knn_feature(white_to_move)[kKnnFeatureDim - 1] == 0.0);
}

/*
{
  "責務": {
    "test_empty_index_unknown": "空の索引は未知として返し、近傍が無いことを確かめる"
  },
  "処理": [
    "1: 空の索引で予測する 2: known が false、値が 0、近傍が 0"
  ]
}
*/
void test_empty_index_unknown() {
    const KnnIndex empty;
    const KnnPrediction prediction = predict_knn(empty, unit_feature(0.0), KnnConfig{});
    assert(!prediction.known);
    assert(prediction.value_mover == 0.0);
    assert(prediction.neighbors == 0);
}

/*
{
  "責務": {
    "test_exact_match_mean": "距離 0 の完全一致群は、その結果の平均で予測することを確かめる"
  },
  "処理": [
    "1: 一致する 2 件（+1 と 0）と遠い 1 件（-1）を置く 2: 予測は一致群の平均 0.5 3: 一致件数は 2"
  ]
}
*/
void test_exact_match_mean() {
    const KnnIndex index =
        identity_index({make_sample(0.0, 1.0, 0), make_sample(0.0, 0.0, 1), make_sample(3.0, -1.0, 2)});
    const KnnPrediction prediction = predict_knn(index, unit_feature(0.0), KnnConfig{});
    assert(prediction.known);
    assert(prediction.exact_matches == 2);
    assert(std::abs(prediction.value_mover - 0.5) < 1e-12);
}

/*
{
  "責務": {
    "test_distance_weighting": "距離 1 と 2 の近傍を 1/(d+eps) で平均することを確かめる"
  },
  "処理": [
    "1: 距離 1 の +1 と距離 2 の -1 を置く 2: 重みは約 1 と 0.5 3: 平均は約 1/3"
  ]
}
*/
void test_distance_weighting() {
    const KnnIndex index = identity_index({make_sample(1.0, 1.0, 0), make_sample(2.0, -1.0, 1)});
    KnnConfig config;
    config.k = 2;
    const KnnPrediction prediction = predict_knn(index, unit_feature(0.0), config);
    assert(prediction.known);
    assert(prediction.neighbors == 2);
    assert(std::abs(prediction.value_mover - (1.0 / 3.0)) < 1e-4);
}

/*
{
  "責務": {
    "test_distance_tie_order": "同距離は索引の順で近傍を選び、k で切ることを確かめる"
  },
  "処理": [
    "1: 同じ距離の -1（先）と +1（後）を置く 2: k=1 は先の -1 を選ぶ 3: 順序を入れ替えると +1 になる"
  ]
}
*/
void test_distance_tie_order() {
    KnnConfig config;
    config.k = 1;
    const KnnIndex first_negative = identity_index({make_sample(1.0, -1.0, 0), make_sample(-1.0, 1.0, 1)});
    const KnnPrediction negative = predict_knn(first_negative, unit_feature(0.0), config);
    assert(negative.known);
    assert(std::abs(negative.value_mover + 1.0) < 1e-5);

    const KnnIndex first_positive = identity_index({make_sample(-1.0, 1.0, 0), make_sample(1.0, -1.0, 1)});
    const KnnPrediction positive = predict_knn(first_positive, unit_feature(0.0), config);
    assert(positive.known);
    assert(std::abs(positive.value_mover - 1.0) < 1e-5);
}

/*
{
  "責務": {
    "test_max_distance_fallback": "最近傍が閾値を超える局面は未知として静的評価へ戻すことを確かめる"
  },
  "処理": [
    "1: 距離 10 の試料だけを置く 2: 閾値 8 で未知 3: 閾値 20 なら既知"
  ]
}
*/
void test_max_distance_fallback() {
    const KnnIndex index = identity_index({make_sample(10.0, 1.0, 0)});
    KnnConfig config;
    config.max_distance = 8.0;
    assert(!predict_knn(index, unit_feature(0.0), config).known);
    config.max_distance = 20.0;
    assert(predict_knn(index, unit_feature(0.0), config).known);
}

/*
{
  "責務": {
    "test_excluded_game": "除外する局 ID の試料は近傍に使わないことを確かめる"
  },
  "処理": [
    "1: 局 7 の試料だけを置き、局 7 を除外 2: 未知になる 3: 除外しなければ既知"
  ]
}
*/
void test_excluded_game() {
    const KnnIndex index = identity_index({make_sample(0.0, 1.0, 7)});
    KnnConfig config;
    config.excluded_game_id = 7;
    assert(!predict_knn(index, unit_feature(0.0), config).known);
    config.excluded_game_id.reset();
    assert(predict_knn(index, unit_feature(0.0), config).known);
}

/*
{
  "責務": {
    "test_feature_dimension_check": "特徴の次元が合わない入力を拒否することを確かめる"
  },
  "処理": [
    "1: 次元 3 の特徴で予測すると例外 2: k=0 の設定は例外 3: epsilon が 0 は例外"
  ]
}
*/
void test_invalid_inputs_rejected() {
    const KnnIndex index = identity_index({make_sample(0.0, 1.0, 0)});
    expect_throws([&] { (void)predict_knn(index, std::vector<double>(3, 0.0), KnnConfig{}); });
    KnnConfig zero_k;
    zero_k.k = 0;
    expect_throws([&] { (void)predict_knn(index, unit_feature(0.0), zero_k); });
    KnnConfig zero_epsilon;
    zero_epsilon.epsilon = 0.0;
    expect_throws([&] { (void)predict_knn(index, unit_feature(0.0), zero_epsilon); });
}

/*
{
  "責務": {
    "test_terminal_sign": "終端の報酬が根の手番に対して符号を正しく変えることを確かめる"
  },
  "処理": [
    "1: 先手勝ちは先手根で +1、後手根で -1 2: 敗者の指定も符号が反転する 3: 勝敗なしは 0"
  ]
}
*/
void test_terminal_sign() {
    TerminalPositionResult black_wins;
    black_wins.winner = Color::Black;
    assert(terminal_root_reward(black_wins, Color::Black) == 1.0);
    assert(terminal_root_reward(black_wins, Color::White) == -1.0);

    TerminalPositionResult white_loses;
    white_loses.loser = Color::White;
    assert(terminal_root_reward(white_loses, Color::White) == -1.0);
    assert(terminal_root_reward(white_loses, Color::Black) == 1.0);

    assert(terminal_root_reward(TerminalPositionResult{}, Color::Black) == 0.0);
}

/*
{
  "責務": {
    "test_repetition_sign": "連続王手の反則と通常の千日手の報酬の符号を確かめる"
  },
  "処理": [
    "1: 先手の反則は先手根で -1 2: 後手の反則は後手根で -1 3: 千日手の引分は 0"
  ]
}
*/
void test_repetition_sign() {
    assert(repetition_root_reward(RepetitionStatus::BlackLosesPerpetualCheck, Color::Black) == -1.0);
    assert(repetition_root_reward(RepetitionStatus::BlackLosesPerpetualCheck, Color::White) == 1.0);
    assert(repetition_root_reward(RepetitionStatus::WhiteLosesPerpetualCheck, Color::White) == -1.0);
    assert(repetition_root_reward(RepetitionStatus::Draw, Color::Black) == 0.0);
}

/*
{
  "責務": {
    "test_build_index_deterministic": "同じ seed の学習索引は同じ試料と標準化を持つことを確かめる"
  },
  "処理": [
    "1: 小規模の学習を 2 回作る 2: 件数・特徴・ラベル・局 ID が一致する 3: ラベルは -1・0・1 のいずれか"
  ]
}
*/
void test_build_index_deterministic() {
    KnnTrainingConfig training;
    training.seed = 3;
    training.games = 3;
    training.max_plies = 30;
    const KnnIndex first = build_knn_index(training);
    const KnnIndex second = build_knn_index(training);
    assert(!first.samples.empty());
    assert(first.samples.size() == second.samples.size());
    assert(first.mean == second.mean);
    assert(first.scale == second.scale);
    for (std::size_t index = 0; index < first.samples.size(); ++index) {
        assert(first.samples[index].feature == second.samples[index].feature);
        assert(first.samples[index].label == second.samples[index].label);
        assert(first.samples[index].game_id == second.samples[index].game_id);
        const double label = first.samples[index].label;
        assert(label == 1.0 || label == 0.0 || label == -1.0);
        assert(first.samples[index].game_id < training.games);
    }
}

/*
{
  "責務": {
    "test_zero_games_empty": "学習局が 0 件なら索引は空で、その場合は静的評価へ戻ることを確かめる"
  },
  "処理": [
    "1: games を 0 にして索引を作る 2: 索引は空 3: 探索は合法手を返し、全手が静的 fallback になる"
  ]
}
*/
void test_zero_games_empty() {
    KnnTrainingConfig training;
    training.games = 0;
    const KnnIndex index = build_knn_index(training);
    assert(index.samples.empty());
    const Position start = Position::startpos();
    const std::vector<Position> history{start};
    const std::atomic<bool> cancel{false};
    const KnnOutcome outcome = run_knn(start, history, SearchLimits{}, KnnConfig{}, index, cancel);
    assert(outcome.stop == "complete");
    for (const KnnArmStats& arm : outcome.arms) {
        assert(arm.evaluated);
        assert(arm.source == "static_fallback");
    }
}

/*
{
  "責務": {
    "test_run_legal_and_budget": "探索が合法手を返し、評価手数の上限で止まることを確かめる"
  },
  "処理": [
    "1: 平手の探索で最善手が合法手に含まれる 2: node_limit 3 で評価が 3 手で止まる 3: 停止理由は node_limit"
  ]
}
*/
void test_run_legal_and_budget() {
    KnnTrainingConfig training;
    training.games = 4;
    training.max_plies = 40;
    const KnnIndex index = build_knn_index(training);
    const Position start = Position::startpos();
    const std::vector<Position> history{start};
    const std::atomic<bool> cancel{false};
    const KnnOutcome full = run_knn(start, history, SearchLimits{}, KnnConfig{}, index, cancel);
    const std::vector<Move> moves = generate_legal_moves(start);
    assert(contains_move(moves, full.result.best_move));
    assert(full.stop == "complete");
    assert(full.result.nodes == moves.size());

    SearchLimits limited;
    limited.node_limit = 3;
    const KnnOutcome bounded = run_knn(start, history, limited, KnnConfig{}, index, cancel);
    assert(bounded.result.nodes == 3);
    assert(bounded.stop == "node_limit");
    assert(contains_move(moves, bounded.result.best_move));
}

/*
{
  "責務": {
    "test_cancel_and_time": "中断旗と時間切れでも、開始時点の合法 fallback を返すことを確かめる"
  },
  "処理": [
    "1: 中断旗を立てると評価 0・停止 cancel 2: 時間上限 0 だと評価 0・停止 time_limit 3: どちらも合法手を返す"
  ]
}
*/
void test_cancel_and_time() {
    const KnnIndex index;
    const Position start = Position::startpos();
    const std::vector<Position> history{start};
    const std::vector<Move> moves = generate_legal_moves(start);

    const std::atomic<bool> cancelled{true};
    const KnnOutcome by_cancel = run_knn(start, history, SearchLimits{}, KnnConfig{}, index, cancelled);
    assert(by_cancel.stop == "cancel");
    assert(by_cancel.result.nodes == 0);
    assert(contains_move(moves, by_cancel.result.best_move));

    SearchLimits timed;
    timed.time_limit = std::chrono::milliseconds(0);
    const std::atomic<bool> idle{false};
    const KnnOutcome by_time = run_knn(start, history, timed, KnnConfig{}, index, idle);
    assert(by_time.stop == "time_limit");
    assert(by_time.result.nodes == 0);
    assert(contains_move(moves, by_time.result.best_move));
}

/*
{
  "責務": {
    "test_invalid_history_rejected": "履歴と局面が食い違う要求を拒否することを確かめる"
  },
  "処理": [
    "1: 空の履歴は例外 2: 末尾が局面と違う履歴は例外"
  ]
}
*/
void test_invalid_history_rejected() {
    const KnnIndex index;
    const Position start = Position::startpos();
    const std::atomic<bool> cancel{false};
    const std::vector<Position> empty;
    expect_throws([&] { (void)run_knn(start, empty, SearchLimits{}, KnnConfig{}, index, cancel); });
    const Position other = start.after_move(generate_legal_moves(start).front());
    const std::vector<Position> mismatch{other};
    expect_throws([&] { (void)run_knn(start, mismatch, SearchLimits{}, KnnConfig{}, index, cancel); });
}

/*
{
  "責務": {
    "test_engine_identity_and_determinism": "Engine の名前・履歴対応と、同じ入力での決定性を確かめる"
  },
  "処理": [
    "1: 名前は pure_knn 2: 履歴つきで対応 3: 同じ索引・設定なら同じ最善手"
  ]
}
*/
void test_engine_identity_and_determinism() {
    KnnTrainingConfig training;
    training.games = 3;
    training.max_plies = 30;
    KnnConfig config;
    config.training = training;
    KnnEngine first(config);
    KnnEngine second(config);
    assert(first.name() == "pure_knn");
    assert(first.history_aware());
    const Position start = Position::startpos();
    const SearchResult a = first.search(start, SearchLimits{});
    const SearchResult b = second.search(start, SearchLimits{});
    assert(same_move(a.best_move, b.best_move));
    assert(a.score_cp == b.score_cp);
    assert(a.nodes == b.nodes);
}

} // namespace

int main() {
    test_feature_shape();
    test_empty_index_unknown();
    test_exact_match_mean();
    test_distance_weighting();
    test_distance_tie_order();
    test_max_distance_fallback();
    test_excluded_game();
    test_invalid_inputs_rejected();
    test_terminal_sign();
    test_repetition_sign();
    test_build_index_deterministic();
    test_zero_games_empty();
    test_run_legal_and_budget();
    test_cancel_and_time();
    test_invalid_history_rejected();
    test_engine_identity_and_determinism();
    return 0;
}
