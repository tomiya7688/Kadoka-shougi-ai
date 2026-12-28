#include "kadoka/ai_package/preset_manifest.hpp"
#include "kadoka/preset_checkpoint/preset_checkpoint_store.hpp"
#include "kadoka/training/checkpoint_manager.hpp"

#include <chrono>
#include <cstdio>
#include <filesystem>
#include <functional>
#include <string>
#include <system_error>

using kadoka::shogi::ai_package::LearningMode;
using kadoka::shogi::ai_package::PresetManifest;
using kadoka::shogi::preset_checkpoint::PresetCheckpointError;
using kadoka::shogi::preset_checkpoint::PresetCheckpointErrorCode;
using kadoka::shogi::preset_checkpoint::PresetCheckpointStore;
using kadoka::shogi::preset_checkpoint::PresetOrigin;
using kadoka::training::CheckpointState;

namespace {

// 失敗した検査の件数。CHECK が加算し、main の戻り値に使う。
int g_failures = 0;

// {
//   責務: [check: 条件を1件検査し、失敗なら説明を表示して件数を増やす],
//   引数: [ok: 検査する条件の結果] [what: 検査内容の説明],
//   戻り値: []
// }
void check(bool ok, const std::string& what) {
    if (!ok) {
        ++g_failures;
        std::fprintf(stderr, "FAILED: %s\n", what.c_str());
    }
}

// {
//   責務: [TempDirectory: テスト用の一時directoryを作り、終了時に削除する],
//   フィールド: [path: 一時directoryのpath]
// }
struct TempDirectory {
    std::filesystem::path path;

    // {
    //   責務: [TempDirectory: 一意な名前の一時directoryを作る],
    //   引数: [],
    //   戻り値: [],
    //   エラー: [作成に失敗した場合はfilesystem_error]
    // }
    TempDirectory() {
        const auto unique = std::chrono::steady_clock::now().time_since_epoch().count();
        path = std::filesystem::temp_directory_path() / ("kadoka-preset-checkpoint-test-" + std::to_string(unique));
        std::filesystem::create_directories(path);
    }

    // {
    //   責務: [~TempDirectory: 一時directoryを再帰的に削除する],
    //   引数: [],
    //   戻り値: [],
    //   副作用: [一時directoryとその中身を削除する（失敗は無視する）]
    // }
    ~TempDirectory() {
        std::error_code ignored;
        std::filesystem::remove_all(path, ignored);
    }
};

// {
//   責務: [make_manifest: テスト用のPreset manifestを作る],
//   引数: [id: Technique ID] [learning: 学習の扱い],
//   戻り値: [PresetManifest: 検証を通る既定のmanifest]
// }
PresetManifest make_manifest(const std::string& id, LearningMode learning) {
    PresetManifest manifest;
    manifest.id = id;
    manifest.version = "1";
    manifest.compatible_games = {"shogi"};
    manifest.learning = learning;
    manifest.config = "{}";
    return manifest;
}

// {
//   責務: [make_state: 指定したconfig_hashを持つ学習状態を作る],
//   引数: [config_hash: 学習設定のhash],
//   戻り値: [CheckpointState: 保存に使う学習状態]
// }
CheckpointState make_state(const std::string& config_hash) {
    CheckpointState state;
    state.epoch = 1;
    state.step = 1;
    state.weights = {1, 2, 3};
    state.training_config_hash = config_hash;
    state.dataset_version = "dataset-v1";
    return state;
}

// {
//   責務: [expect_error: 関数が指定した理由のPresetCheckpointErrorで拒否されるかを検査する],
//   引数: [code: 期待する拒否理由] [action: 検査する操作] [what: 検査内容の説明],
//   戻り値: [bool: 期待どおり拒否されたらtrue]
// }
bool expect_error(PresetCheckpointErrorCode code, const std::function<void()>& action, const std::string& what) {
    try {
        action();
    } catch (const PresetCheckpointError& error) {
        const bool same = error.code() == code;
        if (!same)
            std::fprintf(stderr, "  wrong code for %s: %s\n", what.c_str(), error.what());
        return same;
    } catch (...) {
        std::fprintf(stderr, "  unexpected exception type for %s\n", what.c_str());
        return false;
    }
    return false;
}

// {
//   責務: [test_untrained_save_rejected: 未学習のsaveが拒否され、学習後のsaveとloadが成功することを検査する],
//   引数: [root: 一時directory],
//   戻り値: []
// }
void test_untrained_save_rejected(const std::filesystem::path& root) {
    PresetCheckpointStore store(root, make_manifest("tech-a", LearningMode::trainable), "cfg-a", PresetOrigin::user, "",
                                1);
    const auto state = make_state("cfg-a");
    check(expect_error(
              PresetCheckpointErrorCode::untrained_save, [&] { store.save(state, 0); }, "untrained save"),
          "未学習のsaveは untrained_save で拒否される");
    check(!store.load().has_value(), "未学習の後はloadが空");

    const auto saved = store.save(state, 1);
    check(std::filesystem::is_regular_file(saved), "学習後のsaveでcheckpointができる");
    check(std::filesystem::is_regular_file(store.directory() / "preset_record.json"),
          "saveでpreset_record.jsonが書かれる");
    const auto loaded = store.load();
    check(loaded.has_value() && *loaded == saved, "学習後のloadが保存したcheckpointを返す");
}

// {
//   責務: [test_identity_mismatch_rejected: preset_idやconfig_hashが記録と違うloadが拒否されることを検査する],
//   引数: [root: 一時directory],
//   戻り値: []
// }
void test_identity_mismatch_rejected(const std::filesystem::path& root) {
    // 利用者のPresetは保存先がpreset_idで決まるため、config_hashの違いだけを検査する。
    {
        PresetCheckpointStore store(root, make_manifest("tech-b", LearningMode::trainable), "cfg-a", PresetOrigin::user,
                                    "", 1);
        store.save(make_state("cfg-a"), 1);
        PresetCheckpointStore other(root, make_manifest("tech-b", LearningMode::trainable), "cfg-b", PresetOrigin::user,
                                    "", 1);
        check(expect_error(
                  PresetCheckpointErrorCode::record_mismatch, [&] { static_cast<void>(other.load()); },
                  "config mismatch"),
              "config_hashが違うloadは record_mismatch で拒否される");
    }

    // 公式AIは保存先がai_idで決まるため、preset_idの違いを検査する。
    {
        PresetCheckpointStore store(root, make_manifest("tech-c", LearningMode::trainable), "cfg-c",
                                    PresetOrigin::official, "ai-x", 1);
        store.save(make_state("cfg-c"), 1);
        PresetCheckpointStore other(root, make_manifest("tech-d", LearningMode::trainable), "cfg-c",
                                    PresetOrigin::official, "ai-x", 1);
        check(expect_error(
                  PresetCheckpointErrorCode::record_mismatch, [&] { static_cast<void>(other.load()); },
                  "preset mismatch"),
              "preset_idが違うloadは record_mismatch で拒否される");
    }
}

// {
//   責務: [test_user_cannot_write_official: 利用者のPresetが公式AIのnamespaceを指定した場合に拒否されることを検査する],
//   引数: [root: 一時directory],
//   戻り値: []
// }
void test_user_cannot_write_official(const std::filesystem::path& root) {
    check(expect_error(
              PresetCheckpointErrorCode::namespace_violation,
              [&] {
                  PresetCheckpointStore store(root, make_manifest("tech-e", LearningMode::trainable), "cfg-e",
                                              PresetOrigin::user, "ai-y", 1);
              },
              "user with ai_id"),
          "userがai_idを指定してofficial/へ書こうとすると namespace_violation で拒否される");
    check(!std::filesystem::exists(root / "official"), "拒否時にofficial/が作られない");

    PresetCheckpointStore reference(root, make_manifest("tech-f", LearningMode::trainable), "cfg-f",
                                    PresetOrigin::official_reference, "", 1);
    check(reference.directory() == root / "users" / "tech-f" / "lineage-1", "official_referenceの保存先はusers/配下");
}

// {
//   責務: [test_namespace_layout: 出自ごとの保存先が正しい名前空間になることを検査する],
//   引数: [root: 一時directory],
//   戻り値: []
// }
void test_namespace_layout(const std::filesystem::path& root) {
    PresetCheckpointStore official(root, make_manifest("tech-g", LearningMode::trainable), "cfg-g",
                                   PresetOrigin::official, "ai-z", 1);
    check(official.directory() == root / "official" / "ai-z" / "lineage-1",
          "officialの保存先は official/<ai_id>/lineage-1");
    PresetCheckpointStore user(root, make_manifest("tech-g", LearningMode::trainable), "cfg-g", PresetOrigin::user, "",
                               1);
    check(user.directory() == root / "users" / "tech-g" / "lineage-1", "userの保存先は users/<preset_id>/lineage-1");
}

// {
//   責務: [test_reset_starts_new_lineage: resetでlineageが増え、新しいdirectoryでlatestが空になることを検査する],
//   引数: [root: 一時directory],
//   戻り値: []
// }
void test_reset_starts_new_lineage(const std::filesystem::path& root) {
    PresetCheckpointStore store(root, make_manifest("tech-h", LearningMode::trainable), "cfg-h", PresetOrigin::user, "",
                                1);
    const auto old_directory = store.directory();
    store.save(make_state("cfg-h"), 1);

    store.reset();
    check(store.lineage() == 2, "resetでlineageが1増える");
    check(store.directory() != old_directory, "resetで新しいdirectoryになる");
    check(store.directory() == root / "users" / "tech-h" / "lineage-2", "新しい系統の保存先が lineage-2 になる");
    check(std::filesystem::is_directory(store.directory()), "新しい系統のdirectoryが作られる");
    check(!store.load().has_value(), "reset直後はlatestが空");

    // 古い系統は残り、読み込める。
    PresetCheckpointStore previous(root, make_manifest("tech-h", LearningMode::trainable), "cfg-h", PresetOrigin::user,
                                   "", 1);
    check(previous.load().has_value(), "古い系統のcheckpointは残る");
}

// {
//   責務: [test_none_rejects_save_and_reset: learningがnoneのPresetでsaveとresetが拒否されることを検査する],
//   引数: [root: 一時directory],
//   戻り値: []
// }
void test_none_rejects_save_and_reset(const std::filesystem::path& root) {
    PresetCheckpointStore store(root, make_manifest("tech-i", LearningMode::none), "cfg-i", PresetOrigin::user, "", 1);
    check(expect_error(
              PresetCheckpointErrorCode::learning_disabled, [&] { store.save(make_state("cfg-i"), 1); }, "none save"),
          "learningがnoneのsaveは learning_disabled で拒否される");
    check(expect_error(
              PresetCheckpointErrorCode::learning_disabled, [&] { store.reset(); }, "none reset"),
          "learningがnoneのresetは learning_disabled で拒否される");
}

// {
//   責務: [test_fixed_allows_load_only: learningがfixedのPresetがloadのみ可能で、resetが拒否されることを検査する],
//   引数: [root: 一時directory],
//   戻り値: []
// }
void test_fixed_allows_load_only(const std::filesystem::path& root) {
    {
        PresetCheckpointStore trainable(root, make_manifest("tech-j", LearningMode::trainable), "cfg-j",
                                        PresetOrigin::user, "", 1);
        trainable.save(make_state("cfg-j"), 1);
    }
    PresetCheckpointStore fixed(root, make_manifest("tech-j", LearningMode::fixed), "cfg-j", PresetOrigin::user, "", 1);
    check(fixed.load().has_value(), "fixedは学習済みcheckpointをloadできる");
    check(expect_error(
              PresetCheckpointErrorCode::learning_disabled, [&] { fixed.reset(); }, "fixed reset"),
          "learningがfixedのresetは learning_disabled で拒否される");
    check(expect_error(
              PresetCheckpointErrorCode::learning_disabled, [&] { fixed.save(make_state("cfg-j"), 1); }, "fixed save"),
          "learningがfixedのsaveは learning_disabled で拒否される");
}

// {
//   責務: [test_symlink_into_official_rejected: users/配下のsymlinkがofficial/を指す時、userのopenがnamespace_violationで拒否されることを検査する],
//   引数: [root: 一時directory],
//   戻り値: []
//   補足: [symlinkが作れない環境では作成失敗を明示的に失敗として記録する（検査を省略しない）]
// }
void test_symlink_into_official_rejected(const std::filesystem::path& root) {
    std::filesystem::create_directories(root / "official" / "ai-s");
    std::filesystem::create_directories(root / "users");
    std::error_code ec;
    std::filesystem::create_directory_symlink(root / "official" / "ai-s", root / "users" / "tech-s", ec);
    if (ec) {
        check(false, "symlinkを作成できません（テストを無効化できないため失敗とする）: " + ec.message());
        return;
    }
    check(expect_error(
              PresetCheckpointErrorCode::namespace_violation,
              [&] {
                  PresetCheckpointStore store(root, make_manifest("tech-s", LearningMode::trainable), "cfg-s",
                                              PresetOrigin::user, "", 1);
              },
              "user symlink into official"),
          "users/配下のsymlinkがofficial/を指すuserのopenは namespace_violation で拒否される");
    check(!std::filesystem::exists(root / "official" / "ai-s" / "lineage-1"),
          "拒否時にofficial/側へlineageが作られない");
}

// {
//   責務: [test_save_rejects_namespace_swap_after_open: 構築後に保存先がofficial/を指すsymlinkへ差し替えられた時、saveが拒否され書込みが起きないことを検査する],
//   引数: [root: 一時directory],
//   戻り値: []
//   補足: [symlinkが作れない環境では作成失敗を明示的に失敗として記録する（検査を省略しない）]
// }
void test_save_rejects_namespace_swap_after_open(const std::filesystem::path& root) {
    PresetCheckpointStore store(root, make_manifest("tech-t", LearningMode::trainable), "cfg-t", PresetOrigin::user, "",
                                1);

    // 構築後に users/tech-t/lineage-1 を削除し、official/ai-t/lineage-1 を指すsymlinkへ差し替える。
    const auto official_target = root / "official" / "ai-t" / "lineage-1";
    std::filesystem::create_directories(official_target);
    std::filesystem::remove_all(store.directory());
    std::error_code ec;
    std::filesystem::create_directory_symlink(official_target, store.directory(), ec);
    if (ec) {
        check(false, "symlinkを作成できません（テストを無効化できないため失敗とする）: " + ec.message());
        return;
    }
    check(expect_error(
              PresetCheckpointErrorCode::namespace_violation, [&] { store.save(make_state("cfg-t"), 1); },
              "save after swap to official"),
          "構築後にofficial/を指すsymlinkへ差し替えられたsaveは namespace_violation で拒否される");
    check(!std::filesystem::exists(official_target / "preset_record.json"),
          "拒否時にofficial/側へpreset_record.jsonが作られない");
    check(std::filesystem::is_empty(official_target), "拒否時にofficial/側へcheckpointが作られない");
}

// {
//   責務: [test_reset_rollback_on_namespace_violation: resetがnamespace違反で失敗した時、系統番号と保存先が変わらないことを検査する],
//   引数: [root: 一時directory],
//   戻り値: []
//   補足: [symlinkが作れない環境では作成失敗を明示的に失敗として記録する（検査を省略しない）]
// }
void test_reset_rollback_on_namespace_violation(const std::filesystem::path& root) {
    PresetCheckpointStore store(root, make_manifest("tech-r", LearningMode::trainable), "cfg-r", PresetOrigin::user, "",
                                1);
    const auto old_directory = store.directory();

    // 構築後に users/tech-r を official/ai-r を指すsymlinkへ差し替え、次の系統が名前空間違反になる状態を作る。
    std::filesystem::create_directories(root / "official" / "ai-r");
    std::filesystem::rename(root / "users" / "tech-r", root / "users" / "tech-r-moved");
    std::error_code ec;
    std::filesystem::create_directory_symlink(root / "official" / "ai-r", root / "users" / "tech-r", ec);
    if (ec) {
        check(false, "symlinkを作成できません（テストを無効化できないため失敗とする）: " + ec.message());
        return;
    }
    check(expect_error(
              PresetCheckpointErrorCode::namespace_violation, [&] { store.reset(); }, "reset into official"),
          "resetの候補がofficial/を指す時は namespace_violation で拒否される");
    check(store.lineage() == 1, "失敗したresetで系統番号が進まない");
    check(store.directory() == old_directory, "失敗したresetで保存先directoryが変わらない");
}

} // namespace

// {
//   責務: [main: Preset checkpointの保存、読込、リセットと拒否規則を検証する],
//   処理: [1: 未学習save・load照合・名前空間・系統リセット・learning規則を順に検査する]
//         [2: symlinkを使った名前空間回避と、reset失敗時の系統の保持を検査する],
//   引数: [],
//   戻り値: [int: 成功なら0、失敗なら1]
// }
int main() {
    const TempDirectory temp;
    test_untrained_save_rejected(temp.path / "untrained");
    test_identity_mismatch_rejected(temp.path / "mismatch");
    test_user_cannot_write_official(temp.path / "namespace");
    test_namespace_layout(temp.path / "layout");
    test_reset_starts_new_lineage(temp.path / "reset");
    test_none_rejects_save_and_reset(temp.path / "none");
    test_fixed_allows_load_only(temp.path / "fixed");
    test_symlink_into_official_rejected(temp.path / "symlink");
    test_save_rejects_namespace_swap_after_open(temp.path / "save-swap");
    test_reset_rollback_on_namespace_violation(temp.path / "reset-rollback");

    if (g_failures != 0) {
        std::fprintf(stderr, "preset_checkpoint_test: %d failure(s)\n", g_failures);
        return 1;
    }
    std::printf("preset_checkpoint_test: all checks passed\n");
    return 0;
}
