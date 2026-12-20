#include "kadoka/training_record/training_record.hpp"

#include "kadoka/json/json_document.hpp"

#include <array>
#include <charconv>
#include <cmath>
#include <cstdint>
#include <istream>
#include <ostream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

namespace kadoka::training_record {
namespace {

namespace json = kadoka::shogi::json;
namespace runtime = kadoka::shogi::runtime;

// schema 名。読込時にこの値と一致しない record を拒否する。
constexpr std::string_view kSchemaName{"kadoka.training_record"};

// {
//   責務: [json_escape: 文字列をJSONの文字列リテラルの中身へ変換する],
//   引数: [value: 変換する文字列],
//   戻り値: [string: エスケープ済みの文字列（前後の引用符は含まない）]
// }
std::string json_escape(std::string_view value) {
    std::string out;
    out.reserve(value.size());
    for (const char c : value) {
        switch (c) {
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
            // 制御文字は \u00XX で書く（JSON の要件）
            if (static_cast<unsigned char>(c) < 0x20) {
                constexpr char kHex[] = "0123456789abcdef";
                out += "\\u00";
                out += kHex[(static_cast<unsigned char>(c) >> 4) & 0xF];
                out += kHex[static_cast<unsigned char>(c) & 0xF];
            } else {
                out += c;
            }
            break;
        }
    }
    return out;
}

// {
//   責務: [has_control_character: 文字列に制御文字（0x00-0x1F・0x7F）が含まれるかを判定する],
//   引数: [value: 判定する文字列],
//   戻り値: [bool: 制御文字があれば真]
// }
bool has_control_character(std::string_view value) {
    for (const char c : value) {
        const auto byte = static_cast<unsigned char>(c);
        if (byte < 0x20 || byte == 0x7F) {
            return true;
        }
    }
    return false;
}

// {
//   責務: [require_identifier: 空でなく制御文字を含まない識別子文字列を確認する],
//   引数: [value: 確認する文字列] [name: エラー表示用の項目名],
//   戻り値: [],
//   エラー: [不正なら std::invalid_argument]
// }
void require_identifier(std::string_view value, std::string_view name) {
    if (value.empty()) {
        throw std::invalid_argument(std::string(name) + " は空にできません");
    }
    if (has_control_character(value)) {
        throw std::invalid_argument(std::string(name) + " に制御文字は使えません");
    }
}

// {
//   責務: [is_canonical_usi: 着手文字列が正規の USI 表記か判定する],
//   引数: [usi: 判定する着手文字列],
//   戻り値: [bool: 解析して同じ文字列に戻せれば真]
// }
bool is_canonical_usi(std::string_view usi) {
    try {
        return runtime::move_to_usi(runtime::move_from_usi(usi)) == usi;
    } catch (const std::exception&) {
        return false;
    }
}

// {
//   責務: [layer_name: 層を wire 上の名前へ変換する],
//   引数: [layer: 変換する層],
//   戻り値: [string_view: wire 上の名前]
// }
std::string_view layer_name(TrainingLayer layer) {
    switch (layer) {
    case TrainingLayer::SelfPlay:
        return "self_play";
    case TrainingLayer::League:
        return "league";
    case TrainingLayer::ExternalGame:
        return "external_game";
    }
    throw std::invalid_argument("未知の layer です");
}

// {
//   責務: [parse_layer: wire 上の名前を層へ変換する],
//   引数: [value: wire 上の名前],
//   戻り値: [TrainingLayer: 対応する層],
//   エラー: [未知の名前なら std::invalid_argument]
// }
TrainingLayer parse_layer(std::string_view value) {
    if (value == "self_play") {
        return TrainingLayer::SelfPlay;
    }
    if (value == "league") {
        return TrainingLayer::League;
    }
    if (value == "external_game") {
        return TrainingLayer::ExternalGame;
    }
    throw std::invalid_argument("未知の layer です: " + std::string(value));
}

// {
//   責務: [append_participant: 参加者を JSON オブジェクトとして out へ追記する],
//   引数: [out: 追記先の文字列] [participant: 書く参加者],
//   戻り値: [],
//   副作用: [out を変更する]
// }
void append_participant(std::string& out, const TrainingParticipant& participant) {
    out += "{\"participant_id\":\"";
    out += json_escape(participant.participant_id);
    out += "\",\"layer\":\"";
    out += layer_name(participant.layer);
    out += "\"}";
}

// {
//   責務: [append_number: 有限な double を最短の往復可能な表記で out へ追記する],
//   引数: [out: 追記先の文字列] [value: 書く数値（有限）],
//   戻り値: [],
//   副作用: [out を変更する]
// }
void append_number(std::string& out, double value) {
    std::array<char, 64> buffer{};
    const auto result = std::to_chars(buffer.data(), buffer.data() + buffer.size(), value);
    out.append(buffer.data(), result.ptr);
}

// {
//   責務: [parse_node: JSON 1行を木構造へ解析し、上限を超える入力を拒否する],
//   引数: [input: 解析する文字列],
//   戻り値: [Node: 解析した木],
//   エラー: [構文不正または上限超過なら std::invalid_argument]
// }
json::Node parse_node(std::string_view input) {
    json::ParseOptions options{};
    options.max_input_bytes = kMaxTrainingRecordLineBytes;
    try {
        return json::parse(input, options);
    } catch (const std::exception& error) {
        throw std::invalid_argument(std::string("JSON の構文が不正です: ") + error.what());
    }
}

// {
//   責務: [require_object: 木のノードが JSON オブジェクトであることを確認する],
//   引数: [node: 確認するノード] [name: エラー表示用の項目名],
//   戻り値: [const Node&: 同じノード],
//   エラー: [オブジェクトでなければ std::invalid_argument]
// }
const json::Node& require_object(const json::Node& node, std::string_view name) {
    if (node.kind != json::Kind::Object) {
        throw std::invalid_argument(std::string(name) + " はオブジェクトである必要があります");
    }
    return node;
}

// {
//   責務: [require_member: オブジェクトから必須の項目を取り出す],
//   引数: [object: 検索元のオブジェクト] [key: 項目名],
//   戻り値: [const Node&: 項目の値（null の場合も含む）],
//   エラー: [項目が無ければ std::invalid_argument]
// }
const json::Node& require_member(const json::Node& object, std::string_view key) {
    const json::Node* member = object.find(key);
    if (member == nullptr) {
        throw std::invalid_argument("必須項目がありません: " + std::string(key));
    }
    return *member;
}

// {
//   責務: [require_string_member: 必須の文字列項目を取り出す],
//   引数: [object: 検索元のオブジェクト] [key: 項目名],
//   戻り値: [string: 復号済みの文字列],
//   エラー: [文字列でなければ std::invalid_argument]
// }
std::string require_string_member(const json::Node& object, std::string_view key) {
    const json::Node& member = require_member(object, key);
    if (member.kind != json::Kind::String) {
        throw std::invalid_argument("文字列であるべき項目です: " + std::string(key));
    }
    return member.text;
}

// {
//   責務: [require_uint_member: 必須の非負整数項目を取り出す],
//   引数: [object: 検索元のオブジェクト] [key: 項目名],
//   戻り値: [uint64_t: 取り出した整数],
//   エラー: [整数の表記でない、または範囲外なら std::invalid_argument]
// }
std::uint64_t require_uint_member(const json::Node& object, std::string_view key) {
    const json::Node& member = require_member(object, key);
    if (member.kind != json::Kind::Number || member.text.empty() ||
        member.text.find_first_not_of("0123456789") != std::string::npos) {
        throw std::invalid_argument("非負整数であるべき項目です: " + std::string(key));
    }
    std::uint64_t value = 0;
    const char* first = member.text.data();
    const char* last = first + member.text.size();
    const auto [ptr, ec] = std::from_chars(first, last, value);
    if (ec != std::errc{} || ptr != last) {
        throw std::invalid_argument("整数が範囲外です: " + std::string(key));
    }
    return value;
}

// {
//   責務: [parse_participant: 参加者オブジェクトを TrainingParticipant へ復元する],
//   引数: [node: 参加者の JSON オブジェクト],
//   戻り値: [TrainingParticipant: 復元した参加者],
//   エラー: [項目の欠落・型不一致・不正な値なら std::invalid_argument]
// }
TrainingParticipant parse_participant(const json::Node& node) {
    const json::Node& object = require_object(node, "参加者");
    TrainingParticipant participant{};
    participant.participant_id = require_string_member(object, "participant_id");
    participant.layer = parse_layer(require_string_member(object, "layer"));
    return participant;
}

// {
//   責務: [parse_number_member: 必須で null 可の数値項目を取り出す],
//   引数: [object: 検索元のオブジェクト] [key: 項目名],
//   戻り値: [optional<double>: 数値。null なら std::nullopt],
//   エラー: [数値でも null でもなければ、または有限でなければ std::invalid_argument]
// }
std::optional<double> parse_number_member(const json::Node& object, std::string_view key) {
    const json::Node& member = require_member(object, key);
    if (member.kind == json::Kind::Null) {
        return std::nullopt;
    }
    if (member.kind != json::Kind::Number) {
        throw std::invalid_argument("数値または null であるべき項目です: " + std::string(key));
    }
    double value = 0.0;
    const char* first = member.text.data();
    const char* last = first + member.text.size();
    const auto [ptr, ec] = std::from_chars(first, last, value);
    if (ec != std::errc{} || ptr != last || !std::isfinite(value)) {
        throw std::invalid_argument("有限な数値であるべき項目です: " + std::string(key));
    }
    return value;
}

// {
//   責務: [parse_string_or_null_member: 必須で null 可の文字列項目を取り出す],
//   引数: [object: 検索元のオブジェクト] [key: 項目名],
//   戻り値: [optional<string>: 文字列。null なら std::nullopt],
//   エラー: [文字列でも null でもなければ std::invalid_argument]
// }
std::optional<std::string> parse_string_or_null_member(const json::Node& object, std::string_view key) {
    const json::Node& member = require_member(object, key);
    if (member.kind == json::Kind::Null) {
        return std::nullopt;
    }
    if (member.kind != json::Kind::String) {
        throw std::invalid_argument("文字列または null であるべき項目です: " + std::string(key));
    }
    return member.text;
}

// {
//   責務: [read_bounded_line: 入力から1行を上限つきで読む。全体を一度に読み込まない],
//   引数: [input: 読み込む入力ストリーム] [line: 読んだ行の格納先（改行は含まない）],
//   戻り値: [bool: 行を読めれば真。入力の終端に達して何も読めなければ偽],
//   エラー: [行が kMaxTrainingRecordLineBytes を超えたら std::invalid_argument],
//   副作用: [input の読み位置を進める]
// }
bool read_bounded_line(std::istream& input, std::string& line) {
    line.clear();
    bool read_any = false;
    while (true) {
        const int next = input.get();
        if (next == std::char_traits<char>::eof()) {
            return read_any;
        }
        read_any = true;
        if (next == '\n') {
            if (!line.empty() && line.back() == '\r') {
                line.pop_back();
            }
            return true;
        }
        if (line.size() >= kMaxTrainingRecordLineBytes) {
            throw std::invalid_argument("TrainingRecord の1行が上限を超えています");
        }
        line.push_back(static_cast<char>(next));
    }
}

} // namespace

// {
//   責務: [validate_training_record: record の必須項目と値の形式を検査する],
//   引数: [record: 検査する TrainingRecord],
//   戻り値: [],
//   エラー: [不正なら std::invalid_argument],
//   副作用: [なし]
// }
void validate_training_record(const TrainingRecord& record) {
    if (!runtime::is_valid_ulid(record.game_id)) {
        throw std::invalid_argument("game_id は正規の ULID である必要があります");
    }
    require_identifier(record.source.participant_id, "source.participant_id");
    require_identifier(record.opponent.participant_id, "opponent.participant_id");
    if (!is_canonical_usi(record.observed_move_usi)) {
        throw std::invalid_argument("observed_move_usi は正規の USI 着手である必要があります");
    }
    if (record.training_target.move_usi.has_value() && !is_canonical_usi(*record.training_target.move_usi)) {
        throw std::invalid_argument("training_target.move_usi は正規の USI 着手である必要があります");
    }
    if (record.training_target.value.has_value() && !std::isfinite(*record.training_target.value)) {
        throw std::invalid_argument("training_target.value は有限な数値である必要があります");
    }
    require_identifier(record.model.model_hash, "model.model_hash");
    require_identifier(record.model.checkpoint_hash, "model.checkpoint_hash");
    require_identifier(record.model.config_hash, "model.config_hash");
}

// {
//   責務: [serialize_training_record: record を検証したうえで JSON 1行へ変換する],
//   引数: [record: 変換する TrainingRecord],
//   戻り値: [string: 改行を含まない JSON 文字列],
//   エラー: [検証に失敗したら std::invalid_argument],
//   副作用: [なし]
// }
std::string serialize_training_record(const TrainingRecord& record) {
    validate_training_record(record);

    std::string out;
    out += "{\"schema\":\"";
    out += kSchemaName;
    out += "\",\"version\":";
    out += std::to_string(kTrainingRecordSchemaVersion);
    out += ",\"game_id\":\"";
    out += json_escape(record.game_id);
    out += "\",\"ply\":";
    out += std::to_string(record.ply);
    out += ",\"source\":";
    append_participant(out, record.source);
    out += ",\"opponent\":";
    append_participant(out, record.opponent);
    out += ",\"observed_move_usi\":\"";
    out += json_escape(record.observed_move_usi);
    out += "\",\"training_target\":{\"move_usi\":";
    if (record.training_target.move_usi.has_value()) {
        out += "\"" + json_escape(*record.training_target.move_usi) + "\"";
    } else {
        out += "null";
    }
    out += ",\"value\":";
    if (record.training_target.value.has_value()) {
        append_number(out, *record.training_target.value);
    } else {
        out += "null";
    }
    out += "},\"model\":{\"model_hash\":\"";
    out += json_escape(record.model.model_hash);
    out += "\",\"checkpoint_hash\":\"";
    out += json_escape(record.model.checkpoint_hash);
    out += "\",\"config_hash\":\"";
    out += json_escape(record.model.config_hash);
    out += "\"}}";
    return out;
}

// {
//   責務: [deserialize_training_record: JSON 1行を TrainingRecord へ復元し検証する],
//   引数: [json: 1 record の JSON 文字列],
//   戻り値: [TrainingRecord: 復元した record],
//   エラー: [構文不正、schema・version の不一致、項目の欠落・型不一致、値の検証失敗なら std::invalid_argument],
//   副作用: [なし]
// }
TrainingRecord deserialize_training_record(std::string_view json_text) {
    const json::Node root = parse_node(json_text);
    const json::Node& object = require_object(root, "TrainingRecord");

    if (require_string_member(object, "schema") != kSchemaName) {
        throw std::invalid_argument("schema が kadoka.training_record ではありません");
    }
    if (require_uint_member(object, "version") != kTrainingRecordSchemaVersion) {
        throw std::invalid_argument("未対応の version です");
    }

    TrainingRecord record{};
    record.game_id = require_string_member(object, "game_id");
    record.ply = require_uint_member(object, "ply");
    record.source = parse_participant(require_member(object, "source"));
    record.opponent = parse_participant(require_member(object, "opponent"));
    record.observed_move_usi = require_string_member(object, "observed_move_usi");

    const json::Node& target = require_object(require_member(object, "training_target"), "training_target");
    record.training_target.move_usi = parse_string_or_null_member(target, "move_usi");
    record.training_target.value = parse_number_member(target, "value");

    const json::Node& model = require_object(require_member(object, "model"), "model");
    record.model.model_hash = require_string_member(model, "model_hash");
    record.model.checkpoint_hash = require_string_member(model, "checkpoint_hash");
    record.model.config_hash = require_string_member(model, "config_hash");

    validate_training_record(record);
    return record;
}

// {
//   責務: [serialize_training_jsonl: record の列を1行1 record の JSON Lines へ変換する],
//   引数: [records: 変換する TrainingRecord の列],
//   戻り値: [string: 各行が改行で終わる JSON Lines],
//   エラー: [いずれかの record が不正なら std::invalid_argument],
//   副作用: [なし]
// }
std::string serialize_training_jsonl(std::span<const TrainingRecord> records) {
    std::string out;
    for (const TrainingRecord& record : records) {
        out += serialize_training_record(record);
        out += '\n';
    }
    return out;
}

// {
//   責務: [deserialize_training_jsonl: JSON Lines 全体を TrainingRecord の列へ復元する],
//   引数: [jsonl: JSON Lines 文字列。末尾の改行は省略可、空行は拒否],
//   戻り値: [vector<TrainingRecord>: 入力の行順に復元した列],
//   エラー: [いずれかの行が不正なら std::invalid_argument],
//   副作用: [なし]
// }
std::vector<TrainingRecord> deserialize_training_jsonl(std::string_view jsonl) {
    std::vector<TrainingRecord> records;
    std::size_t position = 0;
    while (position < jsonl.size()) {
        std::size_t end = jsonl.find('\n', position);
        if (end == std::string_view::npos) {
            end = jsonl.size();
        }
        std::string_view line = jsonl.substr(position, end - position);
        if (!line.empty() && line.back() == '\r') {
            line.remove_suffix(1);
        }
        records.push_back(deserialize_training_record(line));
        position = end + 1;
    }
    return records;
}

// {
//   責務: [write_training_jsonl: record の列を出力ストリームへ1件ずつ書く],
//   引数: [output: 書き込み先のストリーム] [records: 書く TrainingRecord の列],
//   戻り値: [],
//   エラー: [いずれかの record が不正なら std::invalid_argument（それまでの行は残る）],
//   副作用: [output へ1行ずつ書く]
// }
void write_training_jsonl(std::ostream& output, std::span<const TrainingRecord> records) {
    for (const TrainingRecord& record : records) {
        output << serialize_training_record(record) << '\n';
    }
}

// {
//   責務: [read_training_jsonl: 入力ストリームから1行ずつ TrainingRecord を読む],
//   引数: [input: 読み込む入力ストリーム],
//   戻り値: [vector<TrainingRecord>: 読んだ record の列],
//   エラー: [行の上限超過、空行、不正な record なら std::invalid_argument],
//   副作用: [input を行単位で読む]
// }
std::vector<TrainingRecord> read_training_jsonl(std::istream& input) {
    std::vector<TrainingRecord> records;
    std::string line;
    while (read_bounded_line(input, line)) {
        records.push_back(deserialize_training_record(line));
    }
    return records;
}

// {
//   責務: [join_training_record: record を game_id + ply で BoardState と GameAux に結び付け、observed_move の整合を確かめる],
//   引数: [record: 結び付ける TrainingRecord] [resolve_board: BoardState を取り出す reader hook] [game_aux: GameAux の読込結果],
//   戻り値: [JoinedTrainingRecord: BoardState と一致した GameAux 事象の組],
//   処理: [
//     "record を検証する",
//     "resolve_board で BoardState を取り出し、game_id と ply が一致するか確認する",
//     "game_aux から同じ game_id・ply の accepted な move を探し、observed_move_usi と一致する事象を選ぶ"
//   ],
//   エラー: [BoardState が無い、不一致、または一致する事象が無い場合 std::invalid_argument],
//   副作用: [なし]
// }
JoinedTrainingRecord join_training_record(const TrainingRecord& record, const BoardStateResolver& resolve_board,
                                          std::span<const runtime::GameAuxRecord> game_aux) {
    validate_training_record(record);
    if (!resolve_board) {
        throw std::invalid_argument("BoardState の reader hook が空です");
    }

    const std::optional<runtime::BoardStateRecord> board = resolve_board(record.game_id, record.ply);
    if (!board.has_value()) {
        throw std::invalid_argument("対応する BoardState が見つかりません");
    }
    if (board->game_id != record.game_id || board->ply != record.ply) {
        throw std::invalid_argument("BoardState の game_id または ply が一致しません");
    }

    for (const runtime::GameAuxRecord& event : game_aux) {
        if (event.game_id != record.game_id || event.ply != record.ply) {
            continue;
        }
        if (event.event_type != runtime::GameAuxEventType::Action || !event.action.has_value() ||
            !event.result.has_value() || event.result->status != runtime::ActionResultStatus::Accepted) {
            continue;
        }
        if (event.action->type != runtime::PlayerActionType::Move || !event.action->move.has_value()) {
            continue;
        }
        if (runtime::move_to_usi(*event.action->move) == record.observed_move_usi) {
            return JoinedTrainingRecord{record, *board, event};
        }
    }
    throw std::invalid_argument("observed_move_usi と一致する accepted な GameAux 事象がありません");
}

// {
//   責務: [make_span_board_resolver: BoardState の列を検索する reader hook を作る],
//   引数: [boards: 検索対象の BoardState の列。呼び出し側がリゾルバより長く保持する],
//   戻り値: [BoardStateResolver: game_id と ply が一致する最初の BoardState を返す関数],
//   副作用: [なし]
// }
BoardStateResolver make_span_board_resolver(std::span<const runtime::BoardStateRecord> boards) {
    return [boards](std::string_view game_id, std::uint64_t ply) -> std::optional<runtime::BoardStateRecord> {
        for (const runtime::BoardStateRecord& board : boards) {
            if (board.game_id == game_id && board.ply == ply) {
                return board;
            }
        }
        return std::nullopt;
    };
}

} // namespace kadoka::training_record
