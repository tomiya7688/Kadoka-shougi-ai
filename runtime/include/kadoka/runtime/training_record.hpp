#pragma once

#include "kadoka/runtime/game_history.hpp"
#include "kadoka/runtime/player_api.hpp"

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace kadoka::shogi::runtime {

/*
{
  "責務": "TrainingRecord schema v1 の版番号を定義する",
  "補足": "Core 原本（BoardState / GameAux）の版とは独立している"
}
*/
inline constexpr std::uint32_t kTrainingRecordSchemaVersion = 1;

/*
{
  "責務": "学習・評価で使う参加者（source / opponent）の情報を保持する",
  "フィールド": {
    "participant": "参加者の識別子（空文字は不可）",
    "layer": "由来の層（例: self_play / league / external）。空文字は不可"
  },
  "補足": "盤面や対局の正本は BoardState / GameAux 側にあり、ここには学習固有の属性だけを置く"
}
*/
struct TrainingParticipant {
    std::string participant{};
    std::string layer{};
};

/*
{
  "責務": "学習の教師情報（training target）を保持する。observed move とは分けて扱う",
  "フィールド": {
    "action": "教師として使う行動。未設定は教師なし（null）"
  },
  "補足": "AI評価値、policy、value、Q などは v1 では持たず、必要になった時に版を上げて追加する"
}
*/
struct TrainingTarget {
    std::optional<PlayerAction> action{};
};

/*
{
  "責務": "学習・評価で使う provenance（モデル・チェックポイント・設定の識別子）を保持する",
  "フィールド": {
    "model_id": "モデル識別子（未設定は null）",
    "checkpoint_hash": "チェックポイントのハッシュ（未設定は null）",
    "config_hash": "設定のハッシュ（未設定は null）"
  },
  "補足": "未設定の項目は null として出力し、読み込み時は null を未設定として扱う"
}
*/
struct TrainingProvenance {
    std::optional<std::string> model_id{};
    std::optional<std::string> checkpoint_hash{};
    std::optional<std::string> config_hash{};
};

/*
{
  "責務": "BoardState / GameAux を game_id と ply で参照する学習レコード（schema v1）を表す",
  "フィールド": {
    "schema_version": "常に kTrainingRecordSchemaVersion",
    "game_id": "参照先の対局 ID（canonical ULID）",
    "ply": "参照先の手数（BoardState の ply と一致する）",
    "source": "学習対象の参加者",
    "opponent": "相手の参加者（任意。未設定は null）",
    "observed_action": "実際に観測された行動（任意。未設定は null）",
    "training_target": "学習の教師情報（observed_action とは別）",
    "provenance": "モデル・チェックポイント・設定の識別子"
  },
  "補足": "盤面と補助情報は複製せず、必要時に join_board_state / find_game_aux_events で参照する"
}
*/
struct TrainingRecord {
    std::uint32_t schema_version{kTrainingRecordSchemaVersion};
    std::string game_id{};
    std::uint64_t ply{0};
    TrainingParticipant source{};
    std::optional<TrainingParticipant> opponent{};
    std::optional<PlayerAction> observed_action{};
    TrainingTarget training_target{};
    TrainingProvenance provenance{};
};

/*
{
  "責務": "TrainingRecord を1行の JSON（schema 'kadoka.training_record'）へ直列化する",
  "引数": {
    "record": "直列化する TrainingRecord"
  },
  "戻り値": {
    "json": "改行を含まない JSON 文字列"
  },
  "エラー": "game_id が不正、participant や layer が空、schema_version が 1 以外の場合は std::invalid_argument",
  "補足": "出力キーは辞書順ではなく固定順。JSON 文字列中の改行は必ずエスケープされるため JSONL の行境界を壊さない"
}
*/
[[nodiscard]] std::string serialize_training_record(const TrainingRecord& record);

/*
{
  "責務": "1行の JSON から TrainingRecord を復元する",
  "引数": {
    "json": "serialize_training_record の出力"
  },
  "戻り値": {
    "record": "復元した TrainingRecord"
  },
  "エラー": "必須キーの欠落、型違い、schema 名の不一致、schema_version が 1 以外、不正な game_id は std::invalid_argument",
  "補足": "未知のキーは無視する（前方互換）"
}
*/
[[nodiscard]] TrainingRecord deserialize_training_record(std::string_view json);

/*
{
  "責務": "TrainingRecord の列を JSONL（1レコード1行）へ直列化する",
  "引数": {
    "records": "直列化する TrainingRecord の列"
  },
  "戻り値": {
    "jsonl": "各レコードの後ろに改行を付けた文字列"
  },
  "エラー": "各レコードのエラーは serialize_training_record に従う",
  "補足": "1行ずつ読めるため、ストリーミングの境界として使える"
}
*/
[[nodiscard]] std::string serialize_training_record_jsonl(std::span<const TrainingRecord> records);

/*
{
  "責務": "JSONL から TrainingRecord の列を復元する。空行は読み飛ばす",
  "引数": {
    "jsonl": "serialize_training_record_jsonl の出力"
  },
  "戻り値": {
    "records": "復元した TrainingRecord の列（入力順）"
  },
  "エラー": "行ごとのエラーは deserialize_training_record に従う",
  "補足": "CRLF の改行も受け付ける"
}
*/
[[nodiscard]] std::vector<TrainingRecord> deserialize_training_record_jsonl(std::string_view jsonl);

/*
{
  "責務": "TrainingRecord の game_id と ply に一致する BoardState を join して返す（reader hook）",
  "引数": {
    "record": "参照元の TrainingRecord",
    "boards": "BoardState JSONL から読んだ記録の列"
  },
  "戻り値": {
    "board": "一致した BoardState。見つからない場合は std::nullopt"
  },
  "補足": "同じ game_id と ply が複数ある場合は最初の一致を返す。盤面は複製せず値として返す"
}
*/
[[nodiscard]] std::optional<BoardStateRecord> join_board_state(const TrainingRecord& record,
                                                               std::span<const BoardStateRecord> boards);

/*
{
  "責務": "TrainingRecord の game_id と ply に一致する GameAux 事象を、入力順のまま全て返す",
  "引数": {
    "record": "参照元の TrainingRecord",
    "events": "GameAux JSONL から読んだ事象の列"
  },
  "戻り値": {
    "events": "一致した事象の列。一致が無い場合は空"
  },
  "補足": "同一手数の Action と Terminal の両方を含みうる"
}
*/
[[nodiscard]] std::vector<GameAuxRecord> find_game_aux_events(const TrainingRecord& record,
                                                              std::span<const GameAuxRecord> events);

} // namespace kadoka::shogi::runtime
