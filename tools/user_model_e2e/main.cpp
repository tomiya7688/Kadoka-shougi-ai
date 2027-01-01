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
//   責務: [run_e2e: 作成から履歴出力までを1回通す],
//   処理: [1: 学習して登録する] [2: 登録から読み直してEngineにする] [3: 参照対戦相手と短く対局する] [4: 対局履歴を書き出して検査する],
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

    // 3c. 不正な手は illegal として返り、局面は変わらず、同じ局面から次の手番を続けられることを確かめる。
    const shogi::runtime::PlayerAction illegal_action =
        shogi::runtime::PlayerAction::move_action(shogi::runtime::move_from_usi("5e5d"));
    const shogi::runtime::NativeActionApplication rejected =
        shogi::runtime::apply_player_action(shogi::Position::startpos(), illegal_action);
    require(rejected.result.status == shogi::runtime::ActionResultStatus::Illegal &&
                !rejected.next_position.has_value(),
            "an illegal action must be reported as illegal without a new position");
    const shogi::runtime::TurnResult continued = shogi::runtime::run_engine_turn(*engine, shogi::Position::startpos());
    require(continued.status == shogi::runtime::TurnStatus::MoveApplied,
            "the created model must still apply a move after an illegal action");

    // 4. 対局の開始局面と終局局面を履歴として書き出し、読み直して照合する。
    const std::string game_id = shogi::runtime::generate_ulid();
    const shogi::runtime::BoardStateRecord first =
        shogi::runtime::make_board_state_record(game_id, 0, shogi::Position::startpos());
    const shogi::runtime::BoardStateRecord last =
        shogi::runtime::make_board_state_record(game_id, match.accepted_moves.size(), match.final_position);
    const fs::path history_path = work_dir / "history.jsonl";
    std::ofstream history(history_path);
    history << shogi::runtime::serialize_board_state_jsonl(std::vector<shogi::runtime::BoardStateRecord>{first, last});
    history.close();
    require(static_cast<bool>(history), "history must be written");

    std::ifstream history_input(history_path);
    const std::string history_text((std::istreambuf_iterator<char>(history_input)), std::istreambuf_iterator<char>());
    const auto restored = shogi::runtime::deserialize_board_state_jsonl(history_text);
    require(restored.size() == 2 && restored.front().sfen == first.sfen && restored.back().sfen == last.sfen,
            "history must round-trip");

    std::cout << "user model e2e: model=" << record.manifest.model_id << "@" << record.manifest.model_version
              << " loss=" << record.first_loss << "->" << record.last_loss << " plies=" << match.accepted_moves.size()
              << " history=" << history_path.string() << '\n';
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
