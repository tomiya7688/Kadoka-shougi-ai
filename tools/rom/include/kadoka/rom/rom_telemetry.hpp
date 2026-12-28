#pragma once

// メタルスライムのロムの1手分の判断記録（telemetry）を JSON Lines（1行1手・schema rom_telemetry_v1）の形式で保存する。
// 依存: kadoka_shogi_rom（RomFeatures・ThreatMode）、標準ライブラリのみ

#include "kadoka/rom/rom_features.hpp"

#include <span>
#include <string>
#include <vector>

namespace kadoka::rom {

// 保存形式の版の名前（1行目の schema に入る）
inline constexpr const char* kRomTelemetrySchema = "rom_telemetry_v1";

/*
{
  "責務": { "RomTelemetryRecord": "1手分の ROM の判断記録（局面・選んだ手・基準評価・ROM スコア・特徴量）を表す" },
  "フィールド": {
    "sfen": "判断した局面の SFEN",
    "move_usi": "選んだ指し手の USI 表記",
    "base_cp": "選んだ手の基準評価（手番側視点のセンチポーン）",
    "rom_score": "選んだ手の ROM スコア",
    "features": "選んだ手の ROM 特徴量",
    "failure_tags": "失敗の型の名前（turn_failure_tags・history_failure_tags の結果を入れる）"
  },
  "副作用": {},
  "エラー": {}
}
*/
struct RomTelemetryRecord {
    std::string sfen;
    std::string move_usi;
    int base_cp{0};
    double rom_score{0.0};
    RomFeatures features{};
    std::vector<std::string> failure_tags{};
};

/*
{
  "責務": {
    "turn_failure_tags": "1手の特徴量から失敗の型（corner_trap・false_distance・chase_subsidy・missed_safe_hit）を判定する"
  },
  "処理": [
    "行き止まり危険が 1 なら corner_trap",
    "接触を減らしたのに反撃が残るなら false_distance",
    "捕獲なしで接触を減らし、追撃費用が 0.5 未満なら chase_subsidy",
    "SafeHit があるのに選ばなければ missed_safe_hit"
  ],
  "引数": {
    "features": "選んだ手の特徴量",
    "safe_hit_available": "同じ手番に SafeHit の候補があったか"
  },
  "戻り値": {
    "tags": "失敗の型の名前（該当が無ければ空）"
  },
  "副作用": {},
  "エラー": {},
  "補足": [
    "境界値は仮の値（#395 の実測で決める）"
  ]
}
*/
[[nodiscard]] std::vector<std::string> turn_failure_tags(const RomFeatures& features, bool safe_hit_available);

/*
{
  "責務": {
    "history_failure_tags": "同じ対局の直近の判断記録から、手をまたぐ失敗の型（coward_loop・material_bleeding）を判定する"
  },
  "処理": [
    "末尾の4件がすべて捕獲なしの退避（evade・slip・break_contact）なら coward_loop",
    "末尾の3件がすべて一方的利益が負なら material_bleeding"
  ],
  "引数": {
    "records": "ロムの手番の判断記録（古い順）"
  },
  "戻り値": {
    "tags": "失敗の型の名前（件数が足りなければ空）"
  },
  "副作用": {},
  "エラー": {},
  "補足": [
    "件数の 4 と 3 は仮の値（#395 の実測で決める）"
  ]
}
*/
[[nodiscard]] std::vector<std::string> history_failure_tags(std::span<const RomTelemetryRecord> records);

/*
{
  "責務": { "telemetry_to_json_line": "判断記録を1行の JSON 文字列（改行なし）にする" },
  "処理": [
    "schema・局面・指し手・基準評価・ROM スコアを並べる",
    "特徴量を名前付きの JSON オブジェクトにする",
    "文字列を JSON の規則どおりに escape する"
  ],
  "引数": { "record": "保存する判断記録" },
  "戻り値": { "line": "1行の JSON 文字列（末尾に改行を含まない）" },
  "副作用": {},
  "エラー": { "invalid_argument": "ROM スコアまたは特徴量の数値が有限でない" }
}
*/
[[nodiscard]] std::string telemetry_to_json_line(const RomTelemetryRecord& record);

/*
{
  "責務": { "append_telemetry_line": "判断記録を1行としてファイルの末尾に追記する" },
  "処理": [
    "判断記録を1行の JSON にする",
    "追記モードでファイルを開き、行と改行を書く"
  ],
  "引数": {
    "path": "追記先のファイルのパス",
    "record": "保存する判断記録"
  },
  "戻り値": {},
  "副作用": { "path": "ファイルの末尾に1行追記する（無ければ作る）" },
  "エラー": {
    "invalid_argument": "ROM スコアまたは特徴量の数値が有限でない",
    "runtime_error": "ファイルを開けない、または書けない"
  }
}
*/
void append_telemetry_line(const std::string& path, const RomTelemetryRecord& record);

} // namespace kadoka::rom
