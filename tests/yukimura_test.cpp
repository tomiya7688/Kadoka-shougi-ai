#include "kadoka/movegen.hpp"
#include "kadoka/yukimura/yukimura.hpp"

#include <cstdint>
#include <iostream>
#include <random>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using kadoka::shogi::Color;
using kadoka::shogi::Move;
using kadoka::shogi::PieceType;
using kadoka::shogi::Position;
using kadoka::yukimura::Accumulator;
using kadoka::yukimura::Network;

// {
//   責務: [require: Releaseでも回帰条件を評価し、失敗理由を報告する],
//   処理: [1: 条件が偽なら例外を送出する],
//   引数: [condition: 期待条件] [message: 失敗理由],
//   戻り値: [],
//   エラー: [期待条件が偽ならruntime_error]
// }
void require(const bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

// {
//   責務: [same_move: 2つの手が同じ手かを比べる],
//   引数: [left: 手] [right: 手],
//   戻り値: [same: 同じなら true],
//   副作用: [なし],
//   エラー: [なし]
// }
bool same_move(const Move& left, const Move& right) {
    return left.from == right.from && left.to == right.to && left.drop_piece == right.drop_piece &&
           left.promote == right.promote;
}

// {
//   責務: [shared_network: テスト全体で使う重み（生成は1回）],
//   戻り値: [network: 重み],
//   副作用: [初回のみ生成する],
//   エラー: [なし]
// }
const Network& shared_network() {
    static const Network network = kadoka::yukimura::make_random_network(2026);
    return network;
}

// {
//   責務: [test_random_network_is_deterministic: 同じ seed は同じ重み、違う seed は違う重みを作る],
//   エラー: [期待と違えば runtime_error]
// }
void test_random_network_is_deterministic() {
    const Network a = kadoka::yukimura::make_random_network(9);
    const Network b = kadoka::yukimura::make_random_network(9);
    const Network c = kadoka::yukimura::make_random_network(10);
    require(a.feature_weights == b.feature_weights, "same seed must give the same feature weights");
    require(a.output_weights == b.output_weights, "same seed must give the same output weights");
    require(a.feature_weights != c.feature_weights, "different seeds must differ");
}

// {
//   責務: [test_incremental_matches_refresh: 合法手の進行で差分更新と全再計算が一致し、駒打ち・成り・取る・玉移動を通ることを確かめる],
//   処理: [1: 乱数の合法手で数局を進める] [2: 1手ごとに差分更新の値と全再計算の値を比べる] [3: 通った手の種類を数える],
//   エラー: [不一致、または種類が一度も通らなければ runtime_error]
// }
void test_incremental_matches_refresh() {
    const Network& network = shared_network();
    int drops = 0;
    int captures = 0;
    int promotions = 0;
    int king_moves = 0;
    int checked = 0;
    for (std::uint32_t seed = 1; seed <= 6; ++seed) {
        std::mt19937 rng(seed);
        Position position = Position::startpos();
        Accumulator incremental;
        kadoka::yukimura::refresh_accumulator(network, position, incremental);
        for (int ply = 0; ply < 160; ++ply) {
            const auto legal = kadoka::shogi::generate_legal_moves(position);
            if (legal.empty())
                break;
            const Move move = legal[rng() % legal.size()];
            if (move.is_drop())
                ++drops;
            if (move.promote)
                ++promotions;
            if (!move.is_drop() && position.at(*move.from).type == PieceType::King)
                ++king_moves;
            if (!position.at(move.to).empty())
                ++captures;

            kadoka::yukimura::apply_move(network, position, move, incremental);
            position = position.after_move(move);

            Accumulator full;
            kadoka::yukimura::refresh_accumulator(network, position, full);
            require(incremental.values == full.values, "incremental update differs from refresh at seed " +
                                                           std::to_string(seed) + " ply " + std::to_string(ply));
            require(kadoka::yukimura::evaluate(network, incremental, position.side_to_move()) ==
                        kadoka::yukimura::evaluate_position(network, position),
                    "evaluate differs between incremental and refresh");
            ++checked;
        }
    }
    require(checked > 0, "no positions were checked");
    require(drops > 0, "test never played a drop; choose other seeds");
    require(captures > 0, "test never captured; choose other seeds");
    require(promotions > 0, "test never promoted; choose other seeds");
    require(king_moves > 0, "test never moved a king; choose other seeds");
}

// {
//   責務: [test_save_load_round_trip: 保存して読んだ重みが同じ評価を返し、壊れた形式は拒否する],
//   エラー: [期待と違えば runtime_error]
// }
// {
//   責務: [test_simd_matches_scalar: evaluate（AVX2 の経路がある時はそれ）と evaluate_scalar が全ての入力で完全に一致することを確かめる],
//   処理: [1: seed 付きの乱数で隠れ層を −2000〜2000 にする（丸めの両側を通す）] [2: 出力重みを ±2^20 の範囲で与える（上限付近を通す）]
//   [3: 両手番で evaluate と evaluate_scalar を比べる] [4: simd_available の結果を表示する（false なら AVX2 は試験されない）],
//   引数: [なし],
//   戻り値: [なし],
//   副作用: [標準出力に AVX2 の対応を 1 行出す],
//   エラー: [不一致なら std::runtime_error]
// }
void test_simd_matches_scalar() {
    std::mt19937 rng(20261225u);
    std::uniform_int_distribution<std::int32_t> activation(-2000, 2000);
    std::uniform_int_distribution<std::int32_t> weight(-(1 << 20), 1 << 20);
    const Position position = Position::startpos();
    for (int round = 0; round < 200; ++round) {
        Network network = kadoka::yukimura::make_random_network(static_cast<std::uint32_t>(round + 1));
        for (auto& value : network.output_weights)
            value = weight(rng);
        network.output_bias = weight(rng);
        Accumulator accumulator;
        for (auto& row : accumulator.values)
            for (auto& value : row)
                value = activation(rng);
        for (const Color side : {Color::Black, Color::White}) {
            require(kadoka::yukimura::evaluate(network, accumulator, side) ==
                        kadoka::yukimura::evaluate_scalar(network, accumulator, side),
                    "simd path must match scalar path exactly");
        }
    }
    std::cout << "simd_available=" << (kadoka::yukimura::simd_available() ? "true" : "false") << '\n';
    Accumulator start;
    kadoka::yukimura::refresh_accumulator(shared_network(), position, start);
    require(kadoka::yukimura::evaluate(shared_network(), start, position.side_to_move()) ==
                kadoka::yukimura::evaluate_scalar(shared_network(), start, position.side_to_move()),
            "startpos evaluation must match scalar path");
}

void test_save_load_round_trip() {
    const Network& network = shared_network();
    std::stringstream buffer;
    kadoka::yukimura::save_network(buffer, network);
    const std::string bytes = buffer.str();

    std::stringstream input(bytes);
    const Network loaded = kadoka::yukimura::load_network(input);
    require(loaded.feature_weights == network.feature_weights, "feature weights changed after load");
    require(kadoka::yukimura::evaluate_position(loaded, Position::startpos()) ==
                kadoka::yukimura::evaluate_position(network, Position::startpos()),
            "evaluation changed after load");

    std::stringstream broken_header("NOT-A-NETWORK");
    bool rejected = false;
    try {
        (void)kadoka::yukimura::load_network(broken_header);
    } catch (const std::runtime_error&) {
        rejected = true;
    }
    require(rejected, "unknown header must be rejected");

    // 版の欄（識別文字列の直後の4バイト）を書き換えると拒否されること。
    std::string wrong_version = bytes;
    wrong_version[20] = static_cast<char>(wrong_version[20] + 1);
    std::stringstream wrong(wrong_version);
    rejected = false;
    try {
        (void)kadoka::yukimura::load_network(wrong);
    } catch (const std::runtime_error&) {
        rejected = true;
    }
    require(rejected, "unsupported version must be rejected");
}

// {
//   責務: [test_time_profiles: 応答時間の帯の境界と不正な時間を検証する],
//   エラー: [期待と違えば runtime_error]
// }
void test_time_profiles() {
    require(std::string(kadoka::yukimura::profile_for_time(500).name) == "short", "500ms must be short");
    require(std::string(kadoka::yukimura::profile_for_time(5000).name) == "normal", "5s must be normal");
    require(std::string(kadoka::yukimura::profile_for_time(20000).name) == "long", "20s must be long");
    bool rejected = false;
    try {
        (void)kadoka::yukimura::profile_for_time(0);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "zero time must be rejected");
}

// {
//   責務: [test_choose_move_returns_legal_move: 平手から時間内に合法手を選び、完了した深さを返す],
//   エラー: [期待と違えば runtime_error]
// }
void test_choose_move_returns_legal_move() {
    const Position position = Position::startpos();
    const auto result = kadoka::yukimura::choose_move(shared_network(), position, 200);
    require(result.best_move.has_value(), "startpos must have a move");
    require(result.depth_reached >= 1, "at least depth 1 must complete in 200ms");
    require(result.profile == "short", "200ms must use the short profile");
    bool legal = false;
    for (const Move& move : kadoka::shogi::generate_legal_moves(position)) {
        if (same_move(move, *result.best_move))
            legal = true;
    }
    require(legal, "chosen move must be legal");
}

// {
//   責務: [test_teacher_samples_are_deterministic: 同じ seed の教師データは同じ局面と目標を作り、目標は範囲内に収まる],
//   エラー: [期待と違えば runtime_error]
// }
void test_teacher_samples_are_deterministic() {
    const auto a = kadoka::yukimura::make_teacher_samples(3, 16, 24);
    const auto b = kadoka::yukimura::make_teacher_samples(3, 16, 24);
    require(a.size() == 16 && b.size() == 16, "sample count must match the request");
    for (std::size_t i = 0; i < a.size(); ++i) {
        require(a[i].position.to_sfen() == b[i].position.to_sfen() && a[i].target == b[i].target,
                "same seed must give the same samples");
        require(a[i].target >= -3000 && a[i].target <= 3000, "target must be clipped");
    }
}

// {
//   責務: [test_training_reduces_loss: 教師データへの学習で平均二乗誤差が下がる],
//   エラー: [期待と違えば runtime_error]
// }
void test_training_reduces_loss() {
    const auto samples = kadoka::yukimura::make_teacher_samples(11, 48, 30);
    Network network = kadoka::yukimura::make_random_network(5);
    kadoka::yukimura::TrainingOptions options;
    options.epochs = 3;
    const auto report = kadoka::yukimura::train_network(network, samples, options);
    require(report.loss_after < report.loss_before, "training must reduce the loss");
}

// {
//   責務: [test_training_rejects_invalid_options: 学習の回数やシフトが0以下なら拒否する],
//   エラー: [拒否されなければ runtime_error]
// }
void test_training_rejects_invalid_options() {
    Network network = kadoka::yukimura::make_random_network(6);
    kadoka::yukimura::TrainingOptions options;
    options.epochs = 0;
    bool rejected = false;
    try {
        (void)kadoka::yukimura::train_network(network, {}, options);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "epochs 0 must be rejected");
}

// {
//   責務: [test_manifest: 公式 manifest の識別子・学習の有無・版を検証する],
//   エラー: [期待と違えば runtime_error]
// }
void test_manifest() {
    const auto manifest = kadoka::yukimura::yukimura_manifest();
    require(manifest.id == kadoka::yukimura::kYukimuraId, "manifest id must be yukimura");
    require(manifest.learns, "yukimura learns from its own games and teachers");
    require(manifest.network_version == kadoka::yukimura::kNetworkVersion, "manifest version must match");
}

// {
//   責務: [test_comparison_judgement: 勝率の95%信頼区間による比較の判定と最低局数、件数の拒否を検証する（Issue #305）],
//   処理: [1: 局数不足・0局を確かめる] [2: 400局で明確な勝ち・負け・決められないを確かめる] [3: 負の件数を拒否する],
//   引数: [],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [期待と違えば runtime_error]
// }
void test_comparison_judgement() {
    using kadoka::yukimura::ComparisonVerdict;
    using kadoka::yukimura::judge_comparison;

    const auto empty = judge_comparison(0, 0, 0);
    require(empty.games == 0 && empty.verdict == ComparisonVerdict::insufficient_games, "0 games must be insufficient");

    const auto short_run = judge_comparison(399, 0, 0);
    require(short_run.verdict == ComparisonVerdict::insufficient_games, "399 games must not decide");
    require(short_run.win_rate == 1.0, "win rate must be the mean of results");

    const auto better = judge_comparison(300, 0, 100);
    require(better.games == 400 && better.verdict == ComparisonVerdict::new_better, "300-100 over 400 must be better");
    require(better.ci_low > 0.5 && better.ci_high < 1.0 && better.ci_low < 0.75, "interval must bracket the rate");

    const auto worse = judge_comparison(100, 0, 300);
    require(worse.verdict == ComparisonVerdict::new_worse, "100-300 over 400 must be worse");

    const auto even = judge_comparison(200, 0, 200);
    require(even.ci_low < 0.5 && even.ci_high > 0.5, "even results must contain 0.5");
    require(even.verdict == ComparisonVerdict::undecided, "even results must be undecided");

    const auto draws = judge_comparison(150, 100, 150);
    require(draws.win_rate == 0.5, "draws count as half a win");

    bool rejected = false;
    try {
        (void)judge_comparison(-1, 0, 0);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "negative counts must be rejected");
}

// {
//   責務: [test_fixed_positions_are_deterministic: 同じ seed と件数の固定局面は同じになり、違う seed では違う局面になる],
//   処理: [1: 同じ条件で2回作って SFEN を比べる] [2: 違う seed で作って少なくとも1局面が違うことを確かめる],
//   エラー: [期待と違えば runtime_error]
// }
void test_fixed_positions_are_deterministic() {
    const auto a = kadoka::yukimura::make_fixed_positions(5, 3, 20);
    const auto b = kadoka::yukimura::make_fixed_positions(5, 3, 20);
    require(a.size() == 3 && b.size() == 3, "position count must match the request");
    for (std::size_t i = 0; i < a.size(); ++i)
        require(a[i].to_sfen() == b[i].to_sfen(), "same seed must give the same positions");

    const auto c = kadoka::yukimura::make_fixed_positions(6, 3, 20);
    bool differs = false;
    for (std::size_t i = 0; i < a.size(); ++i)
        differs = differs || a[i].to_sfen() != c[i].to_sfen();
    require(differs, "different seeds must give different positions");
}

// {
//   責務: [test_benchmark_reports_entries: 固定局面ベンチマークが件数分の結果と集計を返し、不正な入力を拒否する],
//   処理: [1: 短い帯の時間上限（999ms、深さ上限2）で2局面を探索する] [2: 件数・完了深さの範囲・ノード数の合計を確かめる] [3: 0以下の件数と時間上限を拒否する],
//   エラー: [期待と違えば runtime_error]
// }
void test_benchmark_reports_entries() {
    const auto report = kadoka::yukimura::run_fixed_position_benchmark(shared_network(), 5, 2, 20, 999);
    require(report.entries.size() == 2, "entry count must match the position count");
    std::uint64_t node_sum = 0;
    for (const auto& entry : report.entries) {
        require(entry.depth_reached >= 1 && entry.depth_reached <= 2, "short profile must stop at depth 2");
        require(entry.nodes > 0, "each position must search at least one node");
        require(entry.elapsed_us >= 0, "elapsed time must not be negative");
        node_sum += entry.nodes;
    }
    require(report.total_nodes == node_sum, "total nodes must be the sum of entries");
    require(report.mean_depth >= 1.0 && report.mean_depth <= 2.0, "mean depth must be within the entry depths");
    require(report.nodes_per_second >= 0.0, "nodes per second must not be negative");

    bool rejected = false;
    try {
        (void)kadoka::yukimura::run_fixed_position_benchmark(shared_network(), 5, 0, 20, 999);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "zero positions must be rejected");
    rejected = false;
    try {
        (void)kadoka::yukimura::run_fixed_position_benchmark(shared_network(), 5, 1, 20, 0);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "zero time limit must be rejected");
}

// {
//   責務: [test_evaluation_contract: 評価値が詰みの点と混ざらない範囲に収まり、範囲外の重みの読込を拒否することを検証する],
//   エラー: [期待と違えば runtime_error]
// }
void test_evaluation_contract() {
    Network network = kadoka::yukimura::make_random_network(3);
    network.output_bias = 0;
    network.output_weights.fill(static_cast<std::int32_t>(kadoka::yukimura::kWeightLimit));
    Accumulator accumulator;
    for (auto& row : accumulator.values)
        row.fill(kadoka::yukimura::kActivationMax);
    require(kadoka::yukimura::evaluate(network, accumulator, Color::Black) == kadoka::yukimura::kEvalLimit,
            "evaluation must be clipped to the upper limit");
    require(kadoka::yukimura::evaluate_scalar(network, accumulator, Color::Black) == kadoka::yukimura::kEvalLimit,
            "scalar evaluation must be clipped the same way");

    network.output_bias = static_cast<std::int32_t>(kadoka::yukimura::kWeightLimit) + 1;
    std::stringstream buffer;
    kadoka::yukimura::save_network(buffer, network);
    bool rejected = false;
    try {
        (void)kadoka::yukimura::load_network(buffer);
    } catch (const std::runtime_error&) {
        rejected = true;
    }
    require(rejected, "out of range weight must be rejected");
}

// {
//   責務: [test_node_limit: ノード数の上限を守り、同じ条件で同じ手を返し、0以下の上限を拒否することを検証する],
//   エラー: [期待と違えば runtime_error]
// }
void test_node_limit() {
    const Position position = Position::startpos();
    const auto first = kadoka::yukimura::choose_move(shared_network(), position, 600000, 200);
    const auto second = kadoka::yukimura::choose_move(shared_network(), position, 600000, 200);
    require(first.nodes <= 200, "node limit must be respected");
    require(first.best_move && second.best_move && same_move(*first.best_move, *second.best_move),
            "same node limit must give the same move");
    bool rejected = false;
    try {
        (void)kadoka::yukimura::choose_move(shared_network(), position, 600000, 0);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "zero node limit must be rejected");
}

// {
//   責務: [test_same_compute_match: 同じ重み同士は先後入れ替えで対称な結果になり、手数上限は引き分け、奇数の局数は拒否することを検証する],
//   エラー: [期待と違えば runtime_error]
// }
void test_same_compute_match() {
    kadoka::yukimura::MatchOptions options{2, 7, 10, 40, 600000, 60};
    const auto tally = kadoka::yukimura::play_same_compute_match(shared_network(), shared_network(), options);
    require(tally.wins + tally.draws + tally.losses == 2, "every game must be counted");
    require(tally.wins == tally.losses, "identical networks with swapped colors must be symmetric");

    options.max_plies = 1;
    const auto short_games = kadoka::yukimura::play_same_compute_match(shared_network(), shared_network(), options);
    require(short_games.draws == 2, "reaching the ply limit must be a draw");

    options.games = 3;
    bool rejected = false;
    try {
        (void)kadoka::yukimura::play_same_compute_match(shared_network(), shared_network(), options);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "odd game count must be rejected");
}

} // namespace

int main() {
    try {
        test_random_network_is_deterministic();
        test_incremental_matches_refresh();
        test_simd_matches_scalar();
        test_save_load_round_trip();
        test_time_profiles();
        test_choose_move_returns_legal_move();
        test_teacher_samples_are_deterministic();
        test_training_reduces_loss();
        test_training_rejects_invalid_options();
        test_manifest();
        test_comparison_judgement();
        test_fixed_positions_are_deterministic();
        test_benchmark_reports_entries();
        test_evaluation_contract();
        test_node_limit();
        test_same_compute_match();
    } catch (const std::exception& error) {
        std::cerr << "yukimura_test failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "yukimura_test passed\n";
    return 0;
}
