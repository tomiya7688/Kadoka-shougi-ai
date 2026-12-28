#include "kadoka/movegen.hpp"
#include "kadoka/usi.hpp"
#include "kadoka/yukimura/learning.hpp"

#include <algorithm>
#include <atomic>
#include <filesystem>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <string>

namespace {

using namespace kadoka::yukimura;
using kadoka::shogi::Position;

// {
//   責務: [require: 条件が偽なら失敗にする],
//   引数: [condition: 条件] [message: 失敗の内容],
//   エラー: [偽なら runtime_error]
// }
void require(bool condition, const char* message) {
    if (!condition)
        throw std::runtime_error(message);
}

// {
//   責務: [is_legal: 手が局面の合法手かを返す],
//   引数: [position: 局面] [result: 探索の結果],
//   戻り値: [legal: 合法なら true]
// }
bool is_legal(const Position& position, const ChoiceResult& result) {
    if (!result.best_move)
        return false;
    return kadoka::shogi::move_from_usi(position, kadoka::shogi::move_to_usi(*result.best_move)).has_value();
}

// {
//   責務: [test_search_stops: 取消・締切・ノード上限のどれでも合法手と理由を返すことを検証する],
//   引数: [network: 重み]
// }
void test_search_stops(const Network& network) {
    const Position position = Position::startpos();
    std::atomic<bool> cancel{true};
    SearchConfig config;
    config.cancel = &cancel;
    auto result = search_move(network, position, config);
    require(is_legal(position, result) && result.stop_reason == StopReason::cancelled, "cancel must keep a move");
    require(result.depth_reached == 0, "cancelled search must not complete a depth");

    config.cancel = nullptr;
    config.node_limit = 5;
    result = search_move(network, position, config);
    require(is_legal(position, result) && result.stop_reason == StopReason::node_limit && result.nodes <= 5,
            "node limit must keep a move");

    config.node_limit = 100000000;
    config.max_depth = 64;
    config.hard_time_ms = 50;
    result = search_move(network, position, config);
    require(is_legal(position, result) && result.stop_reason == StopReason::hard_deadline,
            "hard deadline must keep a move");

    bool rejected = false;
    config.max_depth = 0;
    try {
        (void)search_move(network, position, config);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "zero depth must be rejected");
}

// {
//   責務: [test_search_features: 置換表と PVS を切っても、同じ深さの評価値が一致することを固定局面で検証する],
//   引数: [network: 重み]
// }
void test_search_features(const Network& network) {
    for (const Position& position : make_fixed_positions(11, 3, 16)) {
        SearchConfig plain;
        plain.max_depth = 3;
        plain.node_limit = 100000000;
        plain.features = SearchFeatures{false, true, false, false, false, false};
        SearchConfig full = plain;
        full.features = SearchFeatures{};
        const auto a = search_move(network, position, plain);
        const auto b = search_move(network, position, full);
        require(a.depth_reached == 3 && b.depth_reached == 3, "depth must complete");
        require(a.score == b.score, "PVS, TT and aspiration must not change the score");
        full.features.late_move_reduction = true;
        full.features.check_extension = true;
        require(is_legal(position, search_move(network, position, full)), "optional features must return a move");
    }
}

// {
//   責務: [test_mate_in_one: 1手詰みを詰みの点で選ぶことを検証する],
//   引数: [network: 重み]
// }
void test_mate_in_one(const Network& network) {
    const Position position = Position::from_sfen("4k4/9/4P4/9/9/9/9/9/4K4 b G 1");
    SearchConfig config;
    config.max_depth = 2;
    const auto result = search_move(network, position, config);
    require(result.score == kadoka::alpha_beta::kMateScore - 1, "mate score must be found");
    require(kadoka::shogi::generate_legal_moves(position.after_move(*result.best_move)).empty(), "move must mate");
}

// {
//   責務: [test_records_and_sources: 棋譜の往復、学習データの元の選択、外部の割合の上限を検証する]
// }
void test_records_and_sources() {
    const std::string sfen = Position::startpos().to_sfen();
    const std::vector<GameRecord> own(4, GameRecord{RecordSource::own, kadoka::shogi::Color::Black, {sfen}});
    const std::vector<GameRecord> league(10, GameRecord{RecordSource::league, std::nullopt, {sfen}});
    std::stringstream buffer;
    write_records(buffer, own);
    const auto loaded = read_records(buffer);
    require(loaded.size() == 4 && loaded[0].winner == own[0].winner && loaded[0].sfens == own[0].sfens,
            "records must round trip");

    require(select_records(own, league, DataSource::own_games, 4, 1, 4).size() == 4, "own only");
    require(select_records(own, league, DataSource::auto_select, 4, 1, 4).size() == 4, "auto uses own games");
    require(select_records(own, league, DataSource::league_all, 4, 1, 4).size() == 8, "external ratio is capped");
    require(select_records(own, league, DataSource::auto_select, 100, 1, 4).size() == 24, "bootstrap mixes random");
    require(select_records({}, {}, DataSource::auto_select, 3, 1, 4).size() == 3, "bootstrap without league");
}

// {
//   責務: [test_mixed_samples: 対局結果だけの混合では勝者側が正の教師値になることを検証する],
//   引数: [network: 重み]
// }
void test_mixed_samples(const Network& network) {
    JobOptions options;
    options.mix = TeacherMix{0, 1, 0};
    const GameRecord record{RecordSource::own, kadoka::shogi::Color::White, {Position::startpos().to_sfen()}};
    const auto samples = make_mixed_samples({record}, network, options);
    require(samples.size() == 1 && samples[0].target == -kResultScore, "loser to move gets a negative target");
}

// {
//   責務: [test_job: 小さい条件で start・trigger・status・result・stop を通し、局数不足の新版を採用しないことを検証する]
// }
void test_job() {
    const std::filesystem::path directory = "yukimura_job_test";
    std::filesystem::remove_all(directory);
    require(job_status(directory) == "none", "no job yet");
    JobOptions options;
    options.self_games = 1;
    options.trigger_games = 1;
    options.match_games = 2;
    options.max_plies = 6;
    options.node_limit = 100;
    options.relabel_depth = 1;
    options.initial_samples = 4;
    require(start_job(directory, options) == "idle", "job must finish");
    require(job_status(directory) == "idle", "status must be stored");
    require(job_result(directory).find("rejected") != std::string::npos, "2 games must not adopt");
    require(std::filesystem::exists(directory / "gen-1.nnue"), "candidate must be versioned");
    require(!trigger_job(directory, options), "no new games, no training");
    request_stop(directory);
    require(std::filesystem::exists(directory / "stop"), "stop must be requested");
    std::filesystem::remove_all(directory);
}

} // namespace

// {
//   責務: [main: 探索と学習の入口の試験を順に実行する],
//   戻り値: [code: 全て成功なら0]
// }
int main() {
    try {
        const Network network = make_random_network(7);
        test_search_stops(network);
        test_search_features(network);
        test_mate_in_one(network);
        test_records_and_sources();
        test_mixed_samples(network);
        test_job();
    } catch (const std::exception& error) {
        std::cerr << "yukimura_learning_test failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "yukimura_learning_test passed\n";
    return 0;
}
