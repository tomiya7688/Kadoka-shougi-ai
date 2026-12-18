#include "kadoka/tree_training/negai_package.hpp"

#include "kadoka/tree/pure_tree.hpp"

#include <cmath>
#include <fstream>
#include <iomanip>
#include <locale>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace kadoka::tree_training {
namespace {

constexpr int kPackageSchemaVersion = 1;

// {
//   責務: [json_string: 文字列をJSONの文字列リテラルにする],
//   処理: [1: 引用符と円記号を退避する] [2: 制御文字を \u 形式にする],
//   引数: [text: 変換する文字列],
//   戻り値: [literal: 引用符つきのJSON文字列],
//   副作用: [なし],
//   エラー: [なし]
// }
std::string json_string(std::string_view text) {
    std::string out = "\"";
    for (const char ch : text) {
        const auto byte = static_cast<unsigned char>(ch);
        if (ch == '"')
            out += "\\\"";
        else if (ch == '\\')
            out += "\\\\";
        else if (byte < 0x20) {
            std::ostringstream escaped;
            escaped << "\\u" << std::hex << std::setw(4) << std::setfill('0') << static_cast<int>(byte);
            out += escaped.str();
        } else
            out += ch;
    }
    out += '"';
    return out;
}

// {
//   責務: [json_number: 有限な実数をJSONの数値にする（精度を失わない形式）],
//   処理: [1: C ロケールで17桁の有効数字で書く],
//   引数: [value: 有限な実数],
//   戻り値: [literal: 数値の文字列],
//   副作用: [なし],
//   エラー: [なし]
// }
std::string json_number(double value) {
    std::ostringstream out;
    out.imbue(std::locale::classic());
    out << std::setprecision(17) << value;
    return out.str();
}

// {
//   責務: [json_string_array: 文字列の列をJSONの配列にする],
//   処理: [1: 各要素を json_string で囲み、カンマで連結する],
//   引数: [items: 文字列の列],
//   戻り値: [literal: JSON配列],
//   副作用: [なし],
//   エラー: [なし]
// }
std::string json_string_array(const std::vector<std::string>& items) {
    std::string out = "[";
    for (std::size_t index = 0; index < items.size(); ++index) {
        if (index != 0)
            out += ", ";
        out += json_string(items[index]);
    }
    out += "]";
    return out;
}

// {
//   責務: [write_text_file: 文字列をファイルへ書く],
//   処理: [1: 出力ファイルを開く] [2: 内容を書く] [3: 失敗を例外にする],
//   引数: [path: 出力先] [content: 書く内容],
//   戻り値: [なし],
//   副作用: [ファイルを上書きする],
//   エラー: [開けない・書けない場合は runtime_error]
// }
void write_text_file(const std::filesystem::path& path, const std::string& content) {
    std::ofstream output(path, std::ios::binary | std::ios::trunc);
    if (!output)
        throw std::runtime_error("failed to open package file: " + path.string());
    output << content;
    if (!output)
        throw std::runtime_error("failed to write package file: " + path.string());
}

// {
//   責務: [read_text_file: ファイル全体を文字列として読む],
//   処理: [1: 読み込みで開く] [2: 全体を読む] [3: 失敗を例外にする],
//   引数: [path: 入力元],
//   戻り値: [content: ファイル全体],
//   副作用: [なし],
//   エラー: [開けない場合は runtime_error]
// }
std::string read_text_file(const std::filesystem::path& path) {
    std::ifstream input(path, std::ios::binary);
    if (!input)
        throw std::runtime_error("failed to open package file: " + path.string());
    std::ostringstream content;
    content << input.rdbuf();
    return content.str();
}

} // namespace

void write_negai_package(const std::filesystem::path& directory, const TreeTrainingBaseModel& model,
                         const NegaiPackageSpec& spec) {
    if (!std::isfinite(spec.uct_exploration) || spec.uct_exploration < 0.0)
        throw std::invalid_argument("uct_exploration must be finite and non-negative");
    if (!std::isfinite(spec.puct_exploration) || spec.puct_exploration < 0.0)
        throw std::invalid_argument("puct_exploration must be finite and non-negative");

    std::filesystem::create_directories(directory);

    const std::vector<std::string> dataset_ids = model.dataset_ids();
    const std::size_t learned_games = model.stats().applied_games().size();

    write_text_file(directory / "tree.dat", kadoka::shogi::tree::serialize_pure_tree(model.export_pure_tree()));
    write_text_file(directory / "source_stats.dat", model.stats().to_text());

    write_text_file(directory / "search_config.json", "{\n"
                                                      "  \"schema_version\": " +
                                                          std::to_string(kPackageSchemaVersion) +
                                                          ",\n"
                                                          "  \"reference\": \"uct\",\n"
                                                          "  \"extension\": \"puct\",\n"
                                                          "  \"uct_exploration\": " +
                                                          json_number(spec.uct_exploration) +
                                                          ",\n"
                                                          "  \"puct_exploration\": " +
                                                          json_number(spec.puct_exploration) +
                                                          "\n"
                                                          "}\n");

    // 自動チューニングは未実行。状態を「未実行」と明記し、試行履歴は空にする。
    // 自動チューニングの結果（tuning_state_json）があれば、それを書く。無ければ「未実行」。
    if (!spec.tuning_state_json.empty()) {
        write_text_file(directory / "tuning_state.json", spec.tuning_state_json);
    } else {
        write_text_file(directory / "tuning_state.json", "{\n"
                                                         "  \"schema_version\": " +
                                                             std::to_string(kPackageSchemaVersion) +
                                                             ",\n"
                                                             "  \"status\": \"not_run\",\n"
                                                             "  \"generation\": 0,\n"
                                                             "  \"optimizer\": null,\n"
                                                             "  \"trials\": []\n"
                                                             "}\n");
    }

    write_text_file(directory / "training_recipe.json", "{\n"
                                                        "  \"schema_version\": " +
                                                            std::to_string(kPackageSchemaVersion) +
                                                            ",\n"
                                                            "  \"recipe_id\": " +
                                                            json_string(spec.recipe_id) +
                                                            ",\n"
                                                            "  \"self_play_config_hash\": " +
                                                            json_string(spec.self_play_config_hash) +
                                                            ",\n"
                                                            "  \"dataset_ids\": " +
                                                            json_string_array(dataset_ids) +
                                                            "\n"
                                                            "}\n");

    // 評価セットによる評価はまだ実行していない。結果の欄は空の配列で残す。
    // 評価結果（evaluation_json）があれば、それを書く。無ければ「未評価」。
    if (!spec.evaluation_json.empty()) {
        write_text_file(directory / "evaluation.json", spec.evaluation_json);
    } else {
        write_text_file(directory / "evaluation.json", "{\n"
                                                       "  \"schema_version\": " +
                                                           std::to_string(kPackageSchemaVersion) +
                                                           ",\n"
                                                           "  \"status\": \"not_evaluated\",\n"
                                                           "  \"results\": []\n"
                                                           "}\n");
    }

    write_text_file(directory / "metadata.json",
                    "{\n"
                    "  \"schema_version\": " +
                        std::to_string(kPackageSchemaVersion) +
                        ",\n"
                        "  \"model_id\": " +
                        json_string(kNegaiNoTaijuModelId) +
                        ",\n"
                        "  \"architecture\": \"TunedTreeModel\",\n"
                        "  \"training_base\": \"TreeTrainingBaseModel\",\n"
                        "  \"self_play_policy\": " +
                        json_string(self_play_policy_name()) +
                        ",\n"
                        "  \"self_play_config_hash\": " +
                        json_string(spec.self_play_config_hash) +
                        ",\n"
                        "  \"recipe_id\": " +
                        json_string(spec.recipe_id) +
                        ",\n"
                        "  \"node_count\": " +
                        std::to_string(model.node_count()) +
                        ",\n"
                        "  \"edge_count\": " +
                        std::to_string(model.edge_count()) +
                        ",\n"
                        "  \"learned_games\": " +
                        std::to_string(learned_games) +
                        ",\n"
                        "  \"dataset_ids\": " +
                        json_string_array(dataset_ids) +
                        ",\n"
                        "  \"files\": [\"metadata.json\", \"tree.dat\", \"source_stats.dat\", \"search_config.json\", "
                        "\"tuning_state.json\", \"training_recipe.json\", \"evaluation.json\"]\n"
                        "}\n");
}

TreeTrainingBaseModel load_negai_model(const std::filesystem::path& directory) {
    const kadoka::shogi::tree::PureTree tree = kadoka::shogi::tree::load_pure_tree(directory / "tree.dat");
    SourceStatsTable stats = SourceStatsTable::from_text(read_text_file(directory / "source_stats.dat"));
    return TreeTrainingBaseModel::restore(tree, std::move(stats));
}

} // namespace kadoka::tree_training
