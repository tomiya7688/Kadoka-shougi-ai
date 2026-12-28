/* {"責務": "maru_record の実装。TrainingRecord と拒否 sidecar の組み立て", "依存": ["maru_record.hpp"]} */

#include "kadoka/obake_maru/maru_record.hpp"

#include "kadoka/json/json_document.hpp"

#include <algorithm>
#include <charconv>
#include <filesystem>
#include <fstream>
#include <limits>
#include <stdexcept>
#include <system_error>

namespace kadoka::obake_maru {

/* {"責務": "make_training_record の実装: 参加者・provenance・受理行動を組み立てる", "処理": ["1: 参加者を（obake_maru, layer）にする", "2: 版と設定ハッシュを provenance に入れる", "3: 受理行動を observed_action に入れる。教師（training_target）は空のまま"], "引数": {"game_id": "対局 ID", "ply": "手数", "layer": "由来の層", "config": "設定", "accepted_action": "受理行動（無ければ空）"}, "戻り値": {"record": "学習レコード"}, "副作用": "なし", "エラー": "なし"} */
shogi::runtime::TrainingRecord
make_training_record(const std::string& game_id, std::uint64_t ply, std::string_view layer, const MaruConfig& config,
                     const std::optional<shogi::runtime::PlayerAction>& accepted_action) {
    shogi::runtime::TrainingRecord record{};
    record.game_id = game_id;
    record.ply = ply;
    record.source = shogi::runtime::TrainingParticipant{"obake_maru", std::string(layer)};
    record.observed_action = accepted_action;
    record.provenance.model_id = std::string(kAlgorithmVersion);
    record.provenance.config_hash = config_hash(config);
    return record;
}

/* {"責務": "make_rejected_action の実装: 拒否記録を組み立てる", "処理": ["1: 入力と版・設定ハッシュを入れる"], "引数": {"game_id": "対局 ID", "ply": "手数", "proposed": "提案手", "retry_index": "再試行番号", "config": "設定"}, "戻り値": {"rejected": "拒否記録"}, "副作用": "なし", "エラー": "なし"} */
MaruRejectedAction make_rejected_action(const std::string& game_id, std::uint64_t ply, const shogi::Move& proposed,
                                        std::uint32_t retry_index, const MaruConfig& config) {
    MaruRejectedAction rejected{};
    rejected.game_id = game_id;
    rejected.ply = ply;
    rejected.proposed = proposed;
    rejected.retry_index = retry_index;
    rejected.model_id = std::string(kAlgorithmVersion);
    rejected.config_hash = config_hash(config);
    return rejected;
}

namespace {

using shogi::runtime::move_from_usi;
using shogi::runtime::move_to_usi;

// 拒否 sidecar の1行の上限（バイト）。通常の行はこれより十分に小さい。
constexpr std::size_t kMaxRejectedLineBytes = 64 * 1024;

/* {"責務": "append_string: JSON の文字列としてエスケープして追加する", "処理": ["1: 両端の引用符を付ける", "2: 引用符・バックスラッシュ・制御文字をエスケープする"], "引数": {"out": "追加先", "value": "文字列"}, "戻り値": {}, "副作用": "out を変更する", "エラー": "なし"} */
void append_string(std::string& out, std::string_view value) {
    static constexpr char kHex[] = "0123456789abcdef";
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
                out.push_back(kHex[ch >> 4]);
                out.push_back(kHex[ch & 0xF]);
            } else {
                out.push_back(static_cast<char>(ch));
            }
        }
    }
    out.push_back('"');
}

/* {"責務": "required_field: JSON オブジェクトから必須の欄を取り出す", "処理": ["1: 欄が無ければ例外を投げる"], "引数": {"object": "親の JSON オブジェクト", "key": "欄の名前"}, "戻り値": {"node": "欄の値"}, "副作用": "なし", "エラー": "欄が無い時は std::invalid_argument"} */
const shogi::json::Node& required_field(const shogi::json::Node& object, std::string_view key) {
    const shogi::json::Node* node = object.find(key);
    if (node == nullptr) {
        throw std::invalid_argument("missing rejected_action field: " + std::string(key));
    }
    return *node;
}

/* {"責務": "string_field: 文字列の欄を取り出す", "処理": ["1: 欄の種類が文字列か確かめる", "2: 復号済みの文字列を返す"], "引数": {"object": "親の JSON オブジェクト", "key": "欄の名前"}, "戻り値": {"text": "文字列"}, "副作用": "なし", "エラー": "文字列でなければ std::invalid_argument"} */
std::string string_field(const shogi::json::Node& object, std::string_view key) {
    const shogi::json::Node& node = required_field(object, key);
    if (node.kind != shogi::json::Kind::String) {
        throw std::invalid_argument("rejected_action field must be string: " + std::string(key));
    }
    return node.text;
}

/* {"責務": "unsigned_field: 0以上の整数の欄を取り出す（先頭0・小数・指数表記は拒否）", "処理": ["1: 欄が数値で、字句が数字だけか確かめる", "2: 先頭0を拒否する（0 は除く）", "3: 指定の上限以内か確かめる"], "引数": {"object": "親の JSON オブジェクト", "key": "欄の名前", "max": "許す最大値"}, "戻り値": {"value": "整数値"}, "副作用": "なし", "エラー": "不正な時は std::invalid_argument"} */
std::uint64_t unsigned_field(const shogi::json::Node& object, std::string_view key, std::uint64_t max) {
    const shogi::json::Node& node = required_field(object, key);
    const std::string& text = node.text;
    const bool digits = node.kind == shogi::json::Kind::Number && !text.empty() &&
                        std::all_of(text.begin(), text.end(), [](char ch) { return ch >= '0' && ch <= '9'; });
    if (!digits || (text.size() > 1 && text.front() == '0')) {
        throw std::invalid_argument("rejected_action field must be a non-negative integer: " + std::string(key));
    }
    std::uint64_t value = 0;
    const auto parsed = std::from_chars(text.data(), text.data() + text.size(), value);
    if (parsed.ec != std::errc{} || value > max) {
        throw std::invalid_argument("rejected_action field out of range: " + std::string(key));
    }
    return value;
}

} // namespace

/* {"責務": "serialize_rejected_action の実装: schema・版・各欄を固定順の1行 JSON にする", "処理": ["1: schema と version を書く", "2: 文字列欄をエスケープして書く", "3: 提案手を USI にして書く"], "引数": {"rejected": "拒否記録"}, "戻り値": {"json": "1行の JSON"}, "副作用": "なし", "エラー": "提案手が表せなければ std::invalid_argument"} */
std::string serialize_rejected_action(const MaruRejectedAction& rejected) {
    std::string out = "{\"schema\":";
    append_string(out, kRejectedActionSchema);
    out += ",\"version\":" + std::to_string(kRejectedActionVersion);
    out += ",\"game_id\":";
    append_string(out, rejected.game_id);
    out += ",\"ply\":" + std::to_string(rejected.ply);
    out += ",\"proposed\":";
    append_string(out, move_to_usi(rejected.proposed));
    out += ",\"retry_index\":" + std::to_string(rejected.retry_index);
    out += ",\"model_id\":";
    append_string(out, rejected.model_id);
    out += ",\"config_hash\":";
    append_string(out, rejected.config_hash);
    out.push_back('}');
    return out;
}

/* {"責務": "deserialize_rejected_action の実装: JSON を検査して拒否記録に戻す", "処理": ["1: 構文と入力の上限を検査する", "2: schema と version を確かめる", "3: 各欄の型と範囲を確かめ、提案手を USI から復元する"], "引数": {"json": "1行の JSON"}, "戻り値": {"rejected": "拒否記録"}, "副作用": "なし", "エラー": "構文違反は shogi::json::ParseError、それ以外の不正は std::invalid_argument"} */
MaruRejectedAction deserialize_rejected_action(std::string_view json) {
    shogi::json::ParseOptions options{};
    options.max_input_bytes = kMaxRejectedLineBytes;
    const shogi::json::Node root = shogi::json::parse(json, options);
    if (root.kind != shogi::json::Kind::Object) {
        throw std::invalid_argument("rejected_action must be a JSON object");
    }
    if (string_field(root, "schema") != kRejectedActionSchema) {
        throw std::invalid_argument("rejected_action schema mismatch");
    }
    if (unsigned_field(root, "version", 1000) != static_cast<std::uint64_t>(kRejectedActionVersion)) {
        throw std::invalid_argument("rejected_action version mismatch");
    }

    MaruRejectedAction rejected{};
    rejected.game_id = string_field(root, "game_id");
    rejected.ply = unsigned_field(root, "ply", std::numeric_limits<std::uint64_t>::max());
    rejected.proposed = move_from_usi(string_field(root, "proposed"));
    rejected.retry_index =
        static_cast<std::uint32_t>(unsigned_field(root, "retry_index", std::numeric_limits<std::uint32_t>::max()));
    rejected.model_id = string_field(root, "model_id");
    rejected.config_hash = string_field(root, "config_hash");
    return rejected;
}

/* {"責務": "append_rejected_actions_jsonl の実装: 各記録を1行にして追記する", "処理": ["1: 追記モードで開く", "2: 各記録を serialize_rejected_action で1行にする", "3: 書き込みの失敗を確かめる"], "引数": {"path": "追記先", "rejected": "拒否記録の列"}, "戻り値": {}, "副作用": "ファイルを追記する", "エラー": "開けない・書けない時は std::runtime_error"} */
void append_rejected_actions_jsonl(const std::string& path, std::span<const MaruRejectedAction> rejected) {
    std::ofstream out(path, std::ios::app | std::ios::binary);
    if (!out) {
        throw std::runtime_error("cannot open rejected action file for append: " + path);
    }
    for (const MaruRejectedAction& record : rejected) {
        out << serialize_rejected_action(record) << '\n';
    }
    out.flush();
    if (!out) {
        throw std::runtime_error("failed to write rejected action file: " + path);
    }
}

/* {"責務": "load_rejected_actions_jsonl の実装: 行ごとに復元して順に集める", "処理": ["1: ファイルが無ければ空を返す", "2: 行を読み、空行を飛ばす", "3: 各行を deserialize_rejected_action で復元する"], "引数": {"path": "読むファイル"}, "戻り値": {"rejected": "拒否記録の列"}, "副作用": "なし", "エラー": "存在するのに開けない時は std::runtime_error、行の不正は deserialize_rejected_action と同じ"} */
std::vector<MaruRejectedAction> load_rejected_actions_jsonl(const std::string& path) {
    std::vector<MaruRejectedAction> records;
    std::error_code error;
    if (!std::filesystem::exists(path, error)) {
        return records;
    }
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        throw std::runtime_error("cannot open rejected action file: " + path);
    }
    std::string line;
    while (std::getline(in, line)) {
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }
        if (line.empty()) {
            continue;
        }
        records.push_back(deserialize_rejected_action(line));
    }
    return records;
}

/* {"責務": "serialize_thought_trace の実装: 固定順の1行 JSON を組み立てる", "処理": ["1: 版・設定ハッシュと予算・状態を書く", "2: 果物の思考を書く", "3: 候補を生成順に書く"], "引数": {"game_id": "対局 ID", "ply": "手数", "trace": "決定の記録", "config": "設定"}, "戻り値": {"json": "1行の JSON"}, "副作用": "なし", "エラー": "USI にできない手は std::invalid_argument"} */
std::string serialize_thought_trace(const std::string& game_id, std::uint64_t ply, const MaruTrace& trace,
                                    const MaruConfig& config) {
    const auto flag = [](bool value) { return value ? "true" : "false"; };
    std::string out = "{\"schema\":\"kadoka.obake_maru.thought_trace\",\"version\":1,\"game_id\":";
    append_string(out, game_id);
    out += ",\"ply\":" + std::to_string(ply);
    out += ",\"model_id\":";
    append_string(out, kAlgorithmVersion);
    out += ",\"config_hash\":";
    append_string(out, config_hash(config));
    out += ",\"budget_initial\":" + std::to_string(trace.budget_initial);
    out += ",\"budget_remaining\":" + std::to_string(trace.budget_remaining);
    out += ",\"decision_status\":";
    append_string(out, trace.status == DecisionStatus::Complete  ? "complete"
                       : trace.status == DecisionStatus::Partial ? "partial"
                                                                 : "no_candidate");
    out += std::string(",\"fallback\":") + flag(trace.fallback);
    out += std::string(",\"retry_cycle_restarted\":") + flag(trace.retry_cycle_restarted);
    out += std::string(",\"time_limit_hit\":") + flag(trace.time_limit_hit);
    out += ",\"thoughts\":[";
    for (std::size_t index = 0; index < trace.thoughts.size(); ++index) {
        out += index == 0 ? "{\"thought\":" : ",{\"thought\":";
        append_string(out, thought_name(trace.thoughts[index].kind));
        out += ",\"consumed\":" + std::to_string(trace.thoughts[index].consumed) + "}";
    }
    out += "],\"candidates\":[";
    for (std::size_t index = 0; index < trace.candidates.size(); ++index) {
        const CandidateTrace& candidate = trace.candidates[index];
        out += index == 0 ? "{\"move\":" : ",{\"move\":";
        append_string(out, move_to_usi(candidate.move));
        out += ",\"total\":" + std::to_string(candidate.total);
        out += std::string(",\"evaluated\":") + flag(candidate.evaluated);
        out += std::string(",\"excluded_by_retry\":") + flag(candidate.excluded_by_retry);
        out += std::string(",\"selected\":") + flag(candidate.selected);
        out += ",\"submission\":";
        append_string(out, candidate.submission == SubmissionStatus::Accepted  ? "accepted"
                           : candidate.submission == SubmissionStatus::Illegal ? "illegal"
                                                                               : "not_submitted");
        out += ",\"reason\":";
        append_string(out, candidate.reason ? feature_name(*candidate.reason) : std::string_view("none"));
        out += ",\"features\":{";
        for (std::size_t item = 0; item < candidate.features.size(); ++item) {
            if (item != 0) {
                out.push_back(',');
            }
            append_string(out, feature_name(candidate.features[item].kind));
            out += ":" + std::to_string(candidate.features[item].value);
        }
        out += "}}";
    }
    out += "]}";
    return out;
}

} // namespace kadoka::obake_maru
