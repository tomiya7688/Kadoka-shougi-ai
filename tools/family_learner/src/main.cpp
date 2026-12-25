// 系統別の学習器のCLI。一覧（--list）と学習（--learner と --model）。Issue #211。
// 出力は1行のJSON。失敗は {"error": "..."} と終了コード 1（ADR-0003 の形）。

#include "kadoka/training/family_learner.hpp"

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <optional>
#include <sstream>
#include <stdexcept>

namespace {

namespace training = ::kadoka::shogi::training;
namespace ai = ::kadoka::ai_technique;

/*
{
  "責務": { "json_string": "文字列を JSON の文字列にする" },
  "引数": { "text": "UTF-8 の文字列" },
  "戻り値": { "json": "引用符つきの文字列" }
}
*/
std::string json_string(const std::string& text) {
    std::string out = "\"";
    for (const char c : text) {
        if (c == '"' || c == '\\') {
            out += '\\';
            out += c;
        } else if (static_cast<unsigned char>(c) < 0x20) {
            char buffer[8];
            std::snprintf(buffer, sizeof buffer, "\\u%04x", static_cast<unsigned>(c));
            out += buffer;
        } else {
            out += c;
        }
    }
    return out + "\"";
}

/*
{
  "責務": { "list_json": "registry に登録した学習器の一覧を JSON にする" },
  "引数": {},
  "戻り値": { "json": "learners の配列（id、family、name、hyperparameters）" }
}
*/
std::string list_json() {
    training::TrainingTemplateRegistry registry;
    training::register_learner_training_templates(registry);
    std::ostringstream out;
    out.precision(17);
    out << "{\"learners\":[";
    bool first = true;
    for (const ai::LearningFamily family : ai::kLearningFamilies) {
        const auto tmpl = registry.find(training::learner_template_id(family), 1);
        out << (first ? "" : ",") << "{\"id\":" << json_string(tmpl->template_id)
            << ",\"family\":" << json_string(std::string(ai::learning_family_name(family)))
            << ",\"name\":" << json_string(tmpl->display_name) << ",\"hyperparameters\":[";
        first = false;
        for (std::size_t i = 0; i < tmpl->hyperparameters.size(); ++i) {
            const auto& h = tmpl->hyperparameters[i];
            out << (i == 0 ? "" : ",") << "{\"name\":" << json_string(h.name) << ",\"minimum\":" << h.minimum
                << ",\"maximum\":" << h.maximum << ",\"default\":" << h.default_value
                << ",\"integer\":" << (h.integer ? "true" : "false") << "}";
        }
        out << "]}";
    }
    out << "]}";
    return out.str();
}

/*
{
  "責務": { "train": "引数に従って学習し、モデルを保存して結果の JSON を返す" },
  "処理": [
    "--resume なら保存済みモデルを読み、系統・周回数以外の設定・種の一致を確かめる",
    "そうでなければ既存ファイルを上書きしない",
    "一時ファイルへ書いてから改名する"
  ],
  "引数": { "args": "--list 以外の引数" },
  "戻り値": { "json": "学習結果" },
  "エラー": { "std::exception": "引数・データ・モデルの不正、書き込み失敗" }
}
*/
std::string train(const std::vector<std::string>& args) {
    std::string learner, model_path, data_path, dataset_version;
    std::map<std::string, double> overrides;
    std::optional<std::uint64_t> seed;
    bool resume = false;
    for (std::size_t i = 0; i < args.size(); ++i) {
        const std::string& key = args[i];
        if (key == "--resume") {
            resume = true;
            continue;
        }
        if (i + 1 >= args.size())
            throw std::invalid_argument("引数の値がありません: " + key);
        const std::string& value = args[++i];
        if (key == "--learner") {
            learner = value;
        } else if (key == "--model") {
            model_path = value;
        } else if (key == "--data") {
            data_path = value;
        } else if (key == "--dataset-version") {
            dataset_version = value;
        } else if (key == "--seed") {
            std::size_t used = 0;
            if (value.empty() || value.find_first_not_of("0123456789") != std::string::npos)
                throw std::invalid_argument("--seed は0以上の整数です");
            seed = std::stoull(value, &used);
        } else if (key == "--param") {
            const std::size_t equal = value.find('=');
            std::size_t used = 0;
            if (equal == std::string::npos || equal + 1 == value.size())
                throw std::invalid_argument("--param は 名前=値 です");
            const std::string number = value.substr(equal + 1);
            const double parsed = std::stod(number, &used);
            if (used != number.size())
                throw std::invalid_argument("--param の値が数値ではありません: " + value);
            overrides[value.substr(0, equal)] = parsed;
        } else {
            throw std::invalid_argument("未知の引数です: " + key);
        }
    }
    const auto family = ai::learning_family_from_name(learner);
    if (!family)
        throw std::invalid_argument("未知の学習器です: " + learner);
    if (model_path.empty())
        throw std::invalid_argument("--model が必要です");

    // 合成データは版を省略でき、内容から版を作る。実データの版は呼び出し側が指定する（出所の記録）。
    std::vector<training::LearnerRecord> records;
    if (data_path.empty()) {
        records = training::synthetic_learner_records();
        if (dataset_version.empty())
            dataset_version = training::content_dataset_version(records);
    } else {
        if (dataset_version.empty())
            throw std::invalid_argument("--data を指定する時は --dataset-version が必要です");
        std::ifstream in(data_path, std::ios::binary);
        if (!in)
            throw std::runtime_error("学習データを開けません");
        records = training::read_learner_records(in);
    }

    // 指定されていない調整対象（学習率など）は、学習データの検証損失で選ぶ
    const training::TuningResult tuning = training::tune_parameters(*family, overrides, records, seed.value_or(0));
    for (const auto& [name, value] : tuning.values)
        overrides.emplace(name, value);
    training::LearnerModel model = training::make_learner_model(*family, overrides, seed.value_or(0));
    if (resume) {
        std::ifstream in(model_path, std::ios::binary);
        if (!in)
            throw std::runtime_error("再開するモデルを開けません");
        training::LearnerModel saved = training::load_learner_model(in);
        auto saved_parameters = saved.parameters;
        auto parameters = model.parameters;
        saved_parameters.erase("epochs");
        parameters.erase("epochs");
        if (saved.family != *family || saved_parameters != parameters || (seed && *seed != saved.seed))
            throw std::runtime_error("保存済みモデルと学習器・パラメータ・種が一致しません");
        saved.parameters = model.parameters;
        model = std::move(saved);
    } else if (std::filesystem::exists(model_path)) {
        throw std::runtime_error("同じ名前のモデルがあります。続きから学習する場合は再開を指定します");
    }

    const training::LearnerReport report = training::train_learner(model, records, dataset_version);
    const std::string temporary = model_path + ".tmp";
    {
        std::ofstream out(temporary, std::ios::binary | std::ios::trunc);
        if (!out)
            throw std::runtime_error("モデルを書き出せません");
        training::save_learner_model(model, out);
        out.close();
        if (!out)
            throw std::runtime_error("モデルを書き出せません");
    }
    std::filesystem::rename(temporary, model_path);

    std::ostringstream out;
    out.precision(17);
    out << "{\"learner\":" << json_string(learner) << ",\"model\":" << json_string(model_path)
        << ",\"records\":" << report.records << ",\"updates\":" << report.updates
        << ",\"epochs_done\":" << model.epochs_done << ",\"dataset_version\":" << json_string(dataset_version)
        << ",\"tuned\":{";
    bool first = true;
    for (const auto& [name, value] : tuning.values) {
        out << (first ? "" : ",") << json_string(name) << ":" << value;
        first = false;
    }
    out << "},\"validation_episodes\":" << tuning.validation_episodes << ",\"metrics\":{";
    first = true;
    for (const auto& [name, value] : report.metrics) {
        out << (first ? "" : ",") << json_string(name) << ":" << value;
        first = false;
    }
    out << "}}";
    return out.str();
}

} // namespace

/*
{
  "責務": { "main": "--list なら一覧、そうでなければ学習を実行する" },
  "引数": { "argc": "引数の数", "argv": "引数" },
  "戻り値": { "code": "成功 0、失敗 1" }
}
*/
int main(int argc, char** argv) {
    try {
        const std::vector<std::string> args(argv + 1, argv + argc);
        std::cout << (args.size() == 1 && args[0] == "--list" ? list_json() : train(args)) << '\n';
        return 0;
    } catch (const std::exception& error) {
        std::cout << "{\"error\":" << json_string(error.what()) << "}\n";
        return 1;
    }
}
