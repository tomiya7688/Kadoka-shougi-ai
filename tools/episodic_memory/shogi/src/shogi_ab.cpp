#include "kadoka/episodic/shogi_ab.hpp"

#include "kadoka/episodic/episodic_memory.hpp"
#include "kadoka/episodic/shogi_memory.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/terminal.hpp"

#include <algorithm>
#include <cmath>
#include <random>
#include <stdexcept>
#include <vector>

namespace kadoka::episodic::shogi {

namespace {

// {
//   責務: [make_opening: seed から決まる序盤の局面を作る（両 AI が同じ開始局面から始める）],
//   処理: [1: 開始局面から、乱数で合法手を指す] [2: 終局したら、そこで止める],
//   引数: [seed: 乱数の種] [plies: 指す手数],
//   戻り値: [開始局面],
//   副作用: [なし]
// }
kadoka::shogi::Position make_opening(std::uint64_t seed, std::size_t plies) {
    std::mt19937_64 rng(seed);
    kadoka::shogi::Position position = kadoka::shogi::Position::startpos();
    for (std::size_t i = 0; i < plies; ++i) {
        const auto terminal = kadoka::shogi::adjudicate_terminal_position(position);
        if (terminal.status != kadoka::shogi::TerminalPositionStatus::Ongoing) {
            break;
        }
        const auto moves = kadoka::shogi::generate_legal_moves(position);
        if (moves.empty()) {
            break;
        }
        std::uniform_int_distribution<std::size_t> pick(0, moves.size() - 1);
        position = position.after_move(moves[pick(rng)]);
    }
    return position;
}

// {
//   責務: [wilson_interval: 比率の 95% Wilson 区間を求める],
//   処理: [1: 得点率と試行数から中心と幅を求める],
//   引数: [score: 得点率 [0, 1]] [trials: 試行数],
//   戻り値: [下限と上限],
//   副作用: [なし]
// }
std::pair<double, double> wilson_interval(double score, double trials) {
    if (trials <= 0.0) {
        return {0.0, 0.0};
    }
    const double z = 1.959963984540054;
    const double denom = 1.0 + z * z / trials;
    const double center = (score + z * z / (2.0 * trials)) / denom;
    const double half = z * std::sqrt(score * (1.0 - score) / trials + z * z / (4.0 * trials * trials)) / denom;
    return {std::max(0.0, center - half), std::min(1.0, center + half)};
}

} // namespace

// {
//   責務: [run_shogi_ab: 基本 AI の自己対局から記憶を作り、同一計算量で記憶あり・なしを対局させる],
//   処理: [
//     1: 設定を検証する,
//     2: 基本 AI 同士の自己対局を指し、各局を親棋譜として記憶へ書く,
//     3: 記憶を統合し、近似索引を作る,
//     4: 評価局ごとに色を入れ替えて対局させ、集計する
//   ],
//   引数: [config: 条件],
//   戻り値: [結果],
//   副作用: [なし],
//   エラー: [設定が不正なら std::invalid_argument]
// }
AbReport run_shogi_ab(const AbConfig& config) {
    if (config.node_limit < 1 || config.max_depth < 1 || config.top_k < 1 || config.nprobe < 1 ||
        config.ann_lists < 1) {
        throw std::invalid_argument("A/B の設定は1以上");
    }

    AbReport report;
    EpisodicMemoryStore store(kShogiEmbeddingDim);
    const SelfPlayer base_player{nullptr, config.node_limit, config.max_depth};

    for (std::size_t g = 0; g < config.train_games; ++g) {
        const auto opening = make_opening(config.seed * 7919 + g, config.opening_plies);
        const GameRecord game = play_game(opening, base_player, base_player, config.max_plies);
        write_memory(store, game, static_cast<std::uint64_t>(g + 1), 1, config.keep_threshold);
    }

    if (store.size() > 0) {
        const std::size_t before = store.size();
        store.merge_redundant(config.merge_cosine);
        report.merged = before - store.size();
        const std::size_t lists = std::min(config.ann_lists, store.size());
        store.build_ann_index(lists, config.seed, 8);
    }
    report.memory_entries = store.size();

    for (std::size_t t = 0; t < config.test_games; ++t) {
        const auto opening = make_opening(config.seed * 7919 + 1000003 + t, config.opening_plies);
        const bool memory_is_black = t % 2 == 0;

        AdvisorConfig advisor_config;
        advisor_config.top_k = config.top_k;
        advisor_config.nprobe = config.nprobe;
        advisor_config.current_model_version = 1;
        const MemoryRootAdvisor advisor(store, advisor_config);
        const SelfPlayer memory_player{&advisor, config.node_limit, config.max_depth};

        const SelfPlayer black = memory_is_black ? memory_player : base_player;
        const SelfPlayer white = memory_is_black ? base_player : memory_player;
        const GameRecord game = play_game(opening, black, white, config.max_plies);
        const kadoka::shogi::Color memory_color =
            memory_is_black ? kadoka::shogi::Color::Black : kadoka::shogi::Color::White;

        report.games += 1;
        if (!game.winner) {
            report.draws += 1;
        } else if (*game.winner == memory_color) {
            report.memory_wins += 1;
        } else {
            report.base_wins += 1;
        }

        bool game_used_memory = false;
        for (const PlayedMove& played : game.plies) {
            if (played.mover == memory_color) {
                report.memory_moves += 1;
                report.memory_nodes += played.nodes;
                if (played.used_memory) {
                    report.memory_decisions += 1;
                    game_used_memory = true;
                }
            } else {
                report.base_moves += 1;
                report.base_nodes += played.nodes;
            }
        }
        if (game_used_memory) {
            report.games_with_memory += 1;
            if (game.winner && *game.winner != memory_color) {
                report.losses_with_memory += 1;
            }
        }
    }

    if (report.games > 0) {
        const double wins = static_cast<double>(report.memory_wins);
        const double draws = static_cast<double>(report.draws);
        const double games = static_cast<double>(report.games);
        report.memory_score = (wins + 0.5 * draws) / games;
        const auto [low, high] = wilson_interval(report.memory_score, games);
        report.score_low = low;
        report.score_high = high;
    }
    return report;
}

} // namespace kadoka::episodic::shogi
