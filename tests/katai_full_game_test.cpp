#include "kadoka/ai_package/manifest_permissions.hpp"
#include "kadoka/katai/full_evaluator.hpp"
#include "kadoka/katai/katai_game.hpp"
#include "kadoka/katai/katai_package.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/usi.hpp"

#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using kadoka::bad_move::RuleBasedBadMoveEvaluator;
using kadoka::katai::FullEngineConfig;
using kadoka::katai::FullEngineEvaluator;
using kadoka::shogi::Position;

// {
//   責務: [require: 条件が偽なら失敗理由を投げる],
//   引数: [condition: 期待条件] [message: 失敗理由],
//   エラー: [条件が偽なら std::runtime_error]
// }
void require(const bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

// {
//   責務: [score_of: 局面の指定した手を Full Engine の評価段で評価する],
//   引数: [sfen: 局面] [usi: 評価する手] [config: 設定] [stop: 真なら最初から打ち切る],
//   戻り値: [score: その手の評価],
//   エラー: [手が不正なら std::runtime_error]
// }
kadoka::bad_move::BadMoveScore score_of(const std::string& sfen, const std::string& usi,
                                        const FullEngineConfig& config = {}, const bool stop = false) {
    const Position position = Position::from_sfen(sfen);
    const auto move = kadoka::shogi::move_from_usi(position, usi);
    require(move.has_value(), "合法手でない: " + usi);
    const RuleBasedBadMoveEvaluator base;
    const FullEngineEvaluator evaluator(base, config, [stop] { return stop; });
    const std::vector<kadoka::shogi::Move> moves{*move};
    return evaluator.evaluate(position, moves).moves.front();
}

// {
//   責務: [check_heads: 合成局面で、即詰みを許す手が駒損より危険で、取り返せる交換が安全になることを検証する],
//   エラー: [期待と違えば std::runtime_error]
// }
void check_heads() {
    const std::string hang = "4k4/9/9/9/4r4/9/9/9/K3R4 b - 1";
    const auto idle = score_of("4k4/9/9/9/9/9/9/9/4K4 b - 1", "5i5h");
    require(idle.badness < 0.5 && idle.collapse.value() == 0.0, "無害な手は安全");

    // 後手は金を持ち、5七の歩が5八を支えるので、受けない手は頭金（G*5h）で詰まされる。
    const auto allows = score_of("4k4/9/9/9/9/9/P3p4/9/4K4 b g 1", "9g9f");
    require(allows.collapse.value() == 1.0 && allows.badness == 1.0, "即詰みを許す手の統合値は1");

    // 歩の取り合いは素朴な駒損（badness）があっても、取り返せるので risk は 0。
    const auto exchange = score_of("4k4/9/9/4p4/9/4P4/9/4R4/K8 b - 1", "5f5e");
    require(exchange.risk.value() == 0.0 && exchange.badness < 0.5, "取り返せる交換は安全");

    const auto lost = score_of(hang, "9i9h");
    require(lost.risk.value() == 1.0 && lost.badness < 1.0 && lost.badness >= 0.5, "飛車の放置は危険だが詰みより下");
    const auto capture = score_of(hang, "5i5e");
    require(capture.badness < 0.5, "ただで飛車を取る手は安全");

    FullEngineConfig cvar;
    cvar.risk_strategy = "cvar";
    require(score_of(hang, "9i9h", cvar).risk.value() <= lost.risk.value(), "CVaR は最悪より緩い");
    require(score_of(hang, "5i5e", {}, true).risk.value() == 1.0, "打ち切り後は安全とみなさない");
}

// {
//   責務: [check_full_game: Full Engine で平手から終局まで指し、全手が合法で決定的であることを検証する],
//   エラー: [期待と違えば std::runtime_error]
// }
void check_full_game() {
    const FullEngineConfig config;
    const RuleBasedBadMoveEvaluator base;
    const FullEngineEvaluator evaluator(base, config);
    kadoka::katai::KataiGameOptions options;
    options.tie_break_seed = 7;
    options.selection = config.safety;
    const auto first = kadoka::katai::play_katai_game(Position::startpos(), evaluator, options);
    const auto second = kadoka::katai::play_katai_game(Position::startpos(), evaluator, options);
    require(!first.moves.empty() && first.moves.size() <= options.max_plies, "1局が終局まで進む");
    require(first.final_sfen == second.final_sfen && first.moves.size() == second.moves.size(), "同じ入力で同じ対局");

    Position position = Position::startpos();
    for (const auto& move : first.moves) {
        require(kadoka::shogi::move_from_usi(position, kadoka::shogi::move_to_usi(move)).has_value(), "全手が合法");
        position = position.after_move(move);
    }
    std::cout << "plies=" << first.moves.size() << " end=" << static_cast<int>(first.end_reason) << '\n';
}

// {
//   責務: [check_package: 生成した AI Package が検査を通り、リポジトリに置いた内容と一致することを検証する],
//   引数: [directory: AI Package の置き場所] [write: 真なら内容を書き出す],
//   エラー: [不一致や検査失敗は std::runtime_error]
// }
void check_package(const std::filesystem::path& directory, const bool write) {
    const auto files = kadoka::katai::build_katai_package(FullEngineConfig{}, "0.1.0");
    require(files.size() == 4, "4ファイル");
    for (const auto& [name, content] : files) {
        if (write) {
            std::ofstream(directory / name, std::ios::binary) << content;
            continue;
        }
        std::ifstream input(directory / name, std::ios::binary);
        const std::string stored{std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};
        require(stored == content, "AI Package が生成内容と違う: " + name);
    }
    require(kadoka::best::validate_manifest(kadoka::best::deserialize_manifest(files.at("manifest.json"))).empty(),
            "manifest が検査を通る");
    (void)kadoka::shogi::ai_package::deserialize_manifest_permissions(files.at("permissions.json"));
    const auto registry = kadoka::best::deserialize_registry(files.at("participants.tsv"));
    const auto participant = kadoka::katai::build_katai_participant(FullEngineConfig{}, "0.1.0");
    require(registry.participants().size() == 1 && registry.find(participant.id) != nullptr, "league 個体が登録される");
}

} // namespace

// {
//   責務: [main: Full Engine の評価段・1局・AI Package を検証する],
//   引数: [argc / argv: AI Package の置き場所。2番目に --write を付けると内容を書き出す],
//   戻り値: [exit_code: 成功 0、失敗 1]
// }
int main(int argc, char* argv[]) {
    try {
        require(argc >= 2, "AI Package の置き場所を指定する");
        check_package(argv[1], argc >= 3 && std::string(argv[2]) == "--write");
        check_heads();
        check_full_game();
    } catch (const std::exception& error) {
        std::cerr << "katai_full_game_test failed: " << error.what() << '\n';
        return 1;
    }
    return 0;
}
