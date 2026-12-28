#pragma once

// {
//   責務: [意思決定で使った値をその場で1行のJSON（SpecialtyTelemetry）にする],
//   依存: [kadoka_shogi_specialty（ObjectiveResult・Metric）]
// }

#include "kadoka/specialty/objective.hpp"

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace kadoka::specialty {

// {
//   責務: [TelemetryRecord: 1回の意思決定で1候補について保存する値を表す],
//   フィールド: [game_id: 対局ID] [ply: 手数] [participant_id: 参加者ID] [objective_id: 評価関数ID] [candidate: 候補手の文字列]
//              [specialty_score: 正規化スコア] [confidence: 信頼度] [metrics: 内訳] [selected: 採用されたか],
//   副作用: [なし],
//   エラー: [なし]
// }
struct TelemetryRecord {
    std::string game_id;
    std::uint32_t ply{0};
    std::string participant_id;
    std::string objective_id;
    std::string candidate;
    double specialty_score{0.0};
    double confidence{0.0};
    std::vector<Metric> metrics{};
    bool selected{false};
};

// {
//   責務: [json_quote: 文字列をJSONの文字列リテラル（前後の引用符つき）にエスケープする],
//   処理: [1: 引用符と反斜線を escape する] [2: 制御文字を escape する] [3: それ以外の文字はそのまま使う],
//   引数: [text: エスケープする文字列],
//   戻り値: [literal: JSONの文字列リテラル],
//   副作用: [なし],
//   エラー: [なし]
// }
std::string json_quote(std::string_view text);

// {
//   責務: [telemetry_json_line: 記録を schema_version 1 の1行JSON（改行なし）にする],
//   処理: [1: 評価結果の範囲を検査する] [2: 必須キーを固定順に並べる] [3: 文字列をエスケープする],
//   引数: [record: 保存する記録],
//   戻り値: [line: 1行のJSON文字列（末尾の改行は含まない）],
//   副作用: [なし],
//   エラー: [score・confidence・metrics が範囲外なら invalid_argument]
// }
std::string telemetry_json_line(const TelemetryRecord& record);

} // namespace kadoka::specialty
