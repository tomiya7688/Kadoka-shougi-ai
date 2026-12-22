#pragma once

// {
//   責務: [トラップネズミ（#307）段階2の League 連携として、リーグ対局の罠の結果を TrapLeagueStats へ集計し、公式 AI の設定を共通 AI Pool（ParticipantRegistry）へ登録する],
//   依存: [kadoka_shogi_trap_mouse] [kadoka_shogi_best_manifest]
// }

#include "kadoka/best/participant_registry.hpp"
#include "kadoka/trap_mouse/opponent_model.hpp"
#include "kadoka/trap_mouse/trap_mouse.hpp"

#include <cstddef>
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
//   責務: [collect_trap_match_record: リーグ対局1局の罠の手の結果から、罠の集計の1件（TrapMatchRecord）を作る],
//   処理: [1: 実現評価の有限性を検証する] [2: 罠を採用していなければ採用なしの記録を返す] [3: 罠を採用した時は、候補の基礎評価の最大（同点は先）を baseline とし、実現評価から baseline の基礎評価を引いた利得を求める] [4: 利得が負なら罠の失敗とする],
//   引数: [candidates: 対局局面の罠の候補（手番側の視点へ揃え、窓と上限で絞った後の並び）] [decision: 罠の選択の結果（decision.index は candidates の添字）] [realized_value: 指した手を指した後の手番側から見た実現評価],
//   戻り値: [record: 罠の集計の1件（採用なしなら採用なし・失敗なし・利得0）],
//   副作用: [なし],
//   エラー: [実現評価が非有限、罠を採用した時に候補が空や添字が範囲外なら invalid_argument]
// }
[[nodiscard]] TrapMatchRecord collect_trap_match_record(std::span<const TrapCandidateInput> candidates,
                                                        const TrapDecision& decision, double realized_value);

// {
//   責務: [KifuReplyObservation: 棋譜から読んだ相手の応手1件（局面キーと指された応手の ID）を表す],
//   フィールド: [position_key: 応手を指す前の局面キー（OpponentModel の局面キーと同じ形式）] [reply_id: 相手が指した応手の ID]
// }
struct KifuReplyObservation {
    std::string position_key;
    std::string reply_id;
};

// {
//   責務: [ingest_kifu_observations: 棋譜から読んだ相手の応手の観測を OpponentModel へ投入する],
//   処理: [1: 複製した予測器へ全件を observe する] [2: 全件が通ったら元の予測器へ反映する（途中で拒否されたら元は変えない）],
//   引数: [model: 投入先の相手応手分布の予測器（成功時に更新される）] [observations: 棋譜から読んだ観測の列],
//   戻り値: [count: 投入した観測の件数],
//   副作用: [成功時に model へ観測が加わる],
//   エラー: [局面キー・応手 ID が不正なら invalid_argument（model は変わらない）]
// }
std::size_t ingest_kifu_observations(OpponentModel& model, std::span<const KifuReplyObservation> observations);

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
