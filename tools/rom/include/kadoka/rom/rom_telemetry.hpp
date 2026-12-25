#pragma once

// メタルスライムのロムの1手分の判断記録（telemetry）を JSON Lines（1行1手・schema rom_telemetry_v1）の形式で保存する。
// 依存: kadoka_shogi_rom（RomFeatures・ThreatMode）、標準ライブラリのみ

#include "kadoka/rom/rom_features.hpp"

#include <string>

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
    "features": "選んだ手の ROM 特徴量"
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
};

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
