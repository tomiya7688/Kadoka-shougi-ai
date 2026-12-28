#include "kadoka/memo/memo_checkpoint.hpp"

#include <algorithm>
#include <fstream>
#include <iterator>
#include <sstream>
#include <stdexcept>
#include <utility>

namespace kadoka::memo {

namespace {

constexpr const char* kMagic = "kadoka.memo.checkpoint/1";

/* {"責務": "put: 文字列を「長さ:本体」で追記する", "引数": {"out": "出力", "value": "値"}, "戻り値": "なし", "副作用": "out へ追記する"} */
void put(std::string& out, const std::string& value) {
    out += std::to_string(value.size()) + ":" + value;
}

/* {"責務": "putNumber: 数値を往復できる10進文字列にして追記する", "引数": {"out": "出力", "value": "値"}, "戻り値": "なし", "副作用": "out へ追記する"} */
template <typename T> void putNumber(std::string& out, T value) {
    std::ostringstream text;
    text.precision(17);
    text << value;
    put(out, text.str());
}

/* {"責務": "Reader: 長さ付きの列を先頭から読む", "フィールド": {"data": "入力", "offset": "読取位置"}} */
struct Reader {
    const std::string& data;
    std::size_t offset = 0;

    /* {"責務": "text: 次の文字列を読む", "引数": {}, "戻り値": "文字列", "エラー": "形式不正なら std::invalid_argument", "副作用": "offset を進める"} */
    std::string text() {
        const std::size_t colon = data.find(':', offset);
        if (colon == std::string::npos || colon == offset || colon - offset > 12) {
            throw std::invalid_argument("checkpoint の長さが不正です");
        }
        std::size_t length = 0;
        for (std::size_t i = offset; i < colon; ++i) {
            if (data[i] < '0' || data[i] > '9') {
                throw std::invalid_argument("checkpoint の長さが不正です");
            }
            length = length * 10 + static_cast<std::size_t>(data[i] - '0');
        }
        if (length > data.size() - colon - 1) {
            throw std::invalid_argument("checkpoint が途中で切れています");
        }
        offset = colon + 1 + length;
        return data.substr(colon + 1, length);
    }

    /* {"責務": "number: 次の数値を読む", "引数": {}, "戻り値": "数値", "エラー": "数値でなければ std::invalid_argument", "副作用": "offset を進める"} */
    template <typename T> T number() {
        std::istringstream in(text());
        T value{};
        if (!(in >> value) || !in.eof()) {
            throw std::invalid_argument("checkpoint の数値が不正です");
        }
        return value;
    }

    /* {"責務": "strings: 件数付きの文字列列を読む", "引数": {}, "戻り値": "文字列列", "エラー": "形式不正なら std::invalid_argument", "副作用": "offset を進める"} */
    std::vector<std::string> strings() {
        std::vector<std::string> values;
        for (auto count = number<std::uint64_t>(); count > 0; --count) {
            values.push_back(text());
        }
        return values;
    }
};

/* {"責務": "putStrings: 件数付きの文字列列を追記する", "引数": {"out": "出力", "values": "列"}, "戻り値": "なし", "副作用": "out へ追記する"} */
template <typename C> void putStrings(std::string& out, const C& values) {
    putNumber(out, values.size());
    for (const auto& value : values) {
        put(out, value);
    }
}

/* {"責務": "pathOf: 世代番号のファイル名を返す", "引数": {"directory": "保存先", "generation": "世代"}, "戻り値": "パス", "副作用": "なし"} */
std::filesystem::path pathOf(const std::filesystem::path& directory, std::uint64_t generation) {
    return directory / ("generation-" + std::to_string(generation) + ".memo");
}

} // namespace

std::string serializeCheckpoint(const Archive& archive, const ExplorationLedger& ledger) {
    std::string out;
    put(out, kMagic);
    std::vector<CellRecord> records = archive.allRecords(RecordSource::SelfGenerated);
    const auto external = archive.allRecords(RecordSource::ExternalSeed);
    records.insert(records.end(), external.begin(), external.end());
    putNumber(out, records.size());
    for (const CellRecord& r : records) {
        putNumber(out, r.coarse_key.abstraction_version);
        putNumber(out, r.coarse_key.features.size());
        for (const auto feature : r.coarse_key.features) {
            putNumber(out, feature);
        }
        put(out, r.exact_history_key.identity);
        putStrings(out, r.trajectory);
        putNumber(out, r.parent.has_value() ? 1 : 0);
        putNumber(out, r.parent.value_or(0));
        putNumber(out, r.visits);
        putNumber(out, r.novelty);
        putNumber(out, r.return_attempts);
        putNumber(out, r.return_success);
        putNumber(out, r.cost);
        putNumber(out, static_cast<int>(r.outcome));
        putNumber(out, r.opponent_policy_version);
        putNumber(out, r.frontier_count);
        putNumber(out, static_cast<int>(r.source));
        put(out, r.provenance);
    }
    putNumber(out, ledger.tried.size());
    for (const auto& [key, moves] : ledger.tried) {
        put(out, key);
        putStrings(out, moves);
    }
    putNumber(out, ledger.failures.size());
    for (const FailurePage& page : ledger.failures) {
        putNumber(out, static_cast<int>(page.kind));
        putStrings(out, page.trajectory);
    }
    return out;
}

void restoreCheckpoint(const std::string& data, const ArchiveOptions& options, Archive& archive,
                       ExplorationLedger& ledger) {
    Reader in{data};
    if (in.text() != kMagic) {
        throw std::invalid_argument("checkpoint の版が違います");
    }
    ArchiveOptions strict = options;
    strict.evict_when_full = false;
    Archive loaded(strict);
    for (auto count = in.number<std::uint64_t>(); count > 0; --count) {
        CellRecord r;
        r.coarse_key.abstraction_version = in.number<std::uint32_t>();
        for (auto n = in.number<std::uint64_t>(); n > 0; --n) {
            r.coarse_key.features.push_back(in.number<std::uint32_t>());
        }
        r.exact_history_key.identity = in.text();
        r.trajectory = in.strings();
        const bool has_parent = in.number<int>() != 0;
        const auto parent = in.number<std::uint64_t>();
        if (has_parent) {
            r.parent = parent;
        }
        r.visits = in.number<std::uint64_t>();
        r.novelty = in.number<double>();
        r.return_attempts = in.number<std::uint64_t>();
        r.return_success = in.number<std::uint64_t>();
        r.cost = in.number<double>();
        const int outcome = in.number<int>();
        r.opponent_policy_version = in.number<std::uint32_t>();
        r.frontier_count = in.number<std::uint32_t>();
        const int source = in.number<int>();
        if (outcome < 0 || outcome > 3 || source < 0 || source > 1) {
            throw std::invalid_argument("checkpoint の区分が不正です");
        }
        r.outcome = static_cast<Outcome>(outcome);
        r.source = static_cast<RecordSource>(source);
        r.provenance = in.text();
        const InsertStatus status = loaded.insert(r);
        if (status == InsertStatus::RejectedCapacity || status == InsertStatus::RejectedDominated) {
            throw std::invalid_argument("checkpoint の代表が容量または Pareto 基準に合いません");
        }
    }
    ExplorationLedger loaded_ledger;
    for (auto count = in.number<std::uint64_t>(); count > 0; --count) {
        const std::string key = in.text();
        for (auto& move : in.strings()) {
            loaded_ledger.tried[key].insert(std::move(move));
        }
    }
    for (auto count = in.number<std::uint64_t>(); count > 0; --count) {
        const int kind = in.number<int>();
        if (kind < 0 || kind > 2) {
            throw std::invalid_argument("checkpoint の区分が不正です");
        }
        loaded_ledger.failures.push_back({static_cast<FailureKind>(kind), in.strings()});
    }
    if (in.offset != data.size()) {
        throw std::invalid_argument("checkpoint の末尾に余分なデータがあります");
    }
    // 読込後の容量管理は、呼び出し側の設定をそのまま使う。
    loaded.setEvictWhenFull(options.evict_when_full);
    archive = std::move(loaded);
    ledger = std::move(loaded_ledger);
}

std::vector<std::uint64_t> listGenerations(const std::filesystem::path& directory) {
    std::vector<std::uint64_t> generations;
    if (!std::filesystem::is_directory(directory)) {
        return generations;
    }
    for (const auto& entry : std::filesystem::directory_iterator(directory)) {
        const std::string name = entry.path().filename().string();
        if (name.starts_with("generation-") && name.ends_with(".memo")) {
            const std::string digits = name.substr(11, name.size() - 16);
            if (!digits.empty() && digits.size() < 19 && digits.find_first_not_of("0123456789") == std::string::npos) {
                generations.push_back(std::stoull(digits));
            }
        }
    }
    std::sort(generations.begin(), generations.end());
    return generations;
}

std::uint64_t saveCheckpoint(const std::filesystem::path& directory, const Archive& archive,
                             const ExplorationLedger& ledger, std::size_t keep) {
    if (keep == 0) {
        throw std::invalid_argument("keep は 1 以上である必要があります");
    }
    std::filesystem::create_directories(directory);
    std::vector<std::uint64_t> generations = listGenerations(directory);
    const std::uint64_t next = generations.empty() ? 1 : generations.back() + 1;
    const std::filesystem::path target = pathOf(directory, next);
    std::filesystem::path temporary = target;
    temporary += ".tmp";
    {
        std::ofstream out(temporary, std::ios::binary | std::ios::trunc);
        const std::string data = serializeCheckpoint(archive, ledger);
        out.write(data.data(), static_cast<std::streamsize>(data.size()));
        out.close();
        if (!out) {
            std::filesystem::remove(temporary);
            throw std::runtime_error("checkpoint を書けません");
        }
    }
    std::filesystem::rename(temporary, target);
    generations.push_back(next);
    for (std::size_t i = 0; i + keep < generations.size(); ++i) {
        std::filesystem::remove(pathOf(directory, generations[i]));
    }
    return next;
}

void loadCheckpoint(const std::filesystem::path& directory, std::uint64_t generation, const ArchiveOptions& options,
                    Archive& archive, ExplorationLedger& ledger) {
    std::ifstream in(pathOf(directory, generation), std::ios::binary);
    if (!in) {
        throw std::runtime_error("checkpoint を読めません");
    }
    const std::string data{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
    restoreCheckpoint(data, options, archive, ledger);
}

} // namespace kadoka::memo
