#pragma once

// {
//   責務: [トラップネズミ（#307）段階2の League 連携として、リーグ対局の罠の結果を TrapLeagueStats へ集計し、公式 AI の設定を共通 AI Pool（ParticipantRegistry）へ登録する],
//   依存: [kadoka_shogi_trap_mouse] [kadoka_shogi_best_manifest]
// }

#include "kadoka/best/participant_registry.hpp"
#include "kadoka/trap_mouse/opponent_model.hpp"
#include "kadoka/trap_mouse/trap_mouse.hpp"

#include <span>
#include <string>

namespace kadoka::trap_mouse {

// {
//   責務: [TrapMatchRecord: リーグ対局1局のうち、罠に関する結果を表す],
//   フィールド: [trap_used: この対局で罠を採用した手を指したか] [trap_failed: 罠の手が baseline より裏目に出たか] [realized_gain: 罠の手の実現評価から同局面の baseline の評価を引いた値（手番側の視点、罠を採用していない時は 0）]
//   補足: [trap_failed は trap_used が真の時だけ真にできる]
// }
struct TrapMatchRecord {
    bool trap_used = false;
    bool trap_failed = false;
    double realized_gain = 0.0;
};

// {
//   責務: [aggregate_trap_league_stats: リーグ対局の罠の結果を重み更新の入力 TrapLeagueStats へ集計する],
//   処理: [1: 各対局の利得の有限性と失敗フラグの整合を検証する] [2: 罠を採用した対局だけを数える] [3: 対局数・平均利得・失敗率を求める],
//   引数: [records: リーグ対局1局ごとの罠の結果],
//   戻り値: [sample_count は罠を採用した対局数、平均利得と失敗率は罠を採用した対局の値。採用が0件なら 0 の成績],
//   副作用: [なし],
//   エラー: [利得が非有限、または罠を採用していない対局で失敗が真ならinvalid_argument]
// }
[[nodiscard]] TrapLeagueStats aggregate_trap_league_stats(std::span<const TrapMatchRecord> records);

// {
//   責務: [TrapMouseManifest: 公式トラップネズミの1個体を再現するための設定を保持する],
//   フィールド: [model_version: AI Pool 上の版を表す ASCII token] [weights・generation・tuning: 罠の評価・候補・自動調整の設定] [opponent: 相手応手分布の予測の設定] [orchestrator_config_hash・time_control_config_hash: 対局運用と持ち時間の設定 hash（sha256 形式）]
//   補足: [罠の設定の hash は trap_config_hash で作り、個体の search_config_hash に入れる]
// }
struct TrapMouseManifest {
    std::string model_version;
    TrapWeights weights;
    TrapGenerationConfig generation;
    TrapTuningConfig tuning;
    OpponentModelConfig opponent;
    std::string orchestrator_config_hash;
    std::string time_control_config_hash;
};

// {
//   責務: [trap_config_hash: 罠と相手予測の設定から再現可能な sha256 形式の hash を作る],
//   処理: [1: 設定の各値を固定の文字列へ変換する] [2: 正規化した設定 map の hash を計算する],
//   引数: [manifest: hash 対象の公式トラップネズミ設定],
//   戻り値: [sha256: 接頭辞つきの hash],
//   副作用: [なし],
//   エラー: [なし]
// }
[[nodiscard]] std::string trap_config_hash(const TrapMouseManifest& manifest);

// {
//   責務: [make_trap_mouse_participant: 公式トラップネズミの設定を AI Pool の競技個体へ変換する],
//   処理: [1: 設定から search_config_hash を作る] [2: family・層・種別を固定の値で入れる] [3: 個体 ID を再現可能に計算して入れる],
//   引数: [manifest: 公式トラップネズミの設定],
//   戻り値: [登録可能な競技個体],
//   副作用: [なし],
//   エラー: [model_version や hash が不正ならinvalid_argument]
// }
[[nodiscard]] best::Participant make_trap_mouse_participant(const TrapMouseManifest& manifest);

// {
//   責務: [register_trap_mouse: 公式トラップネズミを AI Pool（ParticipantRegistry）へ登録し、個体 ID を返す],
//   処理: [1: 競技個体を作る] [2: Registry へ登録する（不正・重複は Registry が拒否する）] [3: 個体 ID を返す],
//   引数: [registry: 登録先の AI Pool] [manifest: 公式トラップネズミの設定],
//   戻り値: [登録された個体 ID],
//   副作用: [registry へ個体を1件追加する],
//   エラー: [不正な設定や重複の登録は invalid_argument]
// }
best::ParticipantId register_trap_mouse(best::ParticipantRegistry& registry, const TrapMouseManifest& manifest);

} // namespace kadoka::trap_mouse
