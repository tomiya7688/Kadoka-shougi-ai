#include "kadoka/official/generation_runner.hpp"

#include "kadoka/json/json_document.hpp"

#include <charconv>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <fstream>
#include <initializer_list>
#include <map>
#include <sstream>
#include <stdexcept>
#include <system_error>
#include <utility>
#include <vector>

namespace kadoka::official {
namespace {

// 状態JSONの形式名です。他の文書と取り違えないために固定します。
constexpr std::string_view kStateFormat = "kadoka.official_generation_state";
// 状態JSONの版です。項目を変える時は版を上げます。
constexpr std::uint64_t kStateVersion = 2;
// 状態ファイルの読み込み上限（バイト）です。壊れた巨大ファイルを読まないために使います。
constexpr std::size_t kMaxStateBytes = 1U << 20U;
// JSONの入れ子の上限です。状態JSONは浅い構造のため小さく保ちます。
constexpr std::size_t kMaxDepth = 8;

using Node = ::kadoka::shogi::json::Node;
using Kind = ::kadoka::shogi::json::Kind;

/*
{
  "責務": {
    "stage_name": "段階を状態JSONで使う名前へ変換する"
  },
  "引数": {
    "stage": "変換する段階"
  },
  "戻り値": {
    "name": "段階名"
  }
}
*/
std::string_view stage_name(GenerationStage stage) {
    switch (stage) {
    case GenerationStage::selfplay:
        return "selfplay";
    case GenerationStage::train:
        return "train";
    case GenerationStage::candidate:
        return "candidate";
    case GenerationStage::evaluate:
        return "evaluate";
    case GenerationStage::gate:
        return "gate";
    case GenerationStage::promote:
        return "promote";
    case GenerationStage::finished:
        return "finished";
    }
    return "finished";
}

/*
{
  "責務": {
    "parse_stage": "状態JSONの段階名を段階へ戻す"
  },
  "引数": {
    "name": "段階名"
  },
  "戻り値": {
    "stage": "対応する段階"
  },
  "エラー": {
    "std::runtime_error": "既知の段階名でない場合"
  }
}
*/
GenerationStage parse_stage(std::string_view name) {
    for (const auto stage :
         {GenerationStage::selfplay, GenerationStage::train, GenerationStage::candidate, GenerationStage::evaluate,
          GenerationStage::gate, GenerationStage::promote, GenerationStage::finished}) {
        if (stage_name(stage) == name) {
            return stage;
        }
    }
    throw std::runtime_error("unknown generation stage");
}

/*
{
  "責務": {
    "status_name": "実行状態を状態JSONで使う名前へ変換する"
  },
  "引数": {
    "status": "変換する実行状態"
  },
  "戻り値": {
    "name": "状態名"
  }
}
*/
std::string_view status_name(GenerationStatus status) {
    switch (status) {
    case GenerationStatus::running:
        return "running";
    case GenerationStatus::failed:
        return "failed";
    case GenerationStatus::completed:
        return "completed";
    }
    return "failed";
}

/*
{
  "責務": {
    "parse_status": "状態JSONの実行状態名を実行状態へ戻す"
  },
  "引数": {
    "name": "状態名"
  },
  "戻り値": {
    "status": "対応する実行状態"
  },
  "エラー": {
    "std::runtime_error": "既知の状態名でない場合"
  }
}
*/
GenerationStatus parse_status(std::string_view name) {
    if (name == "running") {
        return GenerationStatus::running;
    }
    if (name == "failed") {
        return GenerationStatus::failed;
    }
    if (name == "completed") {
        return GenerationStatus::completed;
    }
    throw std::runtime_error("unknown generation status");
}

/*
{
  "責務": {
    "outcome_name": "昇格結果を状態JSONで使う名前へ変換する"
  },
  "引数": {
    "outcome": "変換する昇格結果"
  },
  "戻り値": {
    "name": "結果名"
  }
}
*/
std::string_view outcome_name(GenerationOutcome outcome) {
    switch (outcome) {
    case GenerationOutcome::none:
        return "none";
    case GenerationOutcome::promoted:
        return "promoted";
    case GenerationOutcome::kept_champion:
        return "kept_champion";
    case GenerationOutcome::needs_more_games:
        return "needs_more_games";
    }
    return "none";
}

/*
{
  "責務": {
    "parse_outcome": "状態JSONの昇格結果名を昇格結果へ戻す"
  },
  "引数": {
    "name": "結果名"
  },
  "戻り値": {
    "outcome": "対応する昇格結果"
  },
  "エラー": {
    "std::runtime_error": "既知の結果名でない場合"
  }
}
*/
GenerationOutcome parse_outcome(std::string_view name) {
    if (name == "none") {
        return GenerationOutcome::none;
    }
    if (name == "promoted") {
        return GenerationOutcome::promoted;
    }
    if (name == "kept_champion") {
        return GenerationOutcome::kept_champion;
    }
    if (name == "needs_more_games") {
        return GenerationOutcome::needs_more_games;
    }
    throw std::runtime_error("unknown generation outcome");
}

/*
{
  "責務": {
    "json_escape": "文字列をJSONの文字列リテラルへ変換する（引用符・制御文字を退避する）"
  },
  "引数": {
    "text": "変換する文字列"
  },
  "戻り値": {
    "literal": "二重引用符で囲んだJSON文字列"
  }
}
*/
std::string json_escape(std::string_view text) {
    static constexpr char kHex[] = "0123456789abcdef";
    std::string out = "\"";
    for (const char ch : text) {
        const auto byte = static_cast<unsigned char>(ch);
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
            if (byte < 0x20U) {
                out += "\\u00";
                out += kHex[byte >> 4U];
                out += kHex[byte & 0x0FU];
            } else {
                out += ch;
            }
            break;
        }
    }
    out += '"';
    return out;
}

/*
{
  "責務": {
    "json_double": "有限の数値を往復可能な最短表記のJSON数値へ変換する"
  },
  "引数": {
    "value": "変換する数値"
  },
  "戻り値": {
    "literal": "JSON数値の文字列"
  },
  "エラー": {
    "std::invalid_argument": "NaN または無限大の場合（JSONで表せないため）"
  }
}
*/
std::string json_double(double value) {
    if (!std::isfinite(value)) {
        throw std::invalid_argument("non-finite number cannot be saved");
    }
    char buffer[64];
    const auto result = std::to_chars(buffer, buffer + sizeof(buffer), value);
    return std::string(buffer, result.ptr);
}

/*
{
  "責務": {
    "append_ref": "モデル参照を {id, version} のJSONとして追記する"
  },
  "引数": {
    "out": "追記先", "ref": "モデル参照"
  }
}
*/
void append_ref(std::string& out, const best::ArtifactReference& ref) {
    out += "{\"id\":" + json_escape(ref.id) + ",\"version\":" + json_escape(ref.version) + "}";
}

/*
{
  "責務": {
    "append_evaluation": "評価集計を JSON オブジェクトとして追記する"
  },
  "引数": {
    "out": "追記先", "evaluation": "評価集計"
  },
  "エラー": {
    "std::invalid_argument": "rating や安全指標に非有限値を含む場合"
  }
}
*/
void append_evaluation(std::string& out, const best::EvaluationSummary& evaluation) {
    out += "{\"model\":";
    append_ref(out, evaluation.model);
    out += ",\"games\":" + std::to_string(evaluation.games);
    out += ",\"wins\":" + std::to_string(evaluation.wins);
    out += ",\"losses\":" + std::to_string(evaluation.losses);
    out += ",\"draws\":" + std::to_string(evaluation.draws);
    out += ",\"rating\":" + json_double(evaluation.rating);
    out += ",\"metrics\":{";
    bool first = true;
    // 安全指標は名前順に出し、同じ入力から同じ文書を作ります。
    for (const auto& [name, value] : evaluation.metrics) {
        if (!first) {
            out += ",";
        }
        first = false;
        out += json_escape(name) + ":" + json_double(value);
    }
    out += "}}";
}

/*
{
  "責務": {
    "field": "オブジェクトの必須項目を型付きで取り出す"
  },
  "引数": {
    "object": "対象のオブジェクト", "key": "項目名", "kind": "期待する型"
  },
  "戻り値": {
    "node": "項目の値"
  },
  "エラー": {
    "std::runtime_error": "オブジェクトでない、項目が無い、型が違う場合"
  }
}
*/
const Node& field(const Node& object, std::string_view key, Kind kind) {
    if (object.kind != Kind::Object) {
        throw std::runtime_error("JSON object expected");
    }
    const Node* node = object.find(key);
    if (node == nullptr || node->kind != kind) {
        throw std::runtime_error("missing or mistyped field: " + std::string(key));
    }
    return *node;
}

/*
{
  "責務": {
    "as_uint": "数値ノードを非負整数として読む"
  },
  "引数": {
    "node": "数値ノード"
  },
  "戻り値": {
    "value": "読み取った整数"
  },
  "エラー": {
    "std::runtime_error": "整数として読めない場合"
  }
}
*/
std::uint64_t as_uint(const Node& node) {
    std::uint64_t value = 0;
    const char* first = node.text.data();
    const char* last = first + node.text.size();
    const auto result = std::from_chars(first, last, value);
    if (result.ec != std::errc() || result.ptr != last) {
        throw std::runtime_error("invalid integer");
    }
    return value;
}

/*
{
  "責務": {
    "as_double": "数値ノードを有限の浮動小数として読む"
  },
  "引数": {
    "node": "数値ノード"
  },
  "戻り値": {
    "value": "読み取った数値"
  },
  "エラー": {
    "std::runtime_error": "数値として読めない、または有限でない場合"
  }
}
*/
double as_double(const Node& node) {
    double value = 0.0;
    const char* first = node.text.data();
    const char* last = first + node.text.size();
    const auto result = std::from_chars(first, last, value);
    if (result.ec != std::errc() || result.ptr != last || !std::isfinite(value)) {
        throw std::runtime_error("invalid finite number");
    }
    return value;
}

/*
{
  "責務": {
    "parse_ref": "モデル参照のJSONオブジェクトを読む"
  },
  "引数": {
    "node": "モデル参照のオブジェクト"
  },
  "戻り値": {
    "ref": "読み取ったモデル参照"
  },
  "エラー": {
    "std::runtime_error": "id・version が文字列でない場合"
  }
}
*/
best::ArtifactReference parse_ref(const Node& node) {
    best::ArtifactReference ref;
    ref.id = field(node, "id", Kind::String).text;
    ref.version = field(node, "version", Kind::String).text;
    return ref;
}

/*
{
  "責務": {
    "parse_evaluation": "評価集計のJSONオブジェクトを読む"
  },
  "引数": {
    "node": "評価集計のオブジェクト"
  },
  "戻り値": {
    "evaluation": "読み取った評価集計"
  },
  "エラー": {
    "std::runtime_error": "必須項目が欠けるか型が違う場合"
  }
}
*/
best::EvaluationSummary parse_evaluation(const Node& node) {
    best::EvaluationSummary evaluation;
    evaluation.model = parse_ref(field(node, "model", Kind::Object));
    evaluation.games = as_uint(field(node, "games", Kind::Number));
    evaluation.wins = as_uint(field(node, "wins", Kind::Number));
    evaluation.losses = as_uint(field(node, "losses", Kind::Number));
    evaluation.draws = as_uint(field(node, "draws", Kind::Number));
    evaluation.rating = as_double(field(node, "rating", Kind::Number));
    const Node& metrics = field(node, "metrics", Kind::Object);
    for (std::size_t index = 0; index < metrics.keys.size(); ++index) {
        if (metrics.values[index].kind != Kind::Number) {
            throw std::runtime_error("metric value must be a number");
        }
        evaluation.metrics[metrics.keys[index]] = as_double(metrics.values[index]);
    }
    return evaluation;
}

/*
{
  "責務": {
    "read_text_file": "上限サイズ以内のファイルを全文読み込む"
  },
  "引数": {
    "path": "読むファイル"
  },
  "戻り値": {
    "text": "ファイルの内容"
  },
  "エラー": {
    "std::runtime_error": "開けない、上限を超える、読めない場合"
  }
}
*/
std::string read_text_file(const std::filesystem::path& path) {
    // 読み込み前に大きさを検査し、上限を超えるファイルは全文を読まずに拒否する
    std::error_code size_error;
    const std::uintmax_t file_size = std::filesystem::file_size(path, size_error);
    if (size_error) {
        throw std::runtime_error("cannot open state file");
    }
    if (file_size > kMaxStateBytes) {
        throw std::runtime_error("state file exceeds the size limit");
    }
    std::ifstream input(path, std::ios::binary);
    if (!input) {
        throw std::runtime_error("cannot open state file");
    }
    std::ostringstream buffer;
    buffer << input.rdbuf();
    std::string text = buffer.str();
    if (text.size() > kMaxStateBytes) {
        throw std::runtime_error("state file exceeds the size limit");
    }
    if (input.bad()) {
        throw std::runtime_error("cannot read state file");
    }
    return text;
}

/*
{
  "責務": {
    "write_text_atomic": "一時ファイルへ書いてから置き換え、途中で壊れた文書を残さない"
  },
  "引数": {
    "path": "書き込み先", "text": "書く内容"
  },
  "副作用": [
    "親ディレクトリを作成する",
    "path + .tmp を経由して path を置き換える"
  ],
  "エラー": {
    "std::runtime_error": "書き込みや置き換えに失敗した場合"
  }
}
*/
void write_text_atomic(const std::filesystem::path& path, const std::string& text) {
    if (path.has_parent_path()) {
        std::error_code ignored;
        std::filesystem::create_directories(path.parent_path(), ignored);
    }
    std::filesystem::path temporary = path;
    temporary += ".tmp";
    {
        std::ofstream output(temporary, std::ios::binary | std::ios::trunc);
        if (!output) {
            throw std::runtime_error("cannot open temporary file");
        }
        output << text;
        output.flush();
        if (!output) {
            throw std::runtime_error("cannot write temporary file");
        }
    }
    std::error_code error;
    std::filesystem::rename(temporary, path, error);
    if (error) {
        throw std::runtime_error("cannot replace file: " + error.message());
    }
}

/*
{
  "責務": {
    "next_stage_of": "現在の段階の次の段階を返す"
  },
  "引数": {
    "stage": "現在の段階"
  },
  "戻り値": {
    "next": "次の段階（finished の次は finished）"
  }
}
*/
GenerationStage next_stage_of(GenerationStage stage) {
    switch (stage) {
    case GenerationStage::selfplay:
        return GenerationStage::train;
    case GenerationStage::train:
        return GenerationStage::candidate;
    case GenerationStage::candidate:
        return GenerationStage::evaluate;
    case GenerationStage::evaluate:
        return GenerationStage::gate;
    case GenerationStage::gate:
        return GenerationStage::promote;
    case GenerationStage::promote:
    case GenerationStage::finished:
        return GenerationStage::finished;
    }
    return GenerationStage::finished;
}

/*
{
  "責務": {
    "to_outcome": "昇格ゲートの決定種別を世代の昇格結果へ写す"
  },
  "引数": {
    "kind": "昇格ゲートの決定"
  },
  "戻り値": {
    "outcome": "世代の昇格結果"
  }
}
*/
GenerationOutcome to_outcome(best::GateDecisionKind kind) {
    switch (kind) {
    case best::GateDecisionKind::promote:
        return GenerationOutcome::promoted;
    case best::GateDecisionKind::keep_champion:
        return GenerationOutcome::kept_champion;
    case best::GateDecisionKind::needs_more_games:
        return GenerationOutcome::needs_more_games;
    }
    return GenerationOutcome::kept_champion;
}

} // namespace

std::string serialize_generation_state(const GenerationState& state) {
    std::string out = "{";
    out += "\"format\":" + json_escape(kStateFormat);
    out += ",\"version\":" + std::to_string(kStateVersion);
    out += ",\"generation\":" + std::to_string(state.generation);
    out += ",\"status\":" + json_escape(status_name(state.status));
    out += ",\"next_stage\":" + json_escape(stage_name(state.next_stage));
    out += ",\"outcome\":" + json_escape(outcome_name(state.outcome));
    out += ",\"champion\":";
    append_ref(out, state.champion);
    out += ",\"previous_champion\":";
    append_ref(out, state.previous_champion);
    out += ",\"dataset_ref\":" + json_escape(state.dataset_ref);
    out += ",\"checkpoint_id\":" + json_escape(state.checkpoint_id);
    out += ",\"candidate\":";
    if (state.candidate) {
        append_ref(out, *state.candidate);
    } else {
        out += "null";
    }
    out += ",\"champion_evaluation\":";
    if (state.champion_evaluation) {
        append_evaluation(out, *state.champion_evaluation);
    } else {
        out += "null";
    }
    out += ",\"candidate_evaluation\":";
    if (state.candidate_evaluation) {
        append_evaluation(out, *state.candidate_evaluation);
    } else {
        out += "null";
    }
    out += ",\"failure_count\":" + std::to_string(state.failure_count);
    out += ",\"error_stage\":" + json_escape(state.error_stage);
    out += ",\"error_message\":" + json_escape(state.error_message);
    out += "}";
    return out;
}

GenerationState deserialize_generation_state(std::string_view json) {
    ::kadoka::shogi::json::ParseOptions options;
    options.max_depth = kMaxDepth;
    options.max_input_bytes = kMaxStateBytes;
    Node root;
    try {
        root = ::kadoka::shogi::json::parse(json, options);
    } catch (const ::kadoka::shogi::json::ParseError& error) {
        throw std::runtime_error(std::string("invalid state JSON: ") + error.what());
    }
    if (field(root, "format", Kind::String).text != kStateFormat) {
        throw std::runtime_error("unknown state format");
    }
    if (as_uint(field(root, "version", Kind::Number)) != kStateVersion) {
        throw std::runtime_error("unsupported state version");
    }

    GenerationState state;
    state.generation = as_uint(field(root, "generation", Kind::Number));
    if (state.generation == 0) {
        throw std::runtime_error("generation must be 1 or later");
    }
    state.status = parse_status(field(root, "status", Kind::String).text);
    state.next_stage = parse_stage(field(root, "next_stage", Kind::String).text);
    state.outcome = parse_outcome(field(root, "outcome", Kind::String).text);
    state.champion = parse_ref(field(root, "champion", Kind::Object));
    state.previous_champion = parse_ref(field(root, "previous_champion", Kind::Object));
    state.dataset_ref = field(root, "dataset_ref", Kind::String).text;
    state.checkpoint_id = field(root, "checkpoint_id", Kind::String).text;

    // 任意の段階の出力は、無い時は null、ある時はオブジェクトで保存されています。
    const Node* candidate_node = root.find("candidate");
    if (candidate_node == nullptr) {
        throw std::runtime_error("missing field: candidate");
    }
    if (candidate_node->kind == Kind::Object) {
        state.candidate = parse_ref(*candidate_node);
    } else if (candidate_node->kind != Kind::Null) {
        throw std::runtime_error("candidate must be an object or null");
    }
    const Node* champion_evaluation_node = root.find("champion_evaluation");
    if (champion_evaluation_node == nullptr) {
        throw std::runtime_error("missing field: champion_evaluation");
    }
    if (champion_evaluation_node->kind == Kind::Object) {
        state.champion_evaluation = parse_evaluation(*champion_evaluation_node);
    } else if (champion_evaluation_node->kind != Kind::Null) {
        throw std::runtime_error("champion_evaluation must be an object or null");
    }
    const Node* candidate_evaluation_node = root.find("candidate_evaluation");
    if (candidate_evaluation_node == nullptr) {
        throw std::runtime_error("missing field: candidate_evaluation");
    }
    if (candidate_evaluation_node->kind == Kind::Object) {
        state.candidate_evaluation = parse_evaluation(*candidate_evaluation_node);
    } else if (candidate_evaluation_node->kind != Kind::Null) {
        throw std::runtime_error("candidate_evaluation must be an object or null");
    }
    state.failure_count = as_uint(field(root, "failure_count", Kind::Number));
    state.error_stage = field(root, "error_stage", Kind::String).text;
    state.error_message = field(root, "error_message", Kind::String).text;

    // 状態と段階の組み合わせが矛盾する文書は、再開に使わず拒否します。
    if (state.status == GenerationStatus::completed && state.next_stage != GenerationStage::finished) {
        throw std::runtime_error("completed state must be at finished stage");
    }
    if (state.status != GenerationStatus::completed && state.next_stage == GenerationStage::finished) {
        throw std::runtime_error("unfinished state must not be at finished stage");
    }
    return state;
}

OneGenerationRunner::OneGenerationRunner(RunnerConfig config, RunnerHooks hooks)
    : config_(std::move(config)), hooks_(std::move(hooks)) {
    if (config_.state_path.empty() || config_.decision_path.empty()) {
        throw std::invalid_argument("state_path and decision_path must not be empty");
    }
    if (config_.generation == 0) {
        throw std::invalid_argument("generation must be 1 or later");
    }
    if (!hooks_.selfplay || !hooks_.train || !hooks_.evaluate) {
        throw std::invalid_argument("all runner hooks must be set");
    }
}

GenerationState OneGenerationRunner::run() {
    GenerationState state;
    if (std::filesystem::exists(config_.state_path)) {
        state = deserialize_generation_state(read_text_file(config_.state_path));
        if (state.generation != config_.generation) {
            throw std::invalid_argument("saved state belongs to a different generation");
        }
        if (state.status == GenerationStatus::completed) {
            // 完了済みの世代は、フックを呼ばずに保存済みの結果を返します。
            return state;
        }
    } else {
        state.generation = config_.generation;
        state.champion = config_.initial_champion;
        state.previous_champion = config_.initial_previous_champion;
    }

    // 失敗または中断した世代は、保存済みの次の段階から再開します。
    state.status = GenerationStatus::running;
    write_text_atomic(config_.state_path, serialize_generation_state(state));

    while (state.next_stage != GenerationStage::finished) {
        try {
            execute_stage(state);
            state.next_stage = next_stage_of(state.next_stage);
            write_text_atomic(config_.state_path, serialize_generation_state(state));
        } catch (const std::exception& error) {
            // 失敗は例外ではなく状態として残し、次回は同じ段階から再開できるようにします。
            state.status = GenerationStatus::failed;
            state.failure_count += 1;
            state.error_stage = std::string(stage_name(state.next_stage));
            state.error_message = error.what();
            write_text_atomic(config_.state_path, serialize_generation_state(state));
            return state;
        }
    }

    state.status = GenerationStatus::completed;
    state.error_stage.clear();
    state.error_message.clear();
    write_text_atomic(config_.state_path, serialize_generation_state(state));
    return state;
}

void OneGenerationRunner::execute_stage(GenerationState& state) {
    const GenerationContext context{state.generation, state.champion, state.previous_champion};
    switch (state.next_stage) {
    case GenerationStage::selfplay: {
        state.dataset_ref = hooks_.selfplay(context);
        if (state.dataset_ref.empty()) {
            throw std::runtime_error("selfplay returned an empty dataset reference");
        }
        return;
    }
    case GenerationStage::train: {
        state.checkpoint_id = hooks_.train(context, state.dataset_ref);
        if (state.checkpoint_id.empty()) {
            throw std::runtime_error("train returned an empty checkpoint id");
        }
        return;
    }
    case GenerationStage::candidate: {
        // 候補のIDは世代番号から決まり、版はチェックポイント識別子にします。
        best::ArtifactReference candidate;
        candidate.id = "official-gen-" + std::to_string(state.generation);
        candidate.version = state.checkpoint_id;
        state.candidate = candidate;
        return;
    }
    case GenerationStage::evaluate: {
        if (!state.candidate) {
            throw std::runtime_error("candidate is missing at evaluate stage");
        }
        EvaluationPair pair = hooks_.evaluate(context, *state.candidate);
        state.champion_evaluation = std::move(pair.champion);
        state.candidate_evaluation = std::move(pair.candidate);
        return;
    }
    case GenerationStage::gate: {
        if (!state.champion_evaluation || !state.candidate_evaluation) {
            throw std::runtime_error("evaluation results are missing at gate stage");
        }
        best::GateInput input;
        input.champion = *state.champion_evaluation;
        input.candidate = *state.candidate_evaluation;
        input.thresholds = config_.thresholds;
        input.policy = config_.policy;
        const best::GateEvaluation evaluation = best::evaluate_champion_gate(input);
        if (!evaluation.decision) {
            std::string message = "promotion gate rejected the input:";
            for (const auto& issue : evaluation.issues) {
                message += " " + issue.message;
            }
            throw std::invalid_argument(message);
        }
        write_text_atomic(config_.decision_path, best::serialize_champion_gate_decision(*evaluation.decision));
        state.outcome = to_outcome(evaluation.decision->decision);
        return;
    }
    case GenerationStage::promote: {
        // 昇格が決まった時だけ、公式モデルを候補へ差し替えます。
        if (state.outcome == GenerationOutcome::promoted) {
            if (!state.candidate) {
                throw std::runtime_error("candidate is missing at promote stage");
            }
            state.previous_champion = state.champion;
            state.champion = *state.candidate;
        }
        return;
    }
    case GenerationStage::finished:
        return;
    }
}

} // namespace kadoka::official
