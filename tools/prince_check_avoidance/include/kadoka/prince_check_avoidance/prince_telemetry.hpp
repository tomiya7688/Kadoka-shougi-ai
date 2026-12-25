#pragma once

/* { "責務": { "prince_telemetry": "王子様の1手分の王手診断（canonical な王手イベント・CheckabilityMap・P(Check≤H)・CheckAversion）を1行の JSON（schema prince_check_telemetry_v1）にする（#410）" }, "依存": [ "check_horizon", "prince_objective" ] } */

#include "kadoka/prince_check_avoidance/check_horizon.hpp"

#include <string>
#include <vector>

namespace kadoka::prince_check {

/* { "責務": { "kPrinceTelemetrySchema": "保存形式の版の名前（各行の schema に入る）" } } */
inline constexpr const char* kPrinceTelemetrySchema = "prince_check_telemetry_v1";

/* { "責務": { "PrinceTelemetryRecord": "1手分の王子様の診断記録を表す" }, "フィールド": { "sfen": "判断した局面の SFEN", "move_usi": "候補手の USI 表記", "base_cp": "候補手の基準評価（手番側視点のセンチポーン）", "check_aversion": "候補手の CheckAversion", "profile": "候補手の王手診断値（経路・確率・CheckabilityMap を含む）", "routes_after": "候補手の後の王手経路（分類付き）" }, "補足": [ "sfen と move_usi は JSON 文字列として引用符と円記号をエスケープする" ] } */
struct PrinceTelemetryRecord {
    std::string sfen{};
    std::string move_usi{};
    int base_cp{0};
    double check_aversion{0.0};
    CandidateCheckProfile profile{};
    std::vector<CheckRoute> routes_after{};
};

/* { "責務": { "telemetry_to_json_line": "診断記録を1行の JSON 文字列（改行なし）にする" }, "処理": [ "schema・局面・手・基準評価・CheckAversion を書く", "王手経路の分類ごとの数と、着地点ごとの非零の数を書く", "P(Check≤1)・P(Check≤3)・経路数・抑止数を書く" ], "引数": { "record": "診断記録" }, "戻り値": { "line": "1行の JSON 文字列" }, "副作用": {}, "エラー": {} } */
[[nodiscard]] std::string telemetry_to_json_line(const PrinceTelemetryRecord& record);

} // namespace kadoka::prince_check
