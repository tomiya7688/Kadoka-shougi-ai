#include "kadoka/training_sample/training_sample.hpp"

#include "kadoka/json/json_document.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <cstdint>
#include <fstream>
#include <system_error>
#include <utility>

namespace kadoka::training_sample {
namespace {

namespace json = kadoka::shogi::json;

// 経路履歴のheaderに置かれるmagicとversion位置（ai_package の path_history.cpp と同じ規則）。
constexpr std::string_view kPathHistoryMagic{"KPH\0", 4};
constexpr std::size_t kPathHistoryVersionOffset = 4;
constexpr std::size_t kPathHistoryVersionBytes = 8;

// 1行のJSONとして受け付ける上限（バイト）。長い着手列を考慮して16MiBにする。
constexpr std::size_t kMaxLineBytes = std::size_t{16} * 1024 * 1024;

// sampleの全項目名。読込時に未知の項目を拒否するために使う。
constexpr std::array<std::string_view, 12> kKeys{"schema_version", "history_format_version",
                                                 "format_id",      "position_sfen",
                                                 "moves_usi",      "initial_position_sfen",
                                                 "side_to_move",   "candidates",
                                                 "chosen_move",    "result",
                                                 "model_id",       "model_version"};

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
            // 制御文字は \u00XX で書く（JSONの要件）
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
//   責務: [require_text_value: 文字列が空でないことを確認する],
//   引数: [value: 確認する文字列] [name: エラー表示用の項目名],
//   戻り値: []
//   エラー: [空ならstd::invalid_argument]
// }
void require_text_value(std::string_view value, const char* name) {
    if (value.empty())
        throw std::invalid_argument(std::string(name) + " must not be empty");
}

// {
//   責務: [side_of: SFENの手番字句（b または w）を取り出す],
//   処理: [1: 1つ目と2つ目の空白の間を取り出す 2: b・w以外なら拒否する],
//   引数: [sfen: 検査するSFEN],
//   戻り値: [b または w の1文字],
//   エラー: [手番字句が無い・b/w以外ならstd::invalid_argument]
// }
char side_of(std::string_view sfen) {
    const std::size_t first = sfen.find(' ');
    if (first == std::string_view::npos)
        throw std::invalid_argument("SFEN has no side-to-move field");
    const std::size_t second = sfen.find(' ', first + 1);
    const std::string_view token =
        second == std::string_view::npos ? sfen.substr(first + 1) : sfen.substr(first + 1, second - first - 1);
    if (token != "b" && token != "w")
        throw std::invalid_argument("SFEN side-to-move must be b or w");
    return token[0];
}

// {
//   責務: [flip_side: 手番を反対側へ変える],
//   引数: [side: b または w],
//   戻り値: [反対側の手番]
// }
char flip_side(char side) {
    return side == 'b' ? 'w' : 'b';
}

// {
//   責務: [require_member: JSONオブジェクトから必須項目を型付きで取り出す],
//   引数: [object: 親のオブジェクト] [key: 項目名] [kind: 期待する型],
//   戻り値: [項目の値への参照],
//   エラー: [項目が無い・型が違う場合はstd::invalid_argument]
// }
const json::Node& require_member(const json::Node& object, std::string_view key, json::Kind kind) {
    const json::Node* node = object.find(key);
    if (node == nullptr)
        throw std::invalid_argument("missing sample field: " + std::string(key));
    if (node->kind != kind)
        throw std::invalid_argument("wrong JSON type for sample field: " + std::string(key));
    return *node;
}

// {
//   責務: [parse_int_node: JSON数値の字句を整数として読む],
//   引数: [node: 数値のJSON値] [name: エラー表示用の項目名],
//   戻り値: [整数値。字句全体が整数でなければ例外]
//   エラー: [小数・指数・範囲外はstd::invalid_argument]
// }
int parse_int_node(const json::Node& node, const char* name) {
    int value = 0;
    const char* first = node.text.data();
    const char* last = first + node.text.size();
    const auto parsed = std::from_chars(first, last, value);
    if (parsed.ec != std::errc{} || parsed.ptr != last)
        throw std::invalid_argument(std::string(name) + " must be an integer");
    return value;
}

// {
//   責務: [parse_double_node: JSON数値の字句を有限なdoubleとして読む],
//   引数: [node: 数値のJSON値]
//   戻り値: [double値。非有限ならstd::invalid_argument]
//   エラー: [字句が数値でない・範囲外・非有限の場合はstd::invalid_argument]
// }
double parse_double_node(const json::Node& node) {
    double value = 0.0;
    const char* first = node.text.data();
    const char* last = first + node.text.size();
    const auto parsed = std::from_chars(first, last, value);
    if (parsed.ec != std::errc{} || parsed.ptr != last)
        throw std::invalid_argument("candidate score must be a number");
    if (!std::isfinite(value))
        throw std::invalid_argument("candidate score must be finite");
    return value;
}

// {
//   責務: [append_score: 評価値を往復可能な最短のJSON数値として追加する],
//   引数: [output: 追記先] [value: 有限な評価値],
//   戻り値: []
//   エラー: [変換に失敗した場合はstd::invalid_argument]
// }
void append_score(std::string& output, double value) {
    std::array<char, 64> buffer{};
    const auto formatted = std::to_chars(buffer.data(), buffer.data() + buffer.size(), value);
    if (formatted.ec != std::errc{})
        throw std::invalid_argument("could not format candidate score");
    output.append(buffer.data(), formatted.ptr);
}

// {
//   責務: [verify_written_file: 書き出したファイルを読み直して件数と内容を照合する],
//   引数: [path: 読み直すファイル] [expected: 書いた sample の列]
//   戻り値: []
//   エラー: [読めない・件数や内容が違う場合はstd::runtime_error]
// }
void verify_written_file(const std::filesystem::path& path, const std::vector<TrainingSample>& expected) {
    const std::vector<TrainingSample> loaded = load_json_lines(path);
    if (loaded.size() != expected.size())
        throw std::runtime_error("export verification failed: sample count differs");
    for (std::size_t index = 0; index < loaded.size(); ++index) {
        if (!(loaded[index] == expected[index]))
            throw std::runtime_error("export verification failed: sample content differs");
    }
}

} // namespace

/*
{
  "責務": {
    "validate": "sampleの必須項目と整合性を検査し、不正なら例外にする"
  },
  "処理": [
    "schema_version と history_format_version が既知の版か確認する",
    "必須の文字列と候補配列が空でないか確認する",
    "result・score・chosen_move を検査する",
    "初期局面と着手列から手番を再計算し、position_sfen と照合する"
  ],
  "引数": {
    "sample": "検査するsample"
  },
  "戻り値": {},
  "エラー": {
    "std::invalid_argument": "いずれかの検査に失敗した場合"
  }
}
*/
void validate(const TrainingSample& sample) {
    // 版の確認。未知の版は読めないので先に拒否する
    if (sample.schema_version != kSchemaVersion)
        throw std::invalid_argument("unsupported sample schema_version");
    if (sample.history_format_version != kHistoryFormatVersion)
        throw std::invalid_argument("unsupported history_format_version");

    require_text_value(sample.format_id, "format_id");
    require_text_value(sample.position_sfen, "position_sfen");
    require_text_value(sample.initial_position_sfen, "initial_position_sfen");
    require_text_value(sample.side_to_move, "side_to_move");
    require_text_value(sample.chosen_move, "chosen_move");
    require_text_value(sample.model_id, "model_id");
    require_text_value(sample.model_version, "model_version");

    if (sample.side_to_move != "b" && sample.side_to_move != "w")
        throw std::invalid_argument("side_to_move must be b or w");

    // 着手列の各要素は空であってはならない
    for (const std::string& move : sample.moves_usi)
        require_text_value(move, "moves_usi element");

    // 手番の整合: 初期局面の手番から着手数の偶奇で求め、position_sfen と照合する
    const char initial_side = side_of(sample.initial_position_sfen);
    if (sample.moves_usi.empty()) {
        // 着手が無ければ現在局面は初期局面と同じでなければならない
        if (sample.position_sfen != sample.initial_position_sfen)
            throw std::invalid_argument("position_sfen must equal initial_position_sfen when moves_usi is empty");
    }
    const char expected_side = sample.moves_usi.size() % 2 == 0 ? initial_side : flip_side(initial_side);
    if (sample.side_to_move[0] != expected_side)
        throw std::invalid_argument("side_to_move does not match the move count");
    if (side_of(sample.position_sfen) != sample.side_to_move[0])
        throw std::invalid_argument("position_sfen side does not match side_to_move");

    // 候補手の検査
    if (sample.candidates.empty())
        throw std::invalid_argument("candidates must not be empty");
    for (const Candidate& candidate : sample.candidates) {
        require_text_value(candidate.move_usi, "candidate move_usi");
        if (!std::isfinite(candidate.score))
            throw std::invalid_argument("candidate score must be finite");
    }

    // 選んだ手は候補に含まれていなければならない
    const bool chosen_listed =
        std::any_of(sample.candidates.begin(), sample.candidates.end(),
                    [&](const Candidate& candidate) { return candidate.move_usi == sample.chosen_move; });
    if (!chosen_listed)
        throw std::invalid_argument("chosen_move is not among candidates");

    // 結果は手番側から見た 1・0・-1 のみ
    if (sample.result != 1 && sample.result != 0 && sample.result != -1)
        throw std::invalid_argument("result must be 1, 0 or -1");
}

/*
{
  "責務": {
    "to_json_line": "sampleを1行のJSON文字列へ符号化する（改行は含まない）"
  },
  "処理": [
    "validate で検査する",
    "固定の項目順で JSON オブジェクトを組み立てる",
    "score は最短の往復可能な表記で書く"
  ],
  "引数": {
    "sample": "符号化するsample"
  },
  "戻り値": {
    "line": "改行を含まない1行のJSON"
  },
  "エラー": {
    "std::invalid_argument": "sampleが不正な場合"
  }
}
*/
std::string to_json_line(const TrainingSample& sample) {
    validate(sample);

    std::string out = "{\"schema_version\":" + std::to_string(sample.schema_version);
    out += ",\"history_format_version\":" + std::to_string(sample.history_format_version);
    out += ",\"format_id\":\"" + json_escape(sample.format_id) + "\"";
    out += ",\"position_sfen\":\"" + json_escape(sample.position_sfen) + "\"";

    out += ",\"moves_usi\":[";
    for (std::size_t index = 0; index < sample.moves_usi.size(); ++index) {
        if (index > 0)
            out += ',';
        out += "\"" + json_escape(sample.moves_usi[index]) + "\"";
    }
    out += "]";

    out += ",\"initial_position_sfen\":\"" + json_escape(sample.initial_position_sfen) + "\"";
    out += ",\"side_to_move\":\"" + json_escape(sample.side_to_move) + "\"";

    out += ",\"candidates\":[";
    for (std::size_t index = 0; index < sample.candidates.size(); ++index) {
        if (index > 0)
            out += ',';
        out += "{\"move_usi\":\"" + json_escape(sample.candidates[index].move_usi) + "\",\"score\":";
        append_score(out, sample.candidates[index].score);
        out += "}";
    }
    out += "]";

    out += ",\"chosen_move\":\"" + json_escape(sample.chosen_move) + "\"";
    out += ",\"result\":" + std::to_string(sample.result);
    out += ",\"model_id\":\"" + json_escape(sample.model_id) + "\"";
    out += ",\"model_version\":\"" + json_escape(sample.model_version) + "\"}";
    return out;
}

/*
{
  "責務": {
    "parse_json_line": "1行のJSONをsampleへ復元する"
  },
  "処理": [
    "JSONとして解析する（重複キー・未知のキーは拒否する）",
    "各項目の型と値を検査してsampleを組み立てる",
    "validate で整合性を検査する"
  ],
  "引数": {
    "line": "1行分のJSON文字列"
  },
  "戻り値": {
    "sample": "復元したsample"
  },
  "エラー": {
    "std::invalid_argument": "JSONの構文・型・項目・整合性のいずれかが不正な場合"
  }
}
*/
TrainingSample parse_json_line(std::string_view line) {
    json::Node root;
    try {
        json::ParseOptions options;
        options.max_input_bytes = kMaxLineBytes;
        root = json::parse(line, options);
    } catch (const json::ParseError& error) {
        throw std::invalid_argument(std::string("invalid JSON line: ") + error.what());
    }
    if (root.kind != json::Kind::Object)
        throw std::invalid_argument("sample line must be a JSON object");

    // 未知の項目は拒否する（形式の版を上げずに項目を増やさないため）
    for (const std::string& key : root.keys) {
        const bool known = std::find(kKeys.begin(), kKeys.end(), std::string_view(key)) != kKeys.end();
        if (!known)
            throw std::invalid_argument("unknown sample field: " + key);
    }

    TrainingSample sample;
    sample.schema_version =
        parse_int_node(require_member(root, "schema_version", json::Kind::Number), "schema_version");
    sample.history_format_version =
        parse_int_node(require_member(root, "history_format_version", json::Kind::Number), "history_format_version");
    sample.format_id = require_member(root, "format_id", json::Kind::String).text;
    sample.position_sfen = require_member(root, "position_sfen", json::Kind::String).text;

    for (const json::Node& move : require_member(root, "moves_usi", json::Kind::Array).values) {
        if (move.kind != json::Kind::String)
            throw std::invalid_argument("moves_usi element must be a string");
        sample.moves_usi.push_back(move.text);
    }

    sample.initial_position_sfen = require_member(root, "initial_position_sfen", json::Kind::String).text;
    sample.side_to_move = require_member(root, "side_to_move", json::Kind::String).text;

    for (const json::Node& item : require_member(root, "candidates", json::Kind::Array).values) {
        if (item.kind != json::Kind::Object)
            throw std::invalid_argument("candidate must be a JSON object");
        // 候補の項目は move_usi と score の2つだけを受け付ける
        if (item.keys.size() != 2)
            throw std::invalid_argument("candidate must have exactly move_usi and score");
        Candidate candidate;
        candidate.move_usi = require_member(item, "move_usi", json::Kind::String).text;
        candidate.score = parse_double_node(require_member(item, "score", json::Kind::Number));
        sample.candidates.push_back(std::move(candidate));
    }

    sample.chosen_move = require_member(root, "chosen_move", json::Kind::String).text;
    sample.result = parse_int_node(require_member(root, "result", json::Kind::Number), "result");
    sample.model_id = require_member(root, "model_id", json::Kind::String).text;
    sample.model_version = require_member(root, "model_version", json::Kind::String).text;

    validate(sample);
    return sample;
}

/*
{
  "責務": {
    "from_path_history": "経路履歴と学習情報から、経路を含むsampleを作る"
  },
  "処理": [
    "履歴の形式識別名・着手列・現在局面を取り込む",
    "serialize の先頭headerから経路履歴の保存形式versionを読む",
    "validate で整合性を検査する"
  ],
  "引数": {
    "history": "取り込む経路履歴",
    "initial_position_sfen": "履歴の開始局面のSFEN（PathHistoryは保持しないため呼び出し側が渡す）",
    "side_to_move": "現在の手番（b または w）",
    "candidates": "候補手と評価値",
    "chosen_move": "選んだ着手",
    "result": "手番側から見た結果（1・0・-1）",
    "model_id": "モデルの識別子",
    "model_version": "モデルの版"
  },
  "戻り値": {
    "sample": "作成したsample"
  },
  "エラー": {
    "std::invalid_argument": "sampleとして不正な場合、または serialize のheaderが読めない場合"
  }
}
*/
TrainingSample from_path_history(const kadoka::shogi::ai_package::PathHistory& history,
                                 std::string initial_position_sfen, std::string side_to_move,
                                 std::vector<Candidate> candidates, std::string chosen_move, int result,
                                 std::string model_id, std::string model_version) {
    // serialize の先頭は magic（4バイト）と big-endian の 64bit version
    const std::string serialized = history.serialize();
    const std::size_t header_bytes = kPathHistoryVersionOffset + kPathHistoryVersionBytes;
    if (serialized.size() < header_bytes ||
        std::string_view(serialized).substr(0, kPathHistoryMagic.size()) != kPathHistoryMagic)
        throw std::invalid_argument("path history header is unreadable");
    std::uint64_t version = 0;
    for (std::size_t offset = 0; offset < kPathHistoryVersionBytes; ++offset) {
        version = (version << 8) | static_cast<unsigned char>(serialized[kPathHistoryVersionOffset + offset]);
    }
    if (version != static_cast<std::uint64_t>(kHistoryFormatVersion))
        throw std::invalid_argument("unsupported path history format version");

    TrainingSample sample;
    sample.schema_version = kSchemaVersion;
    sample.history_format_version = static_cast<int>(version);
    sample.format_id = std::string(history.format_id());
    sample.position_sfen = history.current_position_sfen();
    sample.moves_usi = history.moves_usi();
    sample.initial_position_sfen = std::move(initial_position_sfen);
    sample.side_to_move = std::move(side_to_move);
    sample.candidates = std::move(candidates);
    sample.chosen_move = std::move(chosen_move);
    sample.result = result;
    sample.model_id = std::move(model_id);
    sample.model_version = std::move(model_version);
    validate(sample);
    return sample;
}

/*
{
  "責務": {
    "write_json_lines": "sampleの列を JSON Lines として出力へ書き出す"
  },
  "処理": [
    "各sampleを validate して1行にする",
    "行末に改行を付けて順に書く",
    "書き込み後に出力の状態を確認する"
  ],
  "引数": {
    "out": "書き出し先のストリーム",
    "samples": "書き出すsampleの列"
  },
  "戻り値": {},
  "副作用": {
    "out": "行を追記する"
  },
  "エラー": {
    "std::invalid_argument": "いずれかのsampleが不正な場合（その時点までの行は書かれている）",
    "std::runtime_error": "ストリームへの書き込みに失敗した場合"
  }
}
*/
void write_json_lines(std::ostream& out, const std::vector<TrainingSample>& samples) {
    for (const TrainingSample& sample : samples) {
        out << to_json_line(sample) << '\n';
        if (!out)
            throw std::runtime_error("failed to write training sample");
    }
}

/*
{
  "責務": {
    "read_json_lines": "JSON Lines の入力から sample の列を復元する"
  },
  "処理": [
    "1行ずつ読む",
    "空行は拒否する",
    "各行を parse_json_line で復元する"
  ],
  "引数": {
    "in": "読み込み元のストリーム"
  },
  "戻り値": {
    "samples": "読んだsampleの列（ファイルの順）"
  },
  "エラー": {
    "std::invalid_argument": "行の内容が不正な場合（行番号を含む）"
  }
}
*/
std::vector<TrainingSample> read_json_lines(std::istream& in) {
    std::vector<TrainingSample> samples;
    std::string line;
    std::size_t line_number = 0;
    while (std::getline(in, line)) {
        ++line_number;
        if (line.empty())
            throw std::invalid_argument("empty line at " + std::to_string(line_number));
        try {
            samples.push_back(parse_json_line(line));
        } catch (const std::invalid_argument& error) {
            throw std::invalid_argument("line " + std::to_string(line_number) + ": " + error.what());
        }
    }
    return samples;
}

/*
{
  "責務": {
    "export_json_lines": "sampleの列をファイルへ書き出し、読み直して一致を確かめる"
  },
  "処理": [
    "同じdirectoryの一時ファイルへ書き出す",
    "一時ファイルを読み直し、件数と各sampleが一致するか確認する",
    "一致した場合だけ一時ファイルを目的のパスへ置き換える"
  ],
  "引数": {
    "path": "書き出し先のファイルパス（既存なら置き換える）",
    "samples": "書き出すsampleの列"
  },
  "戻り値": {},
  "副作用": {
    "path": "成功時に内容を置き換える。失敗時は既存内容を変えず、一時ファイルを削除する"
  },
  "エラー": {
    "std::invalid_argument": "sampleが不正な場合",
    "std::runtime_error": "ファイルの作成・書き込み・読み直しの不一致・置き換えに失敗した場合"
  }
}
*/
void export_json_lines(const std::filesystem::path& path, const std::vector<TrainingSample>& samples) {
    // 同じdirectoryに置くことで、置き換えが同一filesystem内のrenameになる
    std::filesystem::path temporary = path;
    temporary += ".tmp";

    try {
        {
            std::ofstream out(temporary, std::ios::binary | std::ios::trunc);
            if (!out)
                throw std::runtime_error("could not open export file for writing");
            write_json_lines(out, samples);
            out.close();
            if (!out)
                throw std::runtime_error("failed to finish export file");
        }
        // 読み直して件数と内容が一致した場合だけ公開する
        verify_written_file(temporary, samples);

        std::error_code error;
        std::filesystem::rename(temporary, path, error);
        if (error)
            throw std::runtime_error("could not replace export file");
    } catch (...) {
        std::error_code ignored;
        std::filesystem::remove(temporary, ignored);
        throw;
    }
}

/*
{
  "責務": {
    "load_json_lines": "JSON Lines ファイルを読み、sampleの列を返す"
  },
  "処理": [
    "ファイルを開く",
    "read_json_lines で復元する"
  ],
  "引数": {
    "path": "読み込むファイルパス"
  },
  "戻り値": {
    "samples": "読んだsampleの列"
  },
  "エラー": {
    "std::invalid_argument": "行の内容が不正な場合",
    "std::runtime_error": "ファイルを開けない場合"
  }
}
*/
std::vector<TrainingSample> load_json_lines(const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in)
        throw std::runtime_error("could not open training sample file");
    return read_json_lines(in);
}

} // namespace kadoka::training_sample
