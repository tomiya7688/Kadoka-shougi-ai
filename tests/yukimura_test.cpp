#include "kadoka/movegen.hpp"
#include "kadoka/yukimura/yukimura.hpp"

#include <cstddef>
#include <cstdint>
#include <iostream>
#include <limits>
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
//   責務: [test_simd_matches_scalar: AVX2 の計算方式とスカラーの差分更新・全再計算・推論が完全に一致することを確かめる],
//   処理: [1: 通常の重みと、出力重みを int32 の上限に近づけた重みで合法手の進行を比べる] [2: 1手ごとに差分更新・全再計算・推論を両方式で比べる],
//   引数: [],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [不一致があれば runtime_error（AVX2 が無い環境ではスカラー同士の比較になる）]
// }
void test_simd_matches_scalar() {
    constexpr std::int32_t kMax = std::numeric_limits<std::int32_t>::max();
    constexpr std::int32_t kMin = std::numeric_limits<std::int32_t>::min();
    const Network normal = kadoka::yukimura::make_random_network(77);
    Network extreme = normal;
    for (std::size_t i = 0; i < extreme.output_weights.size(); ++i)
        extreme.output_weights[i] = (i % 2 == 0) ? kMax : kMin + 1;
    extreme.output_bias = kMax;
    const std::vector<const Network*> networks{&normal, &extreme};

    int checked = 0;
    for (const Network* network_ptr : networks) {
        const Network& network = *network_ptr;
        for (std::uint32_t seed = 11; seed <= 13; ++seed) {
            std::mt19937 rng(seed);
            Position position = Position::startpos();
            Accumulator scalar_incremental;
            Accumulator simd_incremental;
            kadoka::yukimura::refresh_accumulator(network, position, scalar_incremental,
                                                  kadoka::yukimura::KernelKind::kScalar);
            kadoka::yukimura::refresh_accumulator(network, position, simd_incremental);
            for (int ply = 0; ply < 120; ++ply) {
                const auto legal = kadoka::shogi::generate_legal_moves(position);
                if (legal.empty())
                    break;
                const Move move = legal[rng() % legal.size()];
                kadoka::yukimura::apply_move(network, position, move, scalar_incremental,
                                             kadoka::yukimura::KernelKind::kScalar);
                kadoka::yukimura::apply_move(network, position, move, simd_incremental);
                position = position.after_move(move);

                require(scalar_incremental.values == simd_incremental.values,
                        "AVX2 incremental update differs from scalar at seed " + std::to_string(seed));
                Accumulator scalar_full;
                kadoka::yukimura::refresh_accumulator(network, position, scalar_full,
                                                      kadoka::yukimura::KernelKind::kScalar);
                require(scalar_full.values == simd_incremental.values, "AVX2 refresh differs from scalar refresh");
                require(kadoka::yukimura::evaluate(network, simd_incremental, position.side_to_move()) ==
                            kadoka::yukimura::evaluate(network, scalar_full, position.side_to_move(),
                                                       kadoka::yukimura::KernelKind::kScalar),
                        "AVX2 evaluate differs from scalar evaluate");
                require(
                    kadoka::yukimura::evaluate_position(network, position) ==
                        kadoka::yukimura::evaluate_position(network, position, kadoka::yukimura::KernelKind::kScalar),
                    "AVX2 evaluate_position differs from scalar");
                ++checked;
            }
        }
    }
    require(checked > 0, "no positions were compared");
}

// {
//   責務: [test_adoption_judgement: 95%信頼区間と最低局数による採否判定を検証する],
//   処理: [1: 最低局数未満は判定しないことを確かめる] [2: 全勝・大きく負け・拮抗の判定を確かめる] [3: 負の件数の拒否を確かめる],
//   引数: [],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [期待と違えば runtime_error]
// }
void test_adoption_judgement() {
    using kadoka::yukimura::AdoptionVerdict;
    using kadoka::yukimura::judge_adoption;
    using kadoka::yukimura::kMinAdoptionGames;

    const auto insufficient = judge_adoption(kMinAdoptionGames - 1, 0, 0);
    require(insufficient.verdict == AdoptionVerdict::kInsufficientGames, "局数不足が判定されること");
    require(insufficient.games == kMinAdoptionGames - 1, "局数が集計されること");

    require(judge_adoption(0, 0, 0).verdict == AdoptionVerdict::kInsufficientGames, "0局は判定しないこと");

    const auto adopt = judge_adoption(kMinAdoptionGames, 0, 0);
    require(adopt.verdict == AdoptionVerdict::kAdopt, "全勝は採用されること");
    require(adopt.score_rate == 1.0 && adopt.lower == 1.0, "全勝の得点率と下限が1であること");

    require(judge_adoption(150, 250, 0).verdict == AdoptionVerdict::kReject, "大きく負けた結果は不採用になること");
    require(judge_adoption(200, 200, 0).verdict == AdoptionVerdict::kUndecided, "拮抗した結果は保留になること");

    // 引き分けは 0.5 点として扱う。400局の全引き分けは得点率 0.5 で保留になる。
    require(judge_adoption(0, 0, kMinAdoptionGames).verdict == AdoptionVerdict::kUndecided,
            "全引き分けは保留になること");

    bool rejected_negative = false;
    try {
        (void)judge_adoption(-1, 0, 0);
    } catch (const std::invalid_argument&) {
        rejected_negative = true;
    }
    require(rejected_negative, "負の件数を拒否すること");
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
        test_manifest();
        test_simd_matches_scalar();
        test_adoption_judgement();
    } catch (const std::exception& error) {
        std::cerr << "yukimura_test failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "yukimura_test passed\n";
    return 0;
}
