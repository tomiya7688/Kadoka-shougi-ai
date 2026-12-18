#include "kadoka/tree_training/source_stats.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace kadoka::tree_training {
namespace {

constexpr std::string_view kSourceStatsHeader = "KADOKA_SOURCE_STATS 1";

// {
//   責務: [require_identifier: 識別子が保存可能な形かを確かめ、違えば拒否する],
//   処理: [1: is_valid_identifier で判定する] [2: 不正なら invalid_argument を送出する],
//   引数: [value: 検証する文字列] [field: 項目名（エラー文用）],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [不正なら invalid_argument]
// }
void require_identifier(std::string_view value, std::string_view field) {
    if (!is_valid_identifier(value))
        throw std::invalid_argument(std::string(field) + " must be a non-empty identifier of [A-Za-z0-9_:.-]");
}

// {
//   責務: [parse_u64: 10進の非負整数を読む],
//   処理: [1: from_chars で全体を読む] [2: 余りや失敗があれば拒否する],
//   引数: [text: 数字列] [field: 項目名],
//   戻り値: [value: 読んだ値],
//   副作用: [なし],
//   エラー: [不正なら invalid_argument]
// }
std::uint64_t parse_u64(std::string_view text, std::string_view field) {
    std::uint64_t value = 0;
    const auto* begin = text.data();
    const auto* end = text.data() + text.size();
    const auto result = std::from_chars(begin, end, value);
    if (result.ec != std::errc{} || result.ptr != end || text.empty())
        throw std::invalid_argument("invalid integer field: " + std::string(field));
    return value;
}

} // namespace

// {
//   責務: [is_valid_identifier: 保存形式の1語として安全な識別子かを確かめる],
//   処理: [1: 空でないことを確かめる] [2: 英数字と _ : . - だけを許す],
//   引数: [value: 検証する文字列],
//   戻り値: [safe: 安全なら真],
//   副作用: [なし],
//   エラー: [なし]
// }
bool is_valid_identifier(std::string_view value) noexcept {
    if (value.empty())
        return false;
    return std::all_of(value.begin(), value.end(), [](char ch) {
        const bool alnum = (ch >= '0' && ch <= '9') || (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z');
        return alnum || ch == '_' || ch == ':' || ch == '.' || ch == '-';
    });
}

std::string_view to_string(DataSource source) noexcept {
    switch (source) {
    case DataSource::Self:
        return "self";
    case DataSource::League:
        return "league";
    case DataSource::External:
        return "external";
    case DataSource::HumanKifu:
        return "human_kifu";
    case DataSource::ImportedModel:
        return "imported_model";
    }
    return "self";
}

std::optional<DataSource> data_source_from_string(std::string_view text) noexcept {
    for (std::size_t index = 0; index < kDataSourceCount; ++index) {
        const auto source = static_cast<DataSource>(index);
        if (to_string(source) == text)
            return source;
    }
    return std::nullopt;
}

double SourceOutcomeStats::mean_value() const noexcept {
    if (visits == 0)
        return 0.0;
    const double net = static_cast<double>(wins) - static_cast<double>(losses);
    return net / static_cast<double>(visits);
}

double SourceOutcomeStats::value_variance() const noexcept {
    if (visits == 0)
        return 0.0;
    const double count = static_cast<double>(visits);
    const double mean = mean_value();
    // 勝ち・負けは価値の二乗が1、引き分けは0なので、二乗和は勝ち+負け。
    const double second_moment = static_cast<double>(wins + losses) / count;
    return std::max(0.0, second_moment - mean * mean);
}

SourceWeights all_sources_weight() noexcept {
    SourceWeights weights{};
    weights.fill(1.0);
    return weights;
}

void SourceStatsTable::add_outcome(std::string_view entry_key, DataSource source, int outcome_value) {
    require_identifier(entry_key, "entry_key");
    if (outcome_value != 1 && outcome_value != -1 && outcome_value != 0)
        throw std::invalid_argument("outcome_value must be -1, 0 or 1");

    auto found = stats_.find(entry_key);
    if (found == stats_.end())
        found = stats_.emplace(std::string(entry_key), Entry{}).first;

    SourceOutcomeStats& stats = found->second.per_source[static_cast<std::size_t>(source)];
    ++stats.visits;
    if (outcome_value > 0)
        ++stats.wins;
    else if (outcome_value < 0)
        ++stats.losses;
    else
        ++stats.draws;
}

bool SourceStatsTable::mark_game_applied(std::string_view dataset_id, std::string_view game_id) {
    require_identifier(dataset_id, "dataset_id");
    require_identifier(game_id, "game_id");
    const auto inserted = applied_.emplace(std::string(dataset_id), std::string(game_id)).second;
    return inserted;
}

std::array<SourceOutcomeStats, kDataSourceCount> SourceStatsTable::raw(std::string_view entry_key) const {
    const auto found = stats_.find(entry_key);
    if (found == stats_.end())
        return {};
    return found->second.per_source;
}

WeightedView SourceStatsTable::weighted_view(std::string_view entry_key, const SourceWeights& weights) const {
    for (const double weight : weights) {
        if (!std::isfinite(weight) || weight < 0.0)
            throw std::invalid_argument("source weight must be finite and non-negative");
    }

    WeightedView view{};
    const auto per_source = raw(entry_key);
    double weighted_visits = 0.0;
    double weighted_value_sum = 0.0;
    double weighted_square_sum = 0.0;
    for (std::size_t index = 0; index < kDataSourceCount; ++index) {
        const SourceOutcomeStats& stats = per_source[index];
        view.visits += stats.visits;
        if (stats.visits == 0)
            continue;
        const double weight = weights[index];
        const double count = static_cast<double>(stats.visits);
        const double mean = stats.mean_value();
        const double second_moment = static_cast<double>(stats.wins + stats.losses) / count;
        weighted_visits += weight * count;
        weighted_value_sum += weight * count * mean;
        weighted_square_sum += weight * count * second_moment;
    }

    view.weight_total = weighted_visits;
    if (weighted_visits > 0.0) {
        view.mean_value = weighted_value_sum / weighted_visits;
        const double second_moment = weighted_square_sum / weighted_visits;
        view.value_variance = std::max(0.0, second_moment - view.mean_value * view.mean_value);
    }
    return view;
}

std::vector<std::string> SourceStatsTable::entry_keys() const {
    std::vector<std::string> keys;
    keys.reserve(stats_.size());
    for (const auto& item : stats_)
        keys.push_back(item.first);
    return keys;
}

const std::set<std::pair<std::string, std::string>>& SourceStatsTable::applied_games() const noexcept {
    return applied_;
}

std::string SourceStatsTable::to_text() const {
    std::ostringstream output;
    output << kSourceStatsHeader << '\n';
    for (const auto& game : applied_)
        output << "APPLIED " << game.first << ' ' << game.second << '\n';
    for (const auto& item : stats_) {
        for (std::size_t index = 0; index < kDataSourceCount; ++index) {
            const SourceOutcomeStats& stats = item.second.per_source[index];
            if (stats.visits == 0)
                continue;
            output << "STAT " << item.first << ' ' << to_string(static_cast<DataSource>(index)) << ' ' << stats.visits
                   << ' ' << stats.wins << ' ' << stats.losses << ' ' << stats.draws << '\n';
        }
    }
    return output.str();
}

SourceStatsTable SourceStatsTable::from_text(std::string_view data) {
    std::istringstream input{std::string(data)};
    std::string line;
    if (!std::getline(input, line) || line != kSourceStatsHeader)
        throw std::invalid_argument("unsupported source stats header/version");

    SourceStatsTable table;
    while (std::getline(input, line)) {
        if (!line.empty() && line.back() == '\r')
            line.pop_back();
        if (line.empty())
            continue;

        std::istringstream fields(line);
        std::string kind;
        fields >> kind;
        if (kind == "APPLIED") {
            std::string dataset_id;
            std::string game_id;
            if (!(fields >> dataset_id >> game_id))
                throw std::invalid_argument("APPLIED record has wrong field count");
            if (!table.mark_game_applied(dataset_id, game_id))
                throw std::invalid_argument("duplicate APPLIED record");
        } else if (kind == "STAT") {
            std::string key;
            std::string source_text;
            std::string visits_text;
            std::string wins_text;
            std::string losses_text;
            std::string draws_text;
            std::string extra;
            if (!(fields >> key >> source_text >> visits_text >> wins_text >> losses_text >> draws_text) ||
                (fields >> extra))
                throw std::invalid_argument("STAT record has wrong field count");
            const auto source = data_source_from_string(source_text);
            if (!source.has_value())
                throw std::invalid_argument("unknown data source: " + source_text);
            require_identifier(key, "entry_key");

            const std::uint64_t visits = parse_u64(visits_text, "visits");
            const std::uint64_t wins = parse_u64(wins_text, "wins");
            const std::uint64_t losses = parse_u64(losses_text, "losses");
            const std::uint64_t draws = parse_u64(draws_text, "draws");
            if (wins + losses + draws != visits)
                throw std::invalid_argument("STAT outcome counts must sum to visits");

            auto found = table.stats_.find(key);
            if (found == table.stats_.end())
                found = table.stats_.emplace(key, Entry{}).first;
            SourceOutcomeStats& slot = found->second.per_source[static_cast<std::size_t>(*source)];
            if (slot.visits != 0)
                throw std::invalid_argument("duplicate STAT record");
            slot = SourceOutcomeStats{visits, wins, losses, draws};
        } else {
            throw std::invalid_argument("unknown source stats record type");
        }
    }
    return table;
}

} // namespace kadoka::tree_training
