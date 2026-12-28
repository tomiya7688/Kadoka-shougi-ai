#include "kadoka/memo/memo_archive.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <utility>

namespace kadoka::memo {

namespace {

/* {"責務": "splitmix64: seed から決定的な64bit値の列を作る（処理系に依存しない抽選のため std の分布を使わない）", "引数": {"state": "内部状態（更新される）"}, "戻り値": "次の64bit値", "副作用": "state を更新する"} */
std::uint64_t splitmix64(std::uint64_t& state) {
    state += 0x9E3779B97F4A7C15ULL;
    std::uint64_t z = state;
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL;
    return z ^ (z >> 31);
}

/* {"責務": "weaklyDominates: 代表 a が代表 b より費用が小さく（以下）、結果の価値が大きく（以上）、新規性が大きい（以上）かを判定する", "引数": {"a": "比較する代表", "b": "比較される代表"}, "戻り値": "a が b を弱く支配するなら true", "副作用": "なし"} */
bool weaklyDominates(const CellRecord& a, const CellRecord& b) {
    return a.cost <= b.cost && outcomeValue(a.outcome) >= outcomeValue(b.outcome) && a.novelty >= b.novelty;
}

/* {"責務": "validateRecord: 代表の不変条件を検査し、不正なら例外を投げる", "引数": {"record": "検査する代表"}, "戻り値": "なし", "エラー": "空の特徴列・identity・provenance、負または非有限の novelty・cost、return_success > return_attempts は std::invalid_argument", "副作用": "なし"} */
void validateRecord(const CellRecord& record) {
    if (record.coarse_key.features.empty()) {
        throw std::invalid_argument("CellRecord の特徴列が空です");
    }
    if (record.exact_history_key.identity.empty()) {
        throw std::invalid_argument("ExactHistoryKey の identity が空です");
    }
    if (record.provenance.empty()) {
        throw std::invalid_argument("CellRecord の provenance が空です");
    }
    if (!std::isfinite(record.novelty) || record.novelty < 0.0) {
        throw std::invalid_argument("novelty は 0 以上の有限値である必要があります");
    }
    if (!std::isfinite(record.cost) || record.cost < 0.0) {
        throw std::invalid_argument("cost は 0 以上の有限値である必要があります");
    }
    if (record.return_success > record.return_attempts) {
        throw std::invalid_argument("return_success は return_attempts 以下である必要があります");
    }
}

} // namespace

int outcomeValue(Outcome outcome) {
    switch (outcome) {
    case Outcome::Win:
        return 2;
    case Outcome::Draw:
        return 1;
    case Outcome::Unknown:
        return 0;
    case Outcome::Loss:
        return -1;
    }
    return 0;
}

bool sameCoarseCell(const CoarseCellKey& lhs, const CoarseCellKey& rhs) {
    return lhs.abstraction_version == rhs.abstraction_version && lhs.features == rhs.features;
}

Archive::Archive(ArchiveOptions options) : options_(std::move(options)) {
    if (options_.capacity_per_cell == 0) {
        throw std::invalid_argument("capacity_per_cell は 1 以上である必要があります");
    }
    if (options_.max_cells == 0) {
        throw std::invalid_argument("max_cells は 1 以上である必要があります");
    }
}

std::uint64_t Archive::hashOf(const CoarseCellKey& key) const {
    if (options_.hash_fn) {
        return options_.hash_fn(key);
    }
    // FNV-1a（64bit）。版と特徴列の各値をバイト単位で混ぜる。
    std::uint64_t h = 0xCBF29CE484222325ULL;
    auto mix = [&h](std::uint32_t value) {
        for (int shift = 0; shift < 32; shift += 8) {
            h ^= static_cast<std::uint8_t>(value >> shift);
            h *= 0x100000001B3ULL;
        }
    };
    mix(key.abstraction_version);
    for (std::uint32_t feature : key.features) {
        mix(feature);
    }
    return h;
}

InsertStatus Archive::insert(const CellRecord& record) {
    validateRecord(record);
    const int source = static_cast<int>(record.source);
    const std::uint64_t hash = hashOf(record.coarse_key);
    const BucketKey bucket_key{source, hash};

    // cell 数が上限で新しい cell になる時は、先に退避を試みる（参照を取る前に行う）。
    if (options_.evict_when_full && cell_counts_[source] >= options_.max_cells &&
        representatives(record.source, record.coarse_key).empty()) {
        evictFor(record);
    }

    auto bucket_it = cells_.find(bucket_key);
    std::vector<CellRecord>* cell = nullptr;
    if (bucket_it != cells_.end()) {
        for (auto& candidate : bucket_it->second) {
            if (sameCoarseCell(candidate.front().coarse_key, record.coarse_key)) {
                cell = &candidate;
                break;
            }
        }
        if (cell == nullptr) {
            // 同じハッシュで版または特徴列が違う cell がある。同じ cell とは扱わない。
            ++collisions_;
        }
    }

    if (cell == nullptr) {
        if (cell_counts_[source] >= options_.max_cells) {
            return InsertStatus::RejectedCapacity;
        }
        auto& bucket = cells_[bucket_key];
        bucket.emplace_back();
        cell = &bucket.back();
        ++cell_counts_[source];
    }

    // 既存の代表に弱く支配されるなら保存しない（同値の代表も含む）。
    for (const auto& representative : *cell) {
        if (weaklyDominates(representative, record)) {
            return InsertStatus::RejectedDominated;
        }
    }

    // 新しい代表が支配する既存の代表を取り除く。
    const std::size_t before = cell->size();
    cell->erase(
        std::remove_if(cell->begin(), cell->end(),
                       [&record](const CellRecord& representative) { return weaklyDominates(record, representative); }),
        cell->end());
    const bool removed_any = cell->size() != before;

    if (cell->size() < options_.capacity_per_cell) {
        cell->push_back(record);
        return removed_any ? InsertStatus::Replaced : InsertStatus::Added;
    }

    // 容量が一杯なら、新規性が最も低く費用が最も高い代表と比べ、勝る時だけ置き換える。
    auto worst = std::min_element(cell->begin(), cell->end(), [](const CellRecord& x, const CellRecord& y) {
        if (x.novelty != y.novelty) {
            return x.novelty < y.novelty;
        }
        return x.cost > y.cost;
    });
    const bool better =
        record.novelty > worst->novelty || (record.novelty == worst->novelty && record.cost < worst->cost);
    if (!better) {
        return InsertStatus::RejectedDominated;
    }
    *worst = record;
    return InsertStatus::Replaced;
}

CellRecord* Archive::findRepresentative(RecordSource source, const CoarseCellKey& coarse_key,
                                        const ExactHistoryKey& exact_history_key) {
    const auto bucket_it = cells_.find({static_cast<int>(source), hashOf(coarse_key)});
    if (bucket_it == cells_.end()) {
        return nullptr;
    }
    for (auto& cell : bucket_it->second) {
        if (!sameCoarseCell(cell.front().coarse_key, coarse_key)) {
            continue;
        }
        for (auto& representative : cell) {
            if (representative.exact_history_key.identity == exact_history_key.identity) {
                return &representative;
            }
        }
    }
    return nullptr;
}

bool Archive::recordReturn(RecordSource source, const CoarseCellKey& coarse_key,
                           const ExactHistoryKey& exact_history_key, bool success) {
    CellRecord* representative = findRepresentative(source, coarse_key, exact_history_key);
    if (representative == nullptr) {
        return false;
    }
    ++representative->return_attempts;
    if (success) {
        ++representative->return_success;
    }
    return true;
}

bool Archive::recordVisit(RecordSource source, const CoarseCellKey& coarse_key,
                          const ExactHistoryKey& exact_history_key) {
    CellRecord* representative = findRepresentative(source, coarse_key, exact_history_key);
    if (representative == nullptr) {
        return false;
    }
    ++representative->visits;
    return true;
}

bool Archive::evictFor(const CellRecord& record) {
    const auto valueOf = [](const CellRecord& r) {
        return (static_cast<double>(r.frontier_count) + 1.0) / (static_cast<double>(r.visits) + 1.0);
    };
    auto victim_bucket = cells_.end();
    std::size_t victim_index = 0;
    double victim_value = valueOf(record);
    double victim_cost = 0.0;
    for (auto it = cells_.begin(); it != cells_.end(); ++it) {
        if (it->first.first != static_cast<int>(record.source)) {
            continue;
        }
        for (std::size_t index = 0; index < it->second.size(); ++index) {
            double value = 0.0;
            double cost = it->second[index].front().cost;
            bool is_root = false;
            for (const auto& r : it->second[index]) {
                value = std::max(value, valueOf(r));
                cost = std::min(cost, r.cost);
                is_root = is_root || r.trajectory.empty();
            }
            const bool lower =
                value < victim_value || (victim_bucket != cells_.end() && value == victim_value && cost < victim_cost);
            if (!is_root && lower) {
                victim_bucket = it;
                victim_index = index;
                victim_value = value;
                victim_cost = cost;
            }
        }
    }
    if (victim_bucket == cells_.end()) {
        return false;
    }
    victim_bucket->second.erase(victim_bucket->second.begin() + static_cast<std::ptrdiff_t>(victim_index));
    if (victim_bucket->second.empty()) {
        cells_.erase(victim_bucket);
    }
    --cell_counts_[static_cast<int>(record.source)];
    ++evictions_;
    return true;
}

bool Archive::recordFrontier(RecordSource source, const CoarseCellKey& coarse_key,
                             const ExactHistoryKey& exact_history_key, std::uint32_t frontier_count) {
    CellRecord* representative = findRepresentative(source, coarse_key, exact_history_key);
    if (representative == nullptr) {
        return false;
    }
    representative->frontier_count = frontier_count;
    return true;
}

std::vector<CellRecord> Archive::allRecords(RecordSource source) const {
    std::vector<CellRecord> records;
    for (const auto& [bucket_key, cells] : cells_) {
        if (bucket_key.first != static_cast<int>(source)) {
            continue;
        }
        for (const auto& cell : cells) {
            records.insert(records.end(), cell.begin(), cell.end());
        }
    }
    return records;
}

void Archive::setEvictWhenFull(bool evict) {
    options_.evict_when_full = evict;
}

std::uint64_t Archive::evictionCount() const {
    return evictions_;
}

RevisitCycleReport runRevisitCycle(Archive& archive, RecordSource source, std::uint64_t seed,
                                   const std::function<bool(const CellRecord&)>& replay,
                                   const std::function<std::optional<CellRecord>(const CellRecord&)>& explore) {
    RevisitCycleReport report;
    // 1. archive から再訪する代表を選ぶ。対象が無ければ何もしない。
    const std::optional<CellRecord> chosen = archive.selectRevisit(source, seed);
    if (!chosen.has_value()) {
        return report;
    }
    report.selected = true;
    report.selected_record = chosen;
    archive.recordVisit(source, chosen->coarse_key, chosen->exact_history_key);

    // 2. 訓練時だけ、局面・履歴・手番を復元して照合する。失敗は再訪の失敗として記録する。
    report.replay_verified = replay(*chosen);
    archive.recordReturn(source, chosen->coarse_key, chosen->exact_history_key, report.replay_verified);
    if (!report.replay_verified) {
        return report;
    }

    // 3. 復元した局面から未踏の応答を探索し、得られた候補を由来を確かめてから挿入する。
    const std::optional<CellRecord> candidate = explore(*chosen);
    if (candidate.has_value()) {
        if (candidate->source != source) {
            throw std::invalid_argument("runRevisitCycle: 探索の候補の由来が選択した由来と違います");
        }
        report.inserted = archive.insert(*candidate);
    }
    return report;
}

std::optional<CellRecord> Archive::selectRevisit(RecordSource source, std::uint64_t seed) const {
    // 重み = (フロンティア数 + 1) / (訪問回数 + 1)。未試行の応答が多く、訪問の少ない代表ほど選ばれやすい。
    std::vector<const CellRecord*> candidates;
    std::vector<double> weights;
    double total = 0.0;
    for (const auto& [bucket_key, cells] : cells_) {
        if (bucket_key.first != static_cast<int>(source)) {
            continue;
        }
        for (const auto& cell : cells) {
            for (const auto& representative : cell) {
                const double weight = (static_cast<double>(representative.frontier_count) + 1.0) /
                                      (static_cast<double>(representative.visits) + 1.0);
                candidates.push_back(&representative);
                weights.push_back(weight);
                total += weight;
            }
        }
    }
    if (candidates.empty()) {
        return std::nullopt;
    }

    std::uint64_t state = seed;
    const double unit =
        static_cast<double>(splitmix64(state) >> 11) / 9007199254740992.0; // 2^53 で割って [0, 1) にする
    const double target = unit * total;
    double cumulative = 0.0;
    for (std::size_t i = 0; i < candidates.size(); ++i) {
        cumulative += weights[i];
        if (cumulative > target) {
            return *candidates[i];
        }
    }
    return *candidates.back();
}

std::vector<CellRecord> Archive::representatives(RecordSource source, const CoarseCellKey& coarse_key) const {
    const auto bucket_it = cells_.find({static_cast<int>(source), hashOf(coarse_key)});
    if (bucket_it == cells_.end()) {
        return {};
    }
    for (const auto& cell : bucket_it->second) {
        if (sameCoarseCell(cell.front().coarse_key, coarse_key)) {
            return cell;
        }
    }
    return {};
}

std::size_t Archive::cellCount(RecordSource source) const {
    return cell_counts_[static_cast<int>(source)];
}

std::uint64_t Archive::collisionCount() const {
    return collisions_;
}

} // namespace kadoka::memo
