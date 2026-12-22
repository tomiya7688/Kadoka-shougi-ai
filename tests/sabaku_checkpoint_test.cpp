#include "kadoka/sabaku/sabaku_checkpoint.hpp"
#include "kadoka/training/checkpoint_manager.hpp"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <iostream>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using kadoka::sabaku::AbObservation;
using kadoka::sabaku::decode_tuning_state;
using kadoka::sabaku::encode_tuning_state;
using kadoka::sabaku::GameOutcome;
using kadoka::sabaku::GamePhase;
using kadoka::sabaku::LeagueCycleRequest;
using kadoka::sabaku::load_tuning_checkpoint;
using kadoka::sabaku::resume_from_latest;
using kadoka::sabaku::run_and_save_cycle;
using kadoka::sabaku::TuningParameter;
using kadoka::sabaku::TuningPolicy;
using kadoka::sabaku::TuningState;
using kadoka::training::CheckpointManager;

// {
//   責務: [require: Releaseでも回帰条件を評価し、失敗理由を報告する],
//   処理: [1: 条件が偽なら例外を送出する],
//   引数: [condition: 期待条件] [message: 失敗理由],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [条件が偽なら runtime_error]
// }
void require(const bool condition, const char* message) {
    if (!condition)
        throw std::runtime_error(message);
}

// {
//   責務: [make_state: 試験用の学習状態（値 0.5、範囲 [0,1]、幅 0.1、サイクル 0）を作る],
//   処理: [1: 設定を作り、サイクル0の状態を返す],
//   引数: [],
//   戻り値: [state: 試験用の学習状態],
//   副作用: [なし],
//   エラー: [なし]
// }
TuningState make_state() {
    TuningState state;
    state.parameter.name = "test_parameter";
    state.parameter.value = 0.5;
    state.parameter.min_value = 0.0;
    state.parameter.max_value = 1.0;
    state.parameter.step = 0.1;
    state.cycle = 0;
    state.policy.min_games = 4;
    state.policy.adopt_margin = 0.02;
    return state;
}

// {
//   責務: [make_policy: 試験用の採否の基準（最少4局、余裕 0.02）を作る],
//   処理: [1: 基準を作って返す],
//   引数: [],
//   戻り値: [policy: 試験用の基準],
//   副作用: [なし],
//   エラー: [なし]
// }
TuningPolicy make_policy() {
    TuningPolicy policy;
    policy.min_games = 4;
    policy.adopt_margin = 0.02;
    return policy;
}

// {
//   責務: [make_request: 対局結果を固定するリーグ1サイクルの入力（4局）を作る],
//   処理: [1: 4局の callback を作り、結果を全局 outcome にする],
//   引数: [outcome: 全局の結果],
//   戻り値: [request: リーグ1サイクルの入力],
//   副作用: [なし],
//   エラー: [なし]
// }
LeagueCycleRequest make_request(const GameOutcome outcome) {
    LeagueCycleRequest request;
    request.games = 4;
    request.play = [outcome](GamePhase, std::size_t) { return outcome; };
    return request;
}

// {
//   責務: [test_state_round_trip: 学習状態の符号化が丸めなく復元されることを検査する],
//   処理: [1: 0.1 と 0.2 を含む状態を符号化して復元する] [2: 値・範囲・幅・サイクルが一致することを確かめる],
//   引数: [],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [不一致なら runtime_error]
// }
void test_state_round_trip() {
    TuningState state = make_state();
    state.parameter.value = 0.1 + 0.2;
    state.parameter.step = 1.0 / 3.0;
    state.cycle = 42;
    state.policy.min_games = 37;
    state.policy.adopt_margin = 1.0 / 7.0;
    state.evidence = kadoka::sabaku::AbObservation{3, 2, 1};
    const TuningState restored = decode_tuning_state(encode_tuning_state(state));
    require(restored.parameter.value == state.parameter.value, "value must round trip exactly");
    require(restored.parameter.step == state.parameter.step, "step must round trip exactly");
    require(restored.parameter.name == state.parameter.name, "name must round trip");
    require(restored.cycle == 42, "cycle must round trip");
    require(restored.policy.min_games == 37, "min_games must round trip");
    require(restored.policy.adopt_margin == state.policy.adopt_margin, "adopt_margin must round trip exactly");
    require(restored.evidence.wins == 3 && restored.evidence.losses == 2 && restored.evidence.draws == 1,
            "the cumulative evidence must round trip");
}

// {
//   責務: [test_adopt_saves_latest_and_best: 採用されたサイクルで latest と best が保存され、再開できることを検査する],
//   処理: [1: 4局すべて勝つリーグを1回行う] [2: 値が 0.6 になり latest と best が保存されることを確かめる]
//         [3: latest から読むと同じ値になることを確かめる] [4: resume_from_latest で同じ値から再開できることを確かめる],
//   引数: [],
//   戻り値: [],
//   副作用: [作業ディレクトリに checkpoint を作る],
//   エラー: [不一致なら runtime_error]
// }
void test_adopt_saves_latest_and_best(const std::filesystem::path& root) {
    CheckpointManager manager(root / "adopt", 2);
    const TuningState next =
        run_and_save_cycle(manager, make_state(), make_request(GameOutcome::CandidateWin), make_policy());
    require(std::abs(next.parameter.value - 0.6) < 1e-12, "a winning league must move the value by one step");
    require(next.cycle == 1, "the cycle count must advance");
    require(manager.latest_path().has_value(), "the latest checkpoint must be saved");
    require(manager.best_path().has_value(), "an adopted cycle must update the best checkpoint");

    const TuningState loaded = load_tuning_checkpoint(*manager.latest_path(), make_policy());
    require(loaded.parameter.value == next.parameter.value, "the latest checkpoint must hold the adopted value");
    const auto resumed = resume_from_latest(manager, make_policy());
    require(resumed.has_value() && resumed->cycle == 1, "resume must continue from the latest checkpoint");
    require(next.evidence.wins == 4 && next.evidence.losses == 0, "the evidence must add this cycle");
    require(next.policy.min_games == 50 && next.policy.adopt_margin == 0.1,
            "a 4-game cycle must calibrate the policy to the bounds");
    require(loaded.policy.min_games == next.policy.min_games, "the calibrated policy must be saved");
}

// {
//   責務: [test_min_games_is_enforced: 対局数が最少対局数に満たないサイクルを拒否し、保存しないことを検査する],
//   処理: [1: 最少対局数を5にした状態で4局のサイクルを行い、例外になることを確かめる] [2: latest が作られないことを確かめる],
//   引数: [root: 作業ディレクトリ],
//   戻り値: [],
//   副作用: [作業ディレクトリに checkpoint を作る（拒否されたら作らない）],
//   エラー: [拒否されない・保存される場合は runtime_error]
// }
void test_min_games_is_enforced(const std::filesystem::path& root) {
    CheckpointManager manager(root / "short", 2);
    TuningState state = make_state();
    state.policy.min_games = 5;
    bool rejected = false;
    try {
        static_cast<void>(run_and_save_cycle(manager, state, make_request(GameOutcome::CandidateWin), make_policy()));
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "a cycle shorter than min_games must be rejected");
    require(!manager.latest_path().has_value(), "a rejected cycle must not save a checkpoint");
}

// {
//   責務: [test_hold_keeps_value_without_best: 採用されなかったサイクルは値を保ち best を作らないことを検査する],
//   処理: [1: 4局すべて負けるリーグを1回行う] [2: 値が 0.5 のままで best が無いことを確かめる],
//   引数: [],
//   戻り値: [],
//   副作用: [作業ディレクトリに checkpoint を作る],
//   エラー: [不一致なら runtime_error]
// }
void test_hold_keeps_value_without_best(const std::filesystem::path& root) {
    CheckpointManager manager(root / "hold", 2);
    const TuningState next =
        run_and_save_cycle(manager, make_state(), make_request(GameOutcome::CandidateLoss), make_policy());
    require(next.parameter.value == 0.5, "a losing league must keep the value");
    require(next.policy.min_games == 50, "the calibrated policy must still be saved when held");
    require(manager.latest_path().has_value(), "the latest checkpoint must still be saved");
    require(!manager.best_path().has_value(), "a held cycle must not update the best checkpoint");
}

// {
//   責務: [test_incompatible_policy_is_rejected: 採否の基準が違う checkpoint の読込を拒否することを検査する],
//   処理: [1: 保存済みの latest を別の最少対局数の基準で読む] [2: 例外になることを確かめる] [3: 保存先が無いなら再開は空を返すことを確かめる],
//   引数: [root: 作業ディレクトリ],
//   戻り値: [],
//   副作用: [checkpoint を読む],
//   エラー: [拒否されない・空が返らない場合は runtime_error]
// }
void test_incompatible_policy_is_rejected(const std::filesystem::path& root) {
    CheckpointManager manager(root / "adopt", 2);
    TuningPolicy other = make_policy();
    other.min_games = 5;
    bool rejected = false;
    try {
        static_cast<void>(load_tuning_checkpoint(*manager.latest_path(), other));
    } catch (const std::exception&) {
        rejected = true;
    }
    require(rejected, "a checkpoint with another policy must be rejected");

    CheckpointManager empty(root / "empty", 2);
    require(!resume_from_latest(empty, make_policy()).has_value(), "an empty directory must not resume");
}

// {
//   責務: [test_invalid_state_is_rejected: 不正な符号化（版違い・行数違い・非有限値）を拒否することを検査する],
//   処理: [1: 版違いを拒否する] [2: 行数違いを拒否する] [3: 非有限の値は符号化で拒否する],
//   引数: [],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [拒否されなければ runtime_error]
// }
void test_invalid_state_is_rejected() {
    const std::string wrong_version = "other.v1\nx\n0x1p-1\n0x0p+0\n0x1p+0\n0x1p-3\n0\n";
    bool rejected = false;
    try {
        static_cast<void>(decode_tuning_state(std::vector<std::uint8_t>(wrong_version.begin(), wrong_version.end())));
    } catch (const std::runtime_error&) {
        rejected = true;
    }
    require(rejected, "an unknown format version must be rejected");

    TuningState nan_state = make_state();
    nan_state.parameter.value = std::nan("");
    rejected = false;
    try {
        static_cast<void>(encode_tuning_state(nan_state));
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "a non-finite value must be rejected");
}

} // namespace

int main() {
    const std::filesystem::path root = "sabaku_checkpoint_test_work";
    try {
        std::filesystem::remove_all(root);
        test_state_round_trip();
        test_adopt_saves_latest_and_best(root);
        test_hold_keeps_value_without_best(root);
        test_min_games_is_enforced(root);
        test_incompatible_policy_is_rejected(root);
        test_invalid_state_is_rejected();
        std::filesystem::remove_all(root);
    } catch (const std::exception& error) {
        std::cerr << "sabaku checkpoint test failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "sabaku checkpoint test passed\n";
    return 0;
}
