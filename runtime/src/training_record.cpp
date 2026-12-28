#include "kadoka/runtime/training_record.hpp"

#include "runtime_json_value.hpp"

#include <algorithm>
#include <charconv>
#include <cstddef>
#include <cstdint>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

namespace kadoka::shogi::runtime {
namespace {

constexpr std::string_view kTrainingRecordSchema = "kadoka.training_record";

using JsonValue = internal_json::JsonValue;

/*
{
  "責務": "JSON 文字列リテラルとして value を out へ追記する（制御文字と改行を必ずエスケープする）",
  "引数": {
    "out": "追記先の文字列",
    "value": "追記する生の文字列"
  },
  "戻り値": "なし",
  "補足": "JSONL の行境界を守るため、改行を含む値も必ず \\n として出力する"
}
*/
void append_string(std::string& out, std::string_view value) {
    static constexpr char hex[] = "0123456789ABCDEF";
    out.push_back('"');
    for (const unsigned char ch : value) {
        switch (ch) {
        case '"':
            out += "\\\"";
            break;
        case '\\':
            out += "\\\\";
            break;
        case '\n':
            out += "\\n";
            break;
        case '\r':
            out += "\\r";
            break;
        case '\t':
            out += "\\t";
            break;
        default:
            if (ch < 0x20) {
                out += "\\u00";
                out.push_back(hex[ch >> 4U]);
                out.push_back(hex[ch & 0x0FU]);
            } else {
                out.push_back(static_cast<char>(ch));
            }
            break;
        }
    }
    out.push_back('"');
}

/*
{
  "責務": "値が JSON オブジェクトであることを確認して返す",
  "引数": {
    "value": "確認する値",
    "context": "エラー文に入れる名前"
  },
  "戻り値": {
    "value": "同じ JsonValue への参照"
  },
  "エラー": "オブジェクトでなければ std::invalid_argument",
  "補足": "なし"
}
*/
const JsonValue& require_object(const JsonValue& value, const char* context) {
    if (value.kind != JsonValue::Kind::Object) {
        throw std::invalid_argument(std::string(context) + " must be object");
    }
    return value;
}

/*
{
  "責務": "オブジェクトから必須キーの値を取り出す",
  "引数": {
    "object": "対象の JSON オブジェクト",
    "key": "キー名"
  },
  "戻り値": {
    "value": "キーに対応する値への参照"
  },
  "エラー": "キーが無ければ std::invalid_argument",
  "補足": "なし"
}
*/
const JsonValue& require_field(const JsonValue& object, std::string_view key) {
    require_object(object, "JSON object");
    const auto found = object.object.find(std::string(key));
    if (found == object.object.end()) {
        throw std::invalid_argument("missing JSON field: " + std::string(key));
    }
    return found->second;
}

/*
{
  "責務": "オブジェクトからキーの値を取り出す。無い場合と null の場合は nullptr を返す",
  "引数": {
    "object": "対象の JSON オブジェクト",
    "key": "キー名"
  },
  "戻り値": {
    "value": "値への参照。無い・null の場合は nullptr"
  },
  "エラー": "なし",
  "補足": "任意項目の読み取りに使う"
}
*/
const JsonValue* optional_field(const JsonValue& object, std::string_view key) {
    require_object(object, "JSON object");
    const auto found = object.object.find(std::string(key));
    if (found == object.object.end() || found->second.kind == JsonValue::Kind::Null) {
        return nullptr;
    }
    return &found->second;
}

/*
{
  "責務": "JSON 値を文字列として取り出す",
  "引数": {
    "value": "対象の値",
    "context": "エラー文に入れる名前"
  },
  "戻り値": {
    "text": "文字列の内容"
  },
  "エラー": "文字列でなければ std::invalid_argument",
  "補足": "なし"
}
*/
std::string require_string(const JsonValue& value, const char* context) {
    if (value.kind != JsonValue::Kind::String) {
        throw std::invalid_argument(std::string(context) + " must be string");
    }
    return value.text;
}

/*
{
  "責務": "JSON 値を非負整数として取り出す",
  "引数": {
    "value": "対象の値",
    "context": "エラー文に入れる名前"
  },
  "戻り値": {
    "number": "取り出した整数"
  },
  "エラー": "数値でない・負・小数・指数表記・64ビットの範囲超過は std::invalid_argument",
  "補足": "範囲超過を黙って丸めると、別の手数の BoardState を join するため拒否する"
}
*/
std::uint64_t require_uint64(const JsonValue& value, const char* context) {
    if (value.kind != JsonValue::Kind::Number || value.text.empty() || value.text.front() == '-' ||
        value.text.find_first_of(".eE") != std::string::npos) {
        throw std::invalid_argument(std::string(context) + " must be non-negative integer");
    }
    std::uint64_t number = 0;
    const char* const last = value.text.data() + value.text.size();
    const auto [end, error] = std::from_chars(value.text.data(), last, number);
    if (error != std::errc{} || end != last) {
        throw std::invalid_argument(std::string(context) + " must be non-negative integer");
    }
    return number;
}

/*
{
  "責務": "game_id が canonical ULID であることを確認する",
  "引数": {
    "game_id": "確認する対局 ID"
  },
  "戻り値": "なし",
  "エラー": "不正なら std::invalid_argument",
  "補足": "BoardState / GameAux と同じ規則"
}
*/
void validate_game_id(std::string_view game_id) {
    if (!is_valid_ulid(game_id)) {
        throw std::invalid_argument("game_id must be a canonical ULID");
    }
}

/*
{
  "責務": "参加者の識別子と層が空でないことを確認する",
  "引数": {
    "participant": "確認する参加者",
    "context": "エラー文に入れる名前"
  },
  "戻り値": "なし",
  "エラー": "participant または layer が空なら std::invalid_argument",
  "補足": "なし"
}
*/
void validate_participant(const TrainingParticipant& participant, const char* context) {
    if (participant.participant.empty() || participant.layer.empty()) {
        throw std::invalid_argument(std::string(context) + " requires participant and layer");
    }
}

/*
{
  "責務": "参加者を JSON オブジェクトとして追記する",
  "引数": {
    "out": "追記先の文字列",
    "participant": "追記する参加者"
  },
  "戻り値": "なし",
  "エラー": "なし",
  "補足": "出力は {\"participant\":...,\"layer\":...}"
}
*/
void append_participant(std::string& out, const TrainingParticipant& participant) {
    out += "{\"participant\":";
    append_string(out, participant.participant);
    out += ",\"layer\":";
    append_string(out, participant.layer);
    out += '}';
}

/*
{
  "責務": "行動を JSON オブジェクトとして追記する（PlayerAction の wire 形式と同じ）",
  "引数": {
    "out": "追記先の文字列",
    "action": "追記する行動"
  },
  "戻り値": "なし",
  "エラー": "move 行動に move が無い場合は std::invalid_argument",
  "補足": "出力は {\"type\":\"move\",\"move\":\"7g7f\"} または {\"type\":\"resign\"}"
}
*/
void append_action(std::string& out, const PlayerAction& action) {
    out += "{\"type\":";
    if (action.type == PlayerActionType::Resign) {
        append_string(out, "resign");
        out += '}';
        return;
    }
    if (!action.move.has_value()) {
        throw std::invalid_argument("move action is missing move");
    }
    append_string(out, "move");
    out += ",\"move\":";
    append_string(out, move_to_usi(*action.move));
    out += '}';
}

/*
{
  "責務": "JSON オブジェクトから行動を復元する",
  "引数": {
    "value": "行動を表す JSON オブジェクト"
  },
  "戻り値": {
    "action": "復元した行動"
  },
  "エラー": "type が move / resign 以外、または形式不正なら std::invalid_argument",
  "補足": "なし"
}
*/
PlayerAction parse_action(const JsonValue& value) {
    require_object(value, "action");
    const std::string type = require_string(require_field(value, "type"), "action.type");
    if (type == "resign") {
        return PlayerAction::resign_action();
    }
    if (type == "move") {
        return PlayerAction::move_action(move_from_usi(require_string(require_field(value, "move"), "action.move")));
    }
    throw std::invalid_argument("unsupported action type");
}

/*
{
  "責務": "JSON オブジェクトから参加者を復元する",
  "引数": {
    "value": "参加者を表す JSON オブジェクト",
    "context": "エラー文に入れる名前"
  },
  "戻り値": {
    "participant": "復元した参加者"
  },
  "エラー": "形式不正、または空の値があれば std::invalid_argument",
  "補足": "未知のキーは無視する"
}
*/
TrainingParticipant parse_participant(const JsonValue& value, const char* context) {
    require_object(value, context);
    TrainingParticipant participant;
    participant.participant = require_string(require_field(value, "participant"), context);
    participant.layer = require_string(require_field(value, "layer"), context);
    validate_participant(participant, context);
    return participant;
}

/*
{
  "責務": "JSON 1行を解析し、schema 名と版番号を確認してから TrainingRecord を復元する",
  "引数": {
    "json": "1行の JSON 文字列"
  },
  "戻り値": {
    "record": "復元した TrainingRecord"
  },
  "エラー": "schema 名や版番号の不一致、必須キーの欠落は std::invalid_argument",
  "補足": "版番号は schema_version と一致する 1 のみ受け付ける"
}
*/
TrainingRecord parse_record(std::string_view json) {
    const JsonValue root = internal_json::parse_json_value(json);
    require_object(root, "TrainingRecord");

    if (require_string(require_field(root, "schema"), "schema") != kTrainingRecordSchema) {
        throw std::invalid_argument("TrainingRecord schema name mismatch");
    }
    if (require_uint64(require_field(root, "version"), "version") != kTrainingRecordSchemaVersion) {
        throw std::invalid_argument("TrainingRecord schema version mismatch");
    }

    TrainingRecord record;
    record.game_id = require_string(require_field(root, "game_id"), "game_id");
    validate_game_id(record.game_id);
    record.ply = require_uint64(require_field(root, "ply"), "ply");
    record.source = parse_participant(require_field(root, "source"), "source");

    if (const JsonValue* opponent = optional_field(root, "opponent")) {
        record.opponent = parse_participant(*opponent, "opponent");
    }
    if (const JsonValue* observed = optional_field(root, "observed_action")) {
        record.observed_action = parse_action(*observed);
    }

    if (const JsonValue* target = optional_field(root, "training_target")) {
        if (const JsonValue* action = optional_field(*target, "action")) {
            record.training_target.action = parse_action(*action);
        }
    }

    if (const JsonValue* provenance = optional_field(root, "provenance")) {
        if (const JsonValue* model_id = optional_field(*provenance, "model_id")) {
            record.provenance.model_id = require_string(*model_id, "model_id");
        }
        if (const JsonValue* checkpoint_hash = optional_field(*provenance, "checkpoint_hash")) {
            record.provenance.checkpoint_hash = require_string(*checkpoint_hash, "checkpoint_hash");
        }
        if (const JsonValue* config_hash = optional_field(*provenance, "config_hash")) {
            record.provenance.config_hash = require_string(*config_hash, "config_hash");
        }
    }
    return record;
}

/*
{
  "責務": "任意の文字列項目を、値があれば文字列、無ければ null として追記する",
  "引数": {
    "out": "追記先の文字列",
    "value": "追記する任意の文字列"
  },
  "戻り値": "なし",
  "エラー": "なし",
  "補足": "なし"
}
*/
void append_optional_string(std::string& out, const std::optional<std::string>& value) {
    if (value.has_value()) {
        append_string(out, *value);
    } else {
        out += "null";
    }
}

} // namespace

std::string serialize_training_record(const TrainingRecord& record) {
    if (record.schema_version != kTrainingRecordSchemaVersion) {
        throw std::invalid_argument("TrainingRecord schema version mismatch");
    }
    validate_game_id(record.game_id);
    validate_participant(record.source, "source");
    if (record.opponent.has_value()) {
        validate_participant(*record.opponent, "opponent");
    }

    std::string out = "{\"schema\":\"kadoka.training_record\",\"version\":1,\"game_id\":";
    append_string(out, record.game_id);
    out += ",\"ply\":";
    out += std::to_string(record.ply);
    out += ",\"source\":";
    append_participant(out, record.source);
    out += ",\"opponent\":";
    if (record.opponent.has_value()) {
        append_participant(out, *record.opponent);
    } else {
        out += "null";
    }
    out += ",\"observed_action\":";
    if (record.observed_action.has_value()) {
        append_action(out, *record.observed_action);
    } else {
        out += "null";
    }
    out += ",\"training_target\":{\"action\":";
    if (record.training_target.action.has_value()) {
        append_action(out, *record.training_target.action);
    } else {
        out += "null";
    }
    out += "},\"provenance\":{\"model_id\":";
    append_optional_string(out, record.provenance.model_id);
    out += ",\"checkpoint_hash\":";
    append_optional_string(out, record.provenance.checkpoint_hash);
    out += ",\"config_hash\":";
    append_optional_string(out, record.provenance.config_hash);
    out += "}}";
    return out;
}

TrainingRecord deserialize_training_record(std::string_view json) {
    return parse_record(json);
}

std::string serialize_training_record_jsonl(std::span<const TrainingRecord> records) {
    std::string out;
    for (const TrainingRecord& record : records) {
        out += serialize_training_record(record);
        out.push_back('\n');
    }
    return out;
}

std::vector<TrainingRecord> deserialize_training_record_jsonl(std::string_view jsonl) {
    std::vector<TrainingRecord> records;
    std::size_t start = 0;
    while (start <= jsonl.size()) {
        const std::size_t newline = jsonl.find('\n', start);
        const std::size_t end = newline == std::string_view::npos ? jsonl.size() : newline;
        std::string_view line = jsonl.substr(start, end - start);
        if (!line.empty() && line.back() == '\r') {
            line.remove_suffix(1);
        }
        const bool only_ws = std::all_of(line.begin(), line.end(), [](char ch) { return ch == ' ' || ch == '\t'; });
        if (!only_ws) {
            records.push_back(parse_record(line));
        }
        if (newline == std::string_view::npos) {
            break;
        }
        start = newline + 1;
    }
    return records;
}

std::optional<BoardStateRecord> join_board_state(const TrainingRecord& record,
                                                 std::span<const BoardStateRecord> boards) {
    for (const BoardStateRecord& board : boards) {
        if (board.game_id == record.game_id && board.ply == record.ply) {
            return board;
        }
    }
    return std::nullopt;
}

std::vector<GameAuxRecord> find_game_aux_events(const TrainingRecord& record, std::span<const GameAuxRecord> events) {
    std::vector<GameAuxRecord> matched;
    for (const GameAuxRecord& event : events) {
        if (event.game_id == record.game_id && event.ply == record.ply) {
            matched.push_back(event);
        }
    }
    return matched;
}

} // namespace kadoka::shogi::runtime
