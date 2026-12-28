#include "kadoka/distill/teacher_dataset.hpp"

#include "kadoka/json/json_document.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <initializer_list>
#include <map>
#include <set>
#include <stdexcept>
#include <string_view>
#include <system_error>
#include <utility>

namespace kadoka::distill {

namespace {

namespace json = kadoka::shogi::json;

// 教師データの書式の識別子。
constexpr std::string_view kSchema = "kadoka-privileged-teacher-v1";

/* {
  "責務": { "require_keys": "Object が指定のキーだけを過不足なく持つか検査する" },
  "処理": ["1: Object か検査する", "2: キーの数と各キーの存在を検査する"],
  "引数": { "node": "検査する値", "keys": "必要なキー" },
  "戻り値": {},
  "エラー": { "std::invalid_argument": "Object でない、またはキーが過不足" },
  "副作用": "なし",
  "補足": ["未知のキーを許すと、将来情報が気付かれずに入り込むため拒否する"]
} */
void require_keys(const json::Node& node, std::initializer_list<std::string_view> keys) {
    if (node.kind != json::Kind::Object || node.keys.size() != keys.size())
        throw std::invalid_argument("キーの過不足があります");
    for (const auto key : keys) {
        if (node.find(key) == nullptr)
            throw std::invalid_argument("キーがありません: " + std::string(key));
    }
}

/* {
  "責務": { "as_string": "JSON 値を空でない文字列として取り出す" },
  "引数": { "node": "値" },
  "戻り値": { "text": "文字列" },
  "エラー": { "std::invalid_argument": "文字列でない、または空" }
} */
const std::string& as_string(const json::Node& node) {
    if (node.kind != json::Kind::String || node.text.empty())
        throw std::invalid_argument("空でない文字列が必要です");
    return node.text;
}

/* {
  "責務": { "as_number": "JSON 値を有限の実数として取り出す" },
  "引数": { "node": "値" },
  "戻り値": { "value": "実数" },
  "エラー": { "std::invalid_argument": "数値でない、または範囲外" }
} */
double as_number(const json::Node& node) {
    if (node.kind != json::Kind::Number)
        throw std::invalid_argument("数値が必要です");
    double value = 0.0;
    const auto result = std::from_chars(node.text.data(), node.text.data() + node.text.size(), value);
    if (result.ec != std::errc{} || !std::isfinite(value))
        throw std::invalid_argument("数値が範囲外です: " + node.text);
    return value;
}

/* {
  "責務": { "as_array": "JSON 値が配列であることを確認して要素を返す" },
  "引数": { "node": "値" },
  "戻り値": { "values": "配列の要素" },
  "エラー": { "std::invalid_argument": "配列でない" }
} */
const std::vector<json::Node>& as_array(const json::Node& node) {
    if (node.kind != json::Kind::Array)
        throw std::invalid_argument("配列が必要です");
    return node.values;
}

/* {
  "責務": { "parse_record": "教師データの1行を検査済みの記録にする" },
  "処理": ["1: 解析してキーと schema を検査する", "2: 項目・出所・分布を取り出す", "3: make_distill_sample で検査する"],
  "引数": { "line": "1行分の JSON" },
  "戻り値": { "record": "検査済みの記録" },
  "エラー": { "std::invalid_argument": "形式か値が不正", "std::runtime_error": "混入がある" }
} */
TeacherRecord parse_record(const std::string& line) {
    json::Node root;
    try {
        root = json::parse(line);
    } catch (const json::ParseError& error) {
        throw std::invalid_argument(error.what());
    }
    require_keys(root, {"schema", "sample_id", "game_id", "split", "teacher_id", "fields", "privileged_fields",
                        "probabilities"});
    if (as_string(*root.find("schema")) != kSchema)
        throw std::invalid_argument("schema が未対応です");

    TeacherRecord record;
    record.game_id = as_string(*root.find("game_id"));
    const std::string& split = as_string(*root.find("split"));
    if (split != "train" && split != "eval")
        throw std::invalid_argument("split は train か eval です");
    record.split = split == "train" ? DataSplit::train : DataSplit::eval;

    std::vector<FeatureField> fields;
    for (const auto& item : as_array(*root.find("fields"))) {
        require_keys(item, {"name", "scope", "value"});
        const std::string& scope = as_string(*item.find("scope"));
        if (scope != "observable" && scope != "privileged")
            throw std::invalid_argument("scope は observable か privileged です");
        fields.push_back({as_string(*item.find("name")),
                          scope == "observable" ? InformationScope::observable : InformationScope::privileged});
        record.teacher_values.push_back(as_number(*item.find("value")));
    }

    const std::string& sample_id = as_string(*root.find("sample_id"));
    TeacherTarget target;
    target.sample_id = sample_id;
    target.provenance.teacher_id = as_string(*root.find("teacher_id"));
    for (const auto& item : as_array(*root.find("privileged_fields")))
        target.provenance.privileged_fields.push_back(as_string(item));
    for (const auto& item : as_array(*root.find("probabilities")))
        target.probabilities.push_back(as_number(item));
    record.sample = make_distill_sample(sample_id, std::move(fields), std::move(target));
    return record;
}

/* {
  "責務": { "same_fields": "2つの項目一覧の名前・範囲・並びが同じか判定する" },
  "引数": { "left": "一覧", "right": "一覧" },
  "戻り値": { "same": "同じなら true" }
} */
bool same_fields(const std::vector<FeatureField>& left, const std::vector<FeatureField>& right) {
    return std::equal(
        left.begin(), left.end(), right.begin(), right.end(),
        [](const FeatureField& a, const FeatureField& b) { return a.name == b.name && a.scope == b.scope; });
}

} // namespace

// 行ごとに検査し、行をまたぐ不整合（項目の範囲の揺れ、分割の漏れ）も拒否する。
TeacherDataset load_teacher_jsonl(std::istream& input) {
    TeacherDataset dataset;
    std::set<std::string> sample_ids;
    std::map<std::string, DataSplit> game_splits;
    std::string line;
    std::size_t line_number = 0;
    while (std::getline(input, line)) {
        ++line_number;
        if (line.find_first_not_of(" \t\r") == std::string::npos)
            continue;
        const std::string where = "教師データ " + std::to_string(line_number) + " 行目: ";
        try {
            TeacherRecord record = parse_record(line);
            if (!dataset.records.empty()) {
                const auto& first = dataset.records.front().sample;
                if (!same_fields(first.teacher_fields, record.sample.teacher_fields))
                    throw std::invalid_argument("項目の名前・範囲・並びが先頭行と違います");
                if (first.target.probabilities.size() != record.sample.target.probabilities.size())
                    throw std::invalid_argument("候補数が先頭行と違います");
            }
            if (!sample_ids.insert(record.sample.sample_id).second)
                throw std::invalid_argument("sample_id が重複しています");
            const auto [position, inserted] = game_splits.emplace(record.game_id, record.split);
            if (!inserted && position->second != record.split)
                throw std::invalid_argument("game_id が train と eval にまたがっています: " + record.game_id);
            dataset.records.push_back(std::move(record));
        } catch (const std::invalid_argument& error) {
            throw std::invalid_argument(where + error.what());
        } catch (const std::runtime_error& error) {
            throw std::runtime_error(where + error.what());
        }
    }
    if (input.bad())
        throw std::runtime_error("教師データの読み込みに失敗しました");
    if (dataset.records.empty())
        throw std::invalid_argument("教師データに記録がありません");

    const auto& first = dataset.records.front().sample;
    for (const auto& field : first.teacher_fields) {
        if (field.scope == InformationScope::observable)
            dataset.schema.feature_names.push_back(field.name);
        else
            dataset.schema.forbidden_names.push_back(field.name);
    }
    if (dataset.schema.feature_names.empty())
        throw std::invalid_argument("生徒が使える観測可能な項目がありません");
    dataset.schema.action_count = first.target.probabilities.size();
    return dataset;
}

// 学習時専用の値は写さない。
std::vector<StudentExample> student_examples(const TeacherDataset& dataset, const DataSplit split) {
    std::vector<StudentExample> examples;
    for (const auto& record : dataset.records) {
        if (record.split != split)
            continue;
        StudentExample example{record.sample.sample_id, {}, record.sample.target.probabilities};
        for (std::size_t index = 0; index < record.sample.teacher_fields.size(); ++index) {
            if (record.sample.teacher_fields[index].scope == InformationScope::observable)
                example.features.push_back(record.teacher_values.at(index));
        }
        examples.push_back(std::move(example));
    }
    return examples;
}

// 混入を最優先で報告し、その後に項目の過不足を検査する。
std::vector<double> make_deploy_features(const StudentSchema& schema, const std::span<const NamedValue> observation) {
    std::map<std::string, double> values;
    for (const auto& item : observation) {
        if (std::find(schema.forbidden_names.begin(), schema.forbidden_names.end(), item.name) !=
            schema.forbidden_names.end())
            throw std::runtime_error("配備時の観測に学習時専用の項目が混入しています: " + item.name);
    }
    for (const auto& item : observation) {
        if (std::find(schema.feature_names.begin(), schema.feature_names.end(), item.name) ==
            schema.feature_names.end())
            throw std::invalid_argument("未知の項目です: " + item.name);
        if (!std::isfinite(item.value))
            throw std::invalid_argument("値が有限ではありません: " + item.name);
        if (!values.emplace(item.name, item.value).second)
            throw std::invalid_argument("項目が重複しています: " + item.name);
    }
    std::vector<double> features;
    for (const auto& name : schema.feature_names) {
        const auto found = values.find(name);
        if (found == values.end())
            throw std::invalid_argument("項目が不足しています: " + name);
        features.push_back(found->second);
    }
    return features;
}

// 評価は生徒の推論と生徒用の例だけを使う。
double mean_distill_loss(const std::span<const StudentExample> examples, const StudentPredictor& predict) {
    if (examples.empty() || !predict)
        throw std::invalid_argument("評価の例か生徒の推論がありません");
    double total = 0.0;
    for (const auto& example : examples)
        total += distill_kl_loss(example.target, predict(example.features));
    return total / static_cast<double>(examples.size());
}

} // namespace kadoka::distill
