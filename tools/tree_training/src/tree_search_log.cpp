#include "kadoka/tree_training/tree_search_log.hpp"

#include "kadoka/position.hpp"
#include "kadoka/tree_training/negai_package.hpp"
#include "kadoka/usi.hpp"

#include <cstdio>
#include <fstream>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace kadoka::tree_training {

namespace {

using kadoka::shogi::Move;
using kadoka::shogi::Position;

// {
//   責務: [json_text: 識別子や形式名を JSON の文字列にする（英数字と記号のみを前提とする）],
//   処理: [1: 引用符で囲む] [2: 引用符と反斜線を退避する],
//   引数: [text: 文字列],
//   戻り値: [json: JSON の文字列リテラル],
//   副作用: [なし],
//   エラー: [なし]
// }
std::string json_text(std::string_view text) {
    std::string out = "\"";
    for (const char character : text) {
        if (character == '"' || character == '\\')
            out.push_back('\\');
        out.push_back(character);
    }
    out.push_back('"');
    return out;
}

// {
//   責務: [json_number: 実数を、固定の桁数の JSON の数値文字列にする],
//   処理: [1: 小数9桁で書式化する],
//   引数: [value: 実数（有限値）],
//   戻り値: [text: 数値の文字列],
//   副作用: [なし],
//   エラー: [なし]
// }
std::string json_number(double value) {
    char buffer[64];
    std::snprintf(buffer, sizeof(buffer), "%.9f", value);
    return std::string(buffer);
}

} // namespace

SearchLogEntry build_search_log_entry(const TreeTrainingBaseModel& model, std::string_view position_sfen,
                                      const SourceWeights& weights, std::uint64_t visit_budget) {
    SearchLogEntry entry;
    entry.position_sfen = std::string(position_sfen);
    entry.visit_budget = visit_budget;

    const std::vector<EdgeView> views = model.child_views(position_sfen, weights);
    double value_sum = 0.0;
    for (const EdgeView& view : views) {
        entry.root_visits += view.visits;
        value_sum += view.mean_value * static_cast<double>(view.visits);
    }

    std::uint64_t top_visits = 0;
    for (const EdgeView& view : views) {
        SearchLogChild child;
        child.move_usi = view.move_usi;
        child.visits = view.visits;
        child.visit_share =
            entry.root_visits == 0 ? 0.0 : static_cast<double>(view.visits) / static_cast<double>(entry.root_visits);
        child.mean_value = view.mean_value;
        if (view.visits > top_visits)
            top_visits = view.visits;
        entry.children.push_back(child);
    }

    if (entry.root_visits > 0) {
        entry.root_value = value_sum / static_cast<double>(entry.root_visits);
        entry.confidence = static_cast<double>(top_visits) / static_cast<double>(entry.root_visits);
    }

    if (views.empty())
        entry.stop_reason = "no_children";
    else if (entry.root_visits >= visit_budget)
        entry.stop_reason = "budget_exhausted";
    else
        entry.stop_reason = "tree_exhausted";
    return entry;
}

std::vector<SearchLogEntry> collect_search_logs(const TreeTrainingBaseModel& model,
                                                const std::vector<GameRecord>& games, const SourceWeights& weights,
                                                std::uint64_t visit_budget, std::size_t max_entries) {
    std::vector<SearchLogEntry> entries;
    for (const GameRecord& game : games) {
        if (entries.size() >= max_entries)
            break;
        Position position = Position::startpos();
        for (const std::string& usi : game.moves_usi) {
            if (entries.size() >= max_entries)
                break;
            entries.push_back(build_search_log_entry(model, position.to_sfen(), weights, visit_budget));
            const std::optional<Move> move = kadoka::shogi::move_from_usi(position, usi);
            if (!move)
                throw std::invalid_argument("illegal or malformed move in search log game");
            position = position.after_move(*move);
        }
    }
    return entries;
}

std::string search_log_entry_to_json(const SearchLogEntry& entry) {
    std::string line =
        "{\"format\":" + json_text(kSearchLogFormat) + ",\"version\":" + std::to_string(kSearchLogVersion) +
        ",\"position\":" + json_text(entry.position_sfen) + ",\"visit_budget\":" + std::to_string(entry.visit_budget) +
        ",\"root_visits\":" + std::to_string(entry.root_visits) + ",\"root_value\":" + json_number(entry.root_value) +
        ",\"confidence\":" + json_number(entry.confidence) + ",\"stop_reason\":" + json_text(entry.stop_reason) +
        ",\"children\":[";
    for (std::size_t index = 0; index < entry.children.size(); ++index) {
        const SearchLogChild& child = entry.children[index];
        if (index > 0)
            line += ",";
        line += "{\"move\":" + json_text(child.move_usi) + ",\"visits\":" + std::to_string(child.visits) +
                ",\"visit_share\":" + json_number(child.visit_share) +
                ",\"mean_value\":" + json_number(child.mean_value) + "}";
    }
    line += "]}";
    return line;
}

void write_search_logs(const std::filesystem::path& file, const std::vector<SearchLogEntry>& entries) {
    if (file.has_parent_path())
        std::filesystem::create_directories(file.parent_path());
    std::ofstream output(file, std::ios::binary | std::ios::trunc);
    if (!output)
        throw std::runtime_error("cannot open search log file");
    for (const SearchLogEntry& entry : entries)
        output << search_log_entry_to_json(entry) << '\n';
    if (!output)
        throw std::runtime_error("cannot write search log file");
}

void register_search_log_dataset(kadoka::dataset::DatasetRegistry& registry, const SearchLogDatasetSpec& spec) {
    kadoka::dataset::DatasetMetadata metadata;
    metadata.dataset_id = spec.dataset_id;
    // 探索ログは自己対局の局面から作るため、登録の種類は self_play にする。
    metadata.source_type = "self_play";
    metadata.generator_model_id = std::string(kNegaiNoTaijuModelId);
    metadata.generator_model_version = spec.generator_model_version;
    metadata.search_config_hash = spec.search_config_hash;
    metadata.training_config_hash = spec.training_config_hash;
    metadata.created_at = spec.created_at;
    metadata.license = spec.license;
    metadata.role = kadoka::dataset::DatasetRole::training;
    if (!registry.add(metadata))
        throw std::invalid_argument("search log dataset registration was rejected");
}

void check_recipe_dataset_references(const kadoka::shogi::training::OfficialTrainingRecipe& recipe,
                                     const kadoka::dataset::DatasetRegistry& registry) {
    for (const auto& dataset : recipe.datasets) {
        if (!registry.get(dataset.dataset_id))
            throw std::invalid_argument("recipe references unknown dataset: " + dataset.dataset_id);
    }
}

} // namespace kadoka::tree_training
