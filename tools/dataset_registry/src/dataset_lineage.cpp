#include "kadoka/dataset/dataset_lineage.hpp"

#include <algorithm>
#include <cstddef>
#include <deque>
#include <limits>
#include <set>
#include <stdexcept>
#include <tuple>
#include <utility>

namespace kadoka::dataset {
namespace {

// {
//   責務: [compute_generations: 検査済みのDAGから世代を求める],
//   処理: [1: 親の数が0のノードを起点にする] [2: 親が全て確定したノードの世代を親の最大+1にする] [3: 残りがあれば循環として拒否する],
//   引数: [nodes: 検査済みのノード集合],
//   戻り値: [generations: IDから世代への対応],
//   エラー: [循環があればstd::invalid_argument]
// }
std::map<std::string, std::uint32_t> compute_generations(std::span<const LineageNode> nodes) {
    std::map<std::string, const LineageNode*> by_id;
    std::map<std::string, std::size_t> pending;
    std::map<std::string, std::vector<std::string>> children;
    for (const auto& node : nodes) {
        by_id[node.dataset_id] = &node;
        pending[node.dataset_id] = node.parent_ids.size();
        for (const auto& parent : node.parent_ids) {
            children[parent].push_back(node.dataset_id);
        }
    }
    std::deque<std::string> ready;
    for (const auto& [id, count] : pending) {
        if (count == 0) {
            ready.push_back(id);
        }
    }
    std::map<std::string, std::uint32_t> generations;
    while (!ready.empty()) {
        const std::string current = ready.front();
        ready.pop_front();
        std::uint32_t generation = 0;
        for (const auto& parent : by_id.at(current)->parent_ids) {
            generation = std::max(generation, generations.at(parent) + 1);
        }
        generations[current] = generation;
        for (const auto& child : children[current]) {
            if (--pending.at(child) == 0) {
                ready.push_back(child);
            }
        }
    }
    if (generations.size() != nodes.size()) {
        throw std::invalid_argument("親の参照に循環があります");
    }
    return generations;
}

// {
//   責務: [pair_key: 2つのIDを辞書順に並べて漏洩の対象を一意にする],
//   処理: [1: 小さいIDを先頭にする],
//   引数: [left: 一方のID] [right: 他方のID],
//   戻り値: [pair: 辞書順に並んだ2つのID],
//   副作用: [なし]
// }
std::pair<std::string, std::string> ordered_pair(const std::string& left, const std::string& right) {
    return left < right ? std::make_pair(left, right) : std::make_pair(right, left);
}

} // namespace

bool is_valid_token(std::string_view token) noexcept {
    if (token.empty() || token.size() > 128) {
        return false;
    }
    return std::all_of(token.begin(), token.end(), [](char character) {
        return (character >= 'A' && character <= 'Z') || (character >= 'a' && character <= 'z') ||
               (character >= '0' && character <= '9') || character == '_' || character == '-';
    });
}

bool is_valid_registry_id(std::string_view id) noexcept {
    if (id.empty() || id.size() > 128 || id == "." || id == ".." || id == "con" || id == "prn" || id == "aux" ||
        id == "nul") {
        return false;
    }
    if (id.size() == 4 && (id.substr(0, 3) == "com" || id.substr(0, 3) == "lpt") && id[3] >= '1' && id[3] <= '9') {
        return false;
    }
    return std::all_of(id.begin(), id.end(), [](char character) {
        return (character >= 'a' && character <= 'z') || (character >= '0' && character <= '9') || character == '_' ||
               character == '-';
    });
}

bool is_valid_content_id(std::string_view content_id) noexcept {
    constexpr std::string_view prefix = "sha256:";
    if (content_id.size() != prefix.size() + 64 || content_id.substr(0, prefix.size()) != prefix) {
        return false;
    }
    return std::all_of(content_id.begin() + static_cast<std::ptrdiff_t>(prefix.size()), content_id.end(),
                       [](char character) {
                           return (character >= '0' && character <= '9') || (character >= 'a' && character <= 'f');
                       });
}

void validate_lineage_nodes(std::span<const LineageNode> nodes) {
    std::set<std::string> ids;
    for (const auto& node : nodes) {
        if (!is_valid_registry_id(node.dataset_id)) {
            throw std::invalid_argument("dataset_id の形式が不正です");
        }
        if (!ids.insert(node.dataset_id).second) {
            throw std::invalid_argument("dataset_id が重複しています");
        }
        if (!is_valid_content_id(node.content_id)) {
            throw std::invalid_argument("content_id は sha256: と小文字16進64桁である必要があります");
        }
        for (const auto& game_id : node.game_ids) {
            if (!is_valid_token(game_id)) {
                throw std::invalid_argument("game_id の形式が不正です");
            }
        }
        for (const auto& series_id : node.series_ids) {
            if (!is_valid_token(series_id)) {
                throw std::invalid_argument("series_id の形式が不正です");
            }
        }
    }
    for (const auto& node : nodes) {
        std::set<std::string> seen_parents;
        for (const auto& parent : node.parent_ids) {
            if (parent == node.dataset_id) {
                throw std::invalid_argument("Dataset が自分自身を親に持つことはできません");
            }
            if (!seen_parents.insert(parent).second) {
                throw std::invalid_argument("同じ親が重複しています");
            }
            if (ids.count(parent) == 0) {
                throw std::invalid_argument("親 Dataset が見つかりません");
            }
        }
    }
    static_cast<void>(compute_generations(nodes));
}

std::map<std::string, std::uint32_t> resolve_generations(std::span<const LineageNode> nodes) {
    validate_lineage_nodes(nodes);
    return compute_generations(nodes);
}

std::vector<std::string> ancestors_of(std::span<const LineageNode> nodes, const std::string& dataset_id) {
    validate_lineage_nodes(nodes);
    std::map<std::string, const LineageNode*> by_id;
    for (const auto& node : nodes) {
        by_id[node.dataset_id] = &node;
    }
    if (by_id.count(dataset_id) == 0) {
        throw std::invalid_argument("起点の Dataset が見つかりません");
    }
    std::set<std::string> seen;
    std::deque<std::string> queue{dataset_id};
    while (!queue.empty()) {
        const std::string current = queue.front();
        queue.pop_front();
        for (const auto& parent : by_id.at(current)->parent_ids) {
            if (seen.insert(parent).second) {
                queue.push_back(parent);
            }
        }
    }
    return {seen.begin(), seen.end()};
}

std::vector<LeakFinding> find_leak_findings(std::span<const LineageNode> nodes) {
    validate_lineage_nodes(nodes);
    std::vector<const LineageNode*> sorted;
    for (const auto& node : nodes) {
        sorted.push_back(&node);
    }
    std::sort(sorted.begin(), sorted.end(),
              [](const LineageNode* left, const LineageNode* right) { return left->dataset_id < right->dataset_id; });

    std::map<std::string, std::set<std::string>> ancestor_sets;
    for (const auto& node : nodes) {
        const auto ancestors = ancestors_of(nodes, node.dataset_id);
        ancestor_sets[node.dataset_id] = std::set<std::string>(ancestors.begin(), ancestors.end());
    }

    std::vector<LeakFinding> findings;
    for (std::size_t i = 0; i < sorted.size(); ++i) {
        for (std::size_t j = i + 1; j < sorted.size(); ++j) {
            const LineageNode& left = *sorted[i];
            const LineageNode& right = *sorted[j];
            // 同じ用途どうしの重複は漏洩ではないため、用途が異なる組だけを調べる。
            if (left.role == right.role) {
                continue;
            }
            const auto [first, second] = ordered_pair(left.dataset_id, right.dataset_id);
            const std::set<std::string> left_games(left.game_ids.begin(), left.game_ids.end());
            const std::set<std::string> right_games(right.game_ids.begin(), right.game_ids.end());
            for (const auto& game_id : left_games) {
                if (right_games.count(game_id) != 0) {
                    findings.push_back({"game_overlap", first, second, game_id});
                }
            }
            const std::set<std::string> left_series(left.series_ids.begin(), left.series_ids.end());
            const std::set<std::string> right_series(right.series_ids.begin(), right.series_ids.end());
            for (const auto& series_id : left_series) {
                if (right_series.count(series_id) != 0) {
                    findings.push_back({"series_overlap", first, second, series_id});
                }
            }
            if (left.content_id == right.content_id) {
                findings.push_back({"content_duplicate", first, second, left.content_id});
            }
            // 派生経路は向きを detail に残す（子>祖先）。
            if (ancestor_sets.at(right.dataset_id).count(left.dataset_id) != 0) {
                findings.push_back({"lineage_path", first, second, right.dataset_id + ">" + left.dataset_id});
            }
            if (ancestor_sets.at(left.dataset_id).count(right.dataset_id) != 0) {
                findings.push_back({"lineage_path", first, second, left.dataset_id + ">" + right.dataset_id});
            }
        }
    }
    std::sort(findings.begin(), findings.end(), [](const LeakFinding& left, const LeakFinding& right) {
        return std::tie(left.kind, left.dataset_a, left.dataset_b, left.detail) <
               std::tie(right.kind, right.dataset_a, right.dataset_b, right.detail);
    });
    return findings;
}

// {
//   責務: [check_source_quota: source別の合計件数が上限を超えていないかを検査する],
//   処理: [1: 件数を最大値で止めながら合計する] [2: 上限が指定された種類だけ比べる],
//   引数: [nodes: 検査するノード集合] [limits: source_typeから件数上限への対応],
//   戻り値: [violations: 超過した種類の一覧]
// }
std::vector<QuotaViolation> check_source_quota(std::span<const LineageNode> nodes,
                                               const std::map<std::string, std::uint64_t>& limits) {
    std::map<std::string, std::uint64_t> totals;
    for (const auto& node : nodes) {
        // 桁あふれで小さい値に戻ると上限をすり抜けるため、最大値で止める。
        auto& total = totals[node.source_type];
        total += std::min(node.record_count, std::numeric_limits<std::uint64_t>::max() - total);
    }
    std::vector<QuotaViolation> violations;
    for (const auto& [source_type, limit] : limits) {
        const auto found = totals.find(source_type);
        const std::uint64_t actual = found == totals.end() ? 0 : found->second;
        if (actual > limit) {
            violations.push_back({source_type, limit, actual});
        }
    }
    return violations;
}

std::string_view role_name(DatasetRole role) noexcept {
    switch (role) {
    case DatasetRole::training:
        return "training";
    case DatasetRole::validation:
        return "validation";
    case DatasetRole::benchmark:
        return "benchmark";
    case DatasetRole::league_eval:
        return "league_eval";
    }
    return "training";
}

} // namespace kadoka::dataset
