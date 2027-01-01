#include "kadoka/alpha_beta/alpha_beta_search.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/yukimura/yukimura.hpp"

#include <algorithm>
#include <cstdint>
#include <iostream>
#include <random>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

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

    std::string invalid_weight = bytes;
    const std::size_t offset = std::string("KADOKA-YUKIMURA-NNUE").size() + 12;
    invalid_weight.replace(offset, 4, "\xff\xff\xff\x7f", 4);
    std::stringstream invalid(invalid_weight);
    rejected = false;
    try {
        (void)kadoka::yukimura::load_network(invalid);
    } catch (const std::runtime_error&) {
        rejected = true;
    }
    require(rejected, "out-of-range weights must be rejected");

    invalid_weight.replace(offset, 4, "\x00\x00\x00\x80", 4);
    std::stringstream minimum(invalid_weight);
    rejected = false;
    try {
        (void)kadoka::yukimura::load_network(minimum);
    } catch (const std::runtime_error&) {
        rejected = true;
    }
    require(rejected, "INT32_MIN must be rejected");

    invalid_weight.replace(offset, 4, "\xff\xff\xff\xff", 4);
    std::stringstream negative(invalid_weight);
    const Network negative_loaded = kadoka::yukimura::load_network(negative);
    require(negative_loaded.feature_weights[0] == -1, "negative weights must decode correctly");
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
    const std::vector<kadoka::yukimura::TrainingSample> samples{{Position::startpos(), 0}};
    kadoka::yukimura::TrainingOptions options;
    options.epochs = 0;
    bool rejected = false;
    try {
        (void)kadoka::yukimura::train_network(network, samples, options);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "epochs 0 must be rejected");

    options.epochs = 1;
    options.output_shift = 63;
    rejected = false;
    try {
        (void)kadoka::yukimura::train_network(network, samples, options);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "out-of-range shifts must be rejected");

    options.output_shift = 20;
    rejected = false;
    try {
        (void)kadoka::yukimura::train_network(network, {}, options);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "empty training samples must be rejected");
}

// {
//   責務: [test_network_boundaries: 不正な保存形状を拒否し、探索評価を詰み点より小さく保つ],
//   エラー: [期待と違えば runtime_error]
// }
void test_network_boundaries() {
    Network invalid;
    std::ostringstream output;
    bool rejected = false;
    try {
        kadoka::yukimura::save_network(output, invalid);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected && output.str().empty(), "invalid network must be rejected before writing");

    Network network = kadoka::yukimura::make_random_network(7);
    network.output_bias = (1 << 20) + 1;
    rejected = false;
    try {
        kadoka::yukimura::save_network(output, network);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected && output.str().empty(), "unreadable weights must be rejected before writing");
    network.output_bias = 0;
    std::fill(network.feature_weights.begin(), network.feature_weights.end(), 0);
    network.feature_bias.fill(255);
    network.output_weights.fill(1 << 20);
    const kadoka::yukimura::NnueEvaluator evaluator(network);
    constexpr int limit = kadoka::alpha_beta::kMateScore / 2;
    require(evaluator.evaluate(Position::startpos()) == limit, "positive evaluation must be bounded");
    network.output_weights.fill(-(1 << 20));
    require(evaluator.evaluate(Position::startpos()) == -limit, "negative evaluation must be bounded");
}

// {
//   責務: [test_simd_matches_scalar: AVX2 の内積がスカラーと完全に一致し、評価値も一致することを確かめる],
//   処理: [1: 乱数の出力重み（範囲の上限付近を含む）と隠れ層（丸め範囲の外も含む）を作る] [2: 両手番でスカラーと AVX2 の内積を比べる] [3: AVX2 が使えない環境では内積の比較を省き、スカラーの評価値だけ確かめる],
//   引数: [],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [不一致なら runtime_error]
// }
void test_simd_matches_scalar() {
    std::mt19937 rng(20270101u);
    std::uniform_int_distribution<std::int32_t> weight(-(1 << 20), 1 << 20);
    std::uniform_int_distribution<std::int32_t> hidden(-(1 << 22), 1 << 22);
    const bool simd = kadoka::yukimura::avx2_available();
    bool saw_large_raw = false;
    for (int trial = 0; trial < 200; ++trial) {
        Network network = kadoka::yukimura::make_random_network(static_cast<std::uint32_t>(trial + 1));
        for (auto& value : network.output_weights)
            value = weight(rng);
        network.output_bias = weight(rng);
        Accumulator accumulator;
        for (auto& perspective : accumulator.values)
            for (auto& value : perspective)
                value = hidden(rng);
        for (const auto side : {kadoka::shogi::Color::Black, kadoka::shogi::Color::White}) {
            const std::int64_t scalar = kadoka::yukimura::output_raw_scalar(network, accumulator, side);
            if (scalar > std::int64_t{INT32_MAX} || scalar < std::int64_t{INT32_MIN})
                saw_large_raw = true;
            if (simd) {
                const std::int64_t vector = kadoka::yukimura::output_raw_avx2(network, accumulator, side);
                require(vector == scalar, "AVX2 inner product must equal the scalar result");
            }
            require(kadoka::yukimura::evaluate(network, accumulator, side) ==
                        static_cast<int>(scalar / kadoka::yukimura::kOutputDivisor),
                    "evaluate must divide the scalar inner product");
        }
    }
    require(saw_large_raw, "test must exercise sums beyond the 32-bit range");
}

// {
//   責務: [test_incremental_search_matches_generic: 差分更新の探索は、全再計算の評価器を使う汎用αβと同じ手・評価・深さ・ノード数を返す（同一計算量の比較の前提）],
//   処理: [1: startpos と合法手の乱歩で作った局面を使う] [2: 深さ1〜3とノード上限（途中で打ち切る値を含む）の組で両方の結果を比べる],
//   エラー: [期待と違えば runtime_error]
// }
void test_incremental_search_matches_generic() {
    const Network& network = shared_network();
    const kadoka::yukimura::NnueEvaluator evaluator(network);
    const kadoka::alpha_beta::AlphaBetaSearch generic(evaluator);

    std::vector<Position> positions{Position::startpos()};
    for (std::uint32_t seed = 1; seed <= 3; ++seed) {
        std::mt19937 rng(seed);
        Position position = Position::startpos();
        for (int ply = 0; ply < 10 + 8 * static_cast<int>(seed); ++ply) {
            const auto legal = kadoka::shogi::generate_legal_moves(position);
            if (legal.empty())
                break;
            position = position.after_move(legal[rng() % legal.size()]);
        }
        positions.push_back(position);
    }

    std::uint64_t compared = 0;
    bool aborted_case = false;
    for (std::size_t index = 0; index < positions.size(); ++index) {
        const Position& position = positions[index];
        for (int depth = 1; depth <= 3; ++depth) {
            for (const std::int64_t node_limit : {std::int64_t{300}, std::int64_t{1000000}}) {
                kadoka::alpha_beta::SearchOptions options;
                options.max_depth = depth;
                options.node_limit = node_limit;
                const auto expected = generic.search(position, options);
                const auto actual = kadoka::yukimura::search_incremental(network, position, options);
                const std::string where = "position " + std::to_string(index) + " depth " + std::to_string(depth) +
                                          " node_limit " + std::to_string(node_limit);
                require(actual.nodes == expected.nodes, "node count differs at " + where);
                require(actual.score == expected.score, "score differs at " + where);
                require(actual.depth_reached == expected.depth_reached, "depth differs at " + where);
                require(actual.best_move.has_value() == expected.best_move.has_value(),
                        "best move presence differs at " + where);
                if (actual.best_move && expected.best_move)
                    require(same_move(*actual.best_move, *expected.best_move), "best move differs at " + where);
                if (static_cast<std::int64_t>(expected.nodes) >= node_limit)
                    aborted_case = true;
                ++compared;
            }
        }
    }
    require(compared == positions.size() * 6, "every case must be compared");
    require(aborted_case, "at least one case must stop at the node limit");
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

} // namespace

int main() {
    try {
        test_random_network_is_deterministic();
        test_incremental_matches_refresh();
        test_save_load_round_trip();
        test_time_profiles();
        test_choose_move_returns_legal_move();
        test_teacher_samples_are_deterministic();
        test_training_reduces_loss();
        test_training_rejects_invalid_options();
        test_network_boundaries();
        test_simd_matches_scalar();
        test_incremental_search_matches_generic();
        test_manifest();
    } catch (const std::exception& error) {
        std::cerr << "yukimura_test failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "yukimura_test passed\n";
    return 0;
}
