#pragma once

// {
//   責務: [砂漠のおてんば姫（#304）段階3の checkpoint 接続を提供する。リーグ1サイクルの結果を checkpoint_manager の latest・best へ保存し、保存済みの調整値から再開する],
//   依存: [kadoka_shogi_sabaku（リーグ1サイクル・設定の自動調整）] [kadoka_shogi_checkpoint_manager（latest・best の保存）] [kadoka_shogi_best_manifest（config hash）]
// }

#include "kadoka/sabaku/sabaku_league.hpp"
#include "kadoka/training/checkpoint_manager.hpp"

#include <cstdint>
#include <filesystem>
#include <optional>
#include <vector>

namespace kadoka::sabaku {

// {
//   責務: [TuningState: 自動調整の学習状態（調整する設定・完了したサイクル数・現在の採否の基準・全サイクルの累積集計）を保持する],
//   フィールド: [parameter: 現在の設定値] [cycle: 完了したリーグサイクル数]
//              [policy: 現在の採否の基準（#304 の初期値から始め、累積の実測で更新する）] [evidence: 全サイクルの累積の対局集計]
// }
struct TuningState {
    TuningParameter parameter;
    std::uint64_t cycle = 0;
    TuningPolicy policy;
    AbObservation evidence;
};

// {
//   責務: [encode_tuning_state: 学習状態を checkpoint の weights へ書く UTF-8 テキストに符号化する。数値は hexfloat で丸めなく保存する],
//   処理: [1: 版の行を書く] [2: 設定名・値・下限・上限・幅・サイクル数・最少対局数・採用の余裕・累積の集計を1行ずつ書く],
//   引数: [state: 符号化する学習状態],
//   戻り値: [bytes: 符号化した列],
//   副作用: [なし],
//   エラー: [設定名に改行が含まれる、または数値が非有限なら invalid_argument]
// }
[[nodiscard]] std::vector<std::uint8_t> encode_tuning_state(const TuningState& state);

// {
//   責務: [decode_tuning_state: encode_tuning_state の出力から学習状態を復元する],
//   処理: [1: 版の行を確かめる] [2: 行数と各数値を検査する] [3: 設定を復元する],
//   引数: [bytes: 符号化された列],
//   戻り値: [state: 復元した学習状態],
//   副作用: [なし],
//   エラー: [版・行数・数値が不正なら runtime_error]
// }
[[nodiscard]] TuningState decode_tuning_state(const std::vector<std::uint8_t>& bytes);

// {
//   責務: [tuning_policy_config_hash: 採否の基準から checkpoint の互換用 config hash を作る],
//   処理: [1: 最少対局数と採用の余裕を hexfloat の文字列で map に入れる] [2: compute_config_hash で sha256 hash を作る],
//   引数: [policy: 採否の基準],
//   戻り値: [hash: sha256:形式の config hash],
//   副作用: [なし],
//   エラー: [なし]
// }
[[nodiscard]] std::string tuning_policy_config_hash(const TuningPolicy& policy);

// {
//   責務: [run_and_save_cycle: リーグ1サイクルを行い、調整後の設定と実測で更新した採否の基準を latest に保存する。採用なら best も更新する],
//   処理: [1: 対局数が current の最少対局数以上か検査する] [2: current の設定と採否の基準で run_league_cycle を行う]
//         [3: 累積集計を足し、calibrate_policy で採否の基準を更新する] [4: 集計と設定を metrics に写して save_latest する]
//         [5: 採用（Adopt）なら candidate_rate で consider_best する] [6: 次の状態を返す],
//   引数: [manager: checkpoint の保存先] [current: 現在の学習状態] [request: リーグ1サイクルの入力（parameter と policy は current から写す）] [policy: 互換性の基準（初期値の採否の基準。config hash に使い、実測で変わらない）],
//   戻り値: [next: 調整後の学習状態],
//   副作用: [対局 callback を呼び、checkpoint を保存する],
//   エラー: [対局数が最少対局数未満、または run_league_cycle と checkpoint の検査に違反すると例外を送出する]
// }
[[nodiscard]] TuningState run_and_save_cycle(training::CheckpointManager& manager, const TuningState& current,
                                             LeagueCycleRequest request, const TuningPolicy& policy);

// {
//   責務: [load_tuning_checkpoint: 保存済みの checkpoint を読み、互換性（基準 policy の hash と版）を検査して学習状態を返す],
//   処理: [1: policy から期待する hash と版を作る] [2: load_checkpoint で検査して読む] [3: weights を decode_tuning_state で復元する],
//   引数: [path: checkpoint のパス] [policy: 採否の基準（互換性の検査に使う）],
//   戻り値: [state: 復元した学習状態],
//   副作用: [ファイルを読む],
//   エラー: [互換性・破損の検査に失敗すると例外を送出する]
// }
[[nodiscard]] TuningState load_tuning_checkpoint(const std::filesystem::path& path, const TuningPolicy& policy);

// {
//   責務: [resume_from_latest: latest checkpoint があればそこから学習状態を再開する],
//   処理: [1: latest_path が無ければ空を返す] [2: あれば load_tuning_checkpoint で読む],
//   引数: [manager: checkpoint の保存先] [policy: 採否の基準],
//   戻り値: [state: 再開できる学習状態。未保存なら空],
//   副作用: [ファイルを読む],
//   エラー: [読めない・互換性のない checkpoint は例外を送出する]
// }
[[nodiscard]] std::optional<TuningState> resume_from_latest(const training::CheckpointManager& manager,
                                                            const TuningPolicy& policy);

} // namespace kadoka::sabaku
