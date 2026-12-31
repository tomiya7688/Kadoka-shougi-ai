// {
//   責務: [kadoka_user_model_e2e: ユーザーモデルの作成・登録・読込・対局・履歴出力を、ビルド成果物で通しで確かめる],
//   依存: [kadoka_shogi_user_model_e2e（モデルとパイプライン）, kadoka_shogi_runtime（対局）]
// }

#include "kadoka/model_registry/model_registry.hpp"
#include "kadoka/runtime/game_history.hpp"
#include "kadoka/runtime/headless_match.hpp"
#include "kadoka/runtime/player_api.hpp"
#include "kadoka/runtime/turn_runner.hpp"
#include "kadoka/user_model_e2e/linear_model_engine.hpp"
#include "kadoka/user_model_e2e/pipeline.hpp"

#include <cstdlib>
#include <exception>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

namespace fs = std::filesystem;
using namespace kadoka;

// {
//   責務: [require: 条件が偽なら、検査項目名を付けて例外を投げる],
//   引数: [condition: 満たすべき条件] [message: 検査項目名],
//   戻り値: []
//   エラー: [std::runtime_error: 条件が偽の場合]
// }
void require(const bool condition, const std::string& message) {
    if (!condition) {
        throw std::runtime_error("user model e2e check failed: " + message);
    }
}

// {
//   責務: [read_text: ファイル全体を文字列にする],
//   引数: [path: 読むファイル],
//   戻り値: [text: 内容]
// }
std::string read_text(const fs::path& path) {
    std::ifstream input(path);
    return std::string((std::istreambuf_iterator<char>(input)), std::istreambuf_iterator<char>());
}

// {
//   責務: [write_and_verify_history: 対局の全手順と結果を履歴2ファイルに書き出し、読み直して照合する],
//   処理: [1: 不正手があれば最初に記録して局面が進まないことを確かめる] [2: 採用された手と終局結果を記録する]
//   [3: 局面と出来事をJSONLに書く] [4: 読み直して件数・局面・結果を照合する],
//   引数: [directory: 出力先] [match: 対局結果] [rejected_first: 対局の最初に拒否された手（無ければ空）],
//   戻り値: [],
//   副作用: [directory に history.jsonl と history_events.jsonl を作る],
//   エラー: [std::runtime_error: 照合に失敗した場合]
// }
void write_and_verify_history(const fs::path& directory, const shogi::runtime::MatchResult& match,
                              const std::optional<shogi::Move>& rejected_first) {
    namespace runtime = shogi::runtime;
    fs::create_directories(directory);
    runtime::GameHistoryRecorder recorder(shogi::Position::startpos());

    // 1. 拒否された手は結果付きの出来事になり、局面は進まない。
    if (rejected_first.has_value()) {
        const runtime::ActionResult rejected = recorder.apply_and_record(
            recorder.position().side_to_move(), runtime::PlayerAction::move_action(*rejected_first));
        require(rejected.status == runtime::ActionResultStatus::Illegal && recorder.ply() == 0,
                "history must record the rejected move without advancing");
    }

    // 2. 採用された手を順に再生し、終局結果を記録する。
    for (const shogi::Move& move : match.accepted_moves) {
        const runtime::ActionResult result =
            recorder.apply_and_record(recorder.position().side_to_move(), runtime::PlayerAction::move_action(move));
        require(result.status == runtime::ActionResultStatus::Accepted, "accepted move must replay");
    }
    require(recorder.position().to_sfen() == match.final_position.to_sfen(), "replay must reach the final position");
    recorder.record_terminal(match.outcome);

    // 3. 書き出す。
    const fs::path states_path = directory / "history.jsonl";
    const fs::path events_path = directory / "history_events.jsonl";
    std::ofstream states(states_path);
    runtime::write_board_state_jsonl(states, recorder.board_states());
    states.close();
    std::ofstream events(events_path);
    runtime::write_game_aux_jsonl(events, recorder.events());
    events.close();
    require(static_cast<bool>(states) && static_cast<bool>(events), "history must be written");

    // 4. 読み直して照合する。
    const auto restored_states = runtime::deserialize_board_state_jsonl(read_text(states_path));
    require(restored_states.size() == match.accepted_moves.size() + 1 &&
                restored_states.back().sfen == match.final_position.to_sfen(),
            "board history must round-trip");
    const auto restored_events = runtime::deserialize_game_aux_jsonl(read_text(events_path));
    require(restored_events.size() == recorder.events().size() && restored_events.back().terminal.has_value() &&
                restored_events.back().terminal->result == match.outcome.result &&
                restored_events.back().terminal->reason == match.outcome.reason,
            "match result must round-trip");
}

// {
//   責務: [run_e2e: 作成から履歴出力までを1回通す],
//   処理: [1: 学習して登録する] [2: 登録から読み直してEngineにする] [3: 参照対戦相手と短く対局する]
//   [4: 初回が不正手でも対局が続くことを確かめる] [5: 対局結果と履歴を書き出して検査する],
//   引数: [fixture_dir: 同梱の固定データの場所] [work_dir: 出力先],
//   戻り値: []
// }
void run_e2e(const fs::path& fixture_dir, const fs::path& work_dir) {
    fs::remove_all(work_dir);
    const fs::path registry_dir = work_dir / "registry";
    const fs::path model_dir = work_dir / "model";

    // 1. 作成して登録する。
    model_registry::LocalModelRegistry registry(registry_dir);
    const user_model_e2e::TrainedModelRecord record =
        user_model_e2e::train_and_register(fixture_dir / "move_targets.csv", model_dir, registry);
    require(record.last_loss < record.first_loss, "training loss must decrease");

    // 2. 登録から読み直し、互換判定・SHA-256照合を通してEngineにする。
    const model_registry::LocalModelRegistry reopened(registry_dir);
    require(reopened.list().size() == 1, "registry must hold the created model");
    const auto engine = user_model_e2e::load_registered_engine(reopened, record.manifest.model_id,
                                                               record.manifest.model_version, record.checkpoint);

    // 2b. 1バイト改変したcheckpointは、SHA-256照合で拒否されることを確かめる。
    const fs::path tampered = work_dir / "tampered.ckpt";
    fs::copy_file(record.checkpoint, tampered, fs::copy_options::overwrite_existing);
    {
        std::fstream file(tampered, std::ios::in | std::ios::out | std::ios::binary);
        file.seekp(0, std::ios::end);
        file.put('\x7f');
    }
    bool tamper_rejected = false;
    try {
        static_cast<void>(user_model_e2e::load_registered_engine(reopened, record.manifest.model_id,
                                                                 record.manifest.model_version, tampered));
    } catch (const std::runtime_error&) {
        tamper_rejected = true;
    }
    require(tamper_rejected, "tampered checkpoint must be rejected by SHA-256 check");

    // 3. 参照対戦相手と、先後を入れ替えずに短く対局する。
    user_model_e2e::FirstLegalEngine reference;
    shogi::runtime::MatchLimits limits;
    limits.max_plies = 40;
    const shogi::runtime::MatchResult match =
        shogi::runtime::run_headless_match(*engine, reference, shogi::Position::startpos(), limits);
    require(!match.accepted_moves.empty(), "the created model must return at least one action");
    require(match.black_illegal_outputs == 0, "the created model must not return illegal moves");

    // 3b. Player API の JSON 境界を通して、作成モデルに1手を指させる。
    const shogi::runtime::PlayerObservation observation =
        shogi::runtime::make_player_observation(shogi::Position::startpos());
    const std::string observation_json = shogi::runtime::serialize_player_observation(observation);
    require(!observation_json.empty(), "player observation must serialize");
    static_cast<void>(shogi::runtime::deserialize_player_observation(observation_json));
    const shogi::runtime::TurnResult turn = shogi::runtime::run_engine_turn(*engine, shogi::Position::startpos());
    require(turn.status == shogi::runtime::TurnStatus::MoveApplied && turn.search_result.has_value(),
            "the created model must apply one move through the turn runner");
    const shogi::runtime::PlayerAction action =
        shogi::runtime::PlayerAction::move_action(turn.search_result->best_move);
    const std::string action_json = shogi::runtime::serialize_player_action(action);
    static_cast<void>(shogi::runtime::deserialize_player_action(action_json));

    // 4. 作成モデルの初回を不正手にしても、API の定義どおり再試行され、同じ対局になる。
    user_model_e2e::IllegalFirstEngine illegal_first(*engine);
    const shogi::runtime::MatchResult retried =
        shogi::runtime::run_headless_match(illegal_first, reference, shogi::Position::startpos(), limits);
    require(retried.black_illegal_outputs == 1, "the illegal output must be counted");
    require(retried.final_position.to_sfen() == match.final_position.to_sfen() &&
                retried.accepted_moves.size() == match.accepted_moves.size(),
            "the match must continue after an illegal move");

    // 5. 対局の全手順と結果を履歴として書き出し、読み直して照合する。
    write_and_verify_history(work_dir / "history", match, std::nullopt);
    write_and_verify_history(work_dir / "illegal_history", retried,
                             user_model_e2e::IllegalFirstEngine::illegal_opening_move());

    std::cout << "user model e2e: model=" << record.manifest.model_id << "@" << record.manifest.model_version
              << " loss=" << record.first_loss << "->" << record.last_loss << " plies=" << match.accepted_moves.size()
              << " history=" << (work_dir / "history").string() << '\n';
}

} // namespace

// {
//   責務: [main: 固定データと出力先で、ユーザーモデルの通しの検査を行い、結果を終了コードで返す],
//   引数: [argv: 固定データのディレクトリと出力先ディレクトリ],
//   戻り値: [exit_code: 成功0、失敗1、引数誤り2]
// }
int main(const int argc, char** argv) {
    if (argc != 3) {
        std::cerr << "usage: kadoka_user_model_e2e <fixture-dir> <work-dir>\n";
        return 2;
    }
    try {
        run_e2e(argv[1], argv[2]);
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
