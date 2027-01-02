#include "kadoka/training/checkpoint_manager.hpp"

#include <chrono>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <string>

// {
//   責務: [main: latest・periodic・best管理、retention、再起動後の復元を検証する],
//   処理: [1: checkpointを保存しlatest pointerを追跡する] [2: periodicを上限数に整理する]
//         [3: best metric改善とdirectory再読込を検証する],
//   引数: [],
//   戻り値: [int: 成功なら0、失敗なら1]
// }
int main() {
    using kadoka::training::CheckpointCompatibility;
    using kadoka::training::CheckpointManager;
    using kadoka::training::CheckpointState;
    using kadoka::training::load_checkpoint;

    const auto unique = std::chrono::steady_clock::now().time_since_epoch().count();
    const auto directory =
        std::filesystem::temp_directory_path() / ("kadoka-checkpoint-manager-" + std::to_string(unique));
    try {
        CheckpointManager manager(directory, 2);
        if (manager.latest_path() || manager.best_path())
            throw std::runtime_error("new manager unexpectedly has pointers");

        CheckpointState state;
        state.weights = {1, 2, 3};
        state.training_config_hash = "config-v1";
        state.dataset_version = "dataset-v1";
        state.epoch = 1;
        state.step = 1;
        const auto latest = manager.save_latest(state);
        const auto incomplete_latest = directory / "latest.pointer.zzz.tmp";
        {
            std::ofstream output(incomplete_latest);
            output << "partial";
        }
        if (manager.latest_path() != latest || load_checkpoint(latest).step != 1)
            throw std::runtime_error("latest checkpoint was not published correctly");
        std::filesystem::remove(incomplete_latest);

        state.step = 2;
        manager.save_periodic(state);
        state.step = 3;
        manager.save_periodic(state);
        state.step = 4;
        const auto newest_periodic = manager.save_periodic(state);
        const auto periodic = manager.periodic_paths();
        if (periodic.size() != 2 || periodic.front() != newest_periodic || manager.latest_path() != newest_periodic)
            throw std::runtime_error("periodic retention or latest pointer is incorrect");
        if (!std::filesystem::exists(periodic[1]))
            throw std::runtime_error("retained periodic checkpoint is missing");

        if (!manager.consider_best(state, "validation_loss", 0.4000004, true))
            throw std::runtime_error("first best checkpoint was not accepted");
        state.step = 5;
        if (manager.consider_best(state, "validation_loss", 0.4000006, true))
            throw std::runtime_error("worse best metric replaced the best checkpoint");
        if (!manager.consider_best(state, "validation_loss", 0.4000002, true))
            throw std::runtime_error("improved best metric did not replace the best checkpoint");
        const auto best = manager.best_path();
        const auto incomplete_best = directory / "best.pointer.zzz.tmp";
        {
            std::ofstream output(incomplete_best);
            output << "partial";
        }
        if (!best || load_checkpoint(*best).step != 5 || manager.best_path() != best)
            throw std::runtime_error("best pointer does not name the improved checkpoint");
        std::filesystem::remove(incomplete_best);

        CheckpointManager reopened(directory, 2);
        if (reopened.latest_path() != newest_periodic || reopened.best_path() != best)
            throw std::runtime_error("published pointers were not recovered after reopening");

        bool rejected = false;
        try {
            (void)reopened.consider_best(state, "validation_loss", 0.3, false);
        } catch (const std::runtime_error&) {
            rejected = true;
        }
        if (!rejected)
            throw std::runtime_error("changing best metric direction was accepted");

        // 過去の起動で大きい世代番号を使ったpointerが残っていても、再起動後の新しい公開が最新になることを検証する。
        const auto restart_directory = directory / "generation-restart";
        CheckpointManager previous_boot(restart_directory, 2);
        state.step = 20;
        const auto stale_checkpoint = previous_boot.save_latest(state);
        {
            std::ofstream output(restart_directory / "latest.pointer.9000000000000000");
            output << stale_checkpoint.filename().string() << '\n';
        }
        CheckpointManager restarted(restart_directory, 2);
        state.step = 21;
        const auto fresh_checkpoint = restarted.save_latest(state);
        if (restarted.latest_path() != fresh_checkpoint || load_checkpoint(fresh_checkpoint).step != 21)
            throw std::runtime_error("restarted manager did not supersede the older generation");

        // 再開時の整合検査: managerが指すlatestは、互換性が合わない設定では読み込まれないことを検証する。
        const auto resume_target = restarted.latest_path();
        if (!resume_target)
            throw std::runtime_error("restarted manager lost the latest pointer");
        bool incompatible_rejected = false;
        try {
            (void)load_checkpoint(*resume_target, CheckpointCompatibility{"config-other", {}});
        } catch (const std::runtime_error&) {
            incompatible_rejected = true;
        }
        if (!incompatible_rejected)
            throw std::runtime_error("latest checkpoint with an incompatible config was accepted");

        // 破損検出: latest pointerが指すcheckpointの破損はchecksumで検出されることを検証する。
        {
            std::fstream corrupt(*resume_target, std::ios::binary | std::ios::in | std::ios::out);
            corrupt.seekp(12);
            const char changed = 0x7f;
            corrupt.write(&changed, 1);
            corrupt.close();
            if (!corrupt)
                throw std::runtime_error("could not prepare the corrupted latest checkpoint");
        }
        bool corruption_rejected = false;
        try {
            (void)load_checkpoint(*restarted.latest_path());
        } catch (const std::runtime_error& error) {
            corruption_rejected = std::string(error.what()).find("checksum mismatch") != std::string::npos;
        }
        if (!corruption_rejected)
            throw std::runtime_error("corrupted latest checkpoint was not detected");

        // {
        //   責務: [periodic retention: 既存fileの時刻が未来でも新規latest snapshotを削除しないことを検証する],
        //   処理: [既存2件を未来時刻へ変更し、3件目の保存後に参照先と保持数を確認する]
        // }
        CheckpointManager skewed(directory / "clock-skew", 2);
        state.step = 9;
        const auto older_a = skewed.save_periodic(state);
        state.step = 10;
        const auto older_b = skewed.save_periodic(state);
        const auto future = std::filesystem::file_time_type::clock::now() + std::chrono::hours(24);
        std::filesystem::last_write_time(older_a, future);
        std::filesystem::last_write_time(older_b, future);
        state.step = 11;
        const auto latest_after_skew = skewed.save_periodic(state);
        const auto retained_after_skew = skewed.periodic_paths();
        if (!std::filesystem::is_regular_file(latest_after_skew) || skewed.latest_path() != latest_after_skew ||
            retained_after_skew.size() != 2)
            throw std::runtime_error("periodic retention deleted the newly published latest checkpoint");

        // {
        //   責務: [generation ordering: 世代番号9と10をpointer名の数値として比較することを検証する],
        //   処理: [世代9と10のpointerを手で作り、10が最新として選ばれることを確認する]
        // }
        const auto ordering_directory = directory / "generation-ordering";
        CheckpointManager ordering(ordering_directory, 2);
        state.step = 30;
        const auto ordering_first = ordering.save_latest(state);
        state.step = 31;
        const auto ordering_second = ordering.save_latest(state);
        {
            std::ofstream nine(ordering_directory / "latest.pointer.9");
            nine << ordering_first.filename().string() << '\n';
            std::ofstream ten(ordering_directory / "latest.pointer.10");
            ten << ordering_second.filename().string() << '\n';
        }
        if (ordering.latest_path() != ordering_second)
            throw std::runtime_error("latest pointer generation 10 was not ordered after generation 9");

        // {
        //   責務: [dangling pointer: 指す先のcheckpointが無いlatest pointerを拒否することを検証する],
        //   処理: [存在しないcheckpointを指すpointerを作り、latest_pathが例外で止まることを確認する]
        // }
        const auto dangling_directory = directory / "dangling-pointer";
        CheckpointManager dangling(dangling_directory, 2);
        {
            std::ofstream output(dangling_directory / "latest.pointer.1");
            output << "missing-checkpoint-1.ckpt\n";
        }
        bool dangling_rejected = false;
        try {
            (void)dangling.latest_path();
        } catch (const std::runtime_error&) {
            dangling_rejected = true;
        }
        if (!dangling_rejected)
            throw std::runtime_error("latest pointer naming a missing checkpoint was accepted");

        std::filesystem::remove_all(directory);
        return 0;
    } catch (...) {
        std::filesystem::remove_all(directory);
        throw;
    }
}
