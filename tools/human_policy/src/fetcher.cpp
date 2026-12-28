#include "kadoka/human_policy/fetcher.hpp"

#include <algorithm>
#include <fstream>
#include <random>
#include <stdexcept>
#include <utility>

namespace kadoka::human_policy {
namespace {

// { "責務": "ファイル名に安全な形へ変換できる識別子の最大バイト数", "補足": "16進で2倍になるため255文字の制限内に収める" }
constexpr std::size_t kMaxIdBytes = 120;

/* {
  "責務": { "to_hex": "任意のバイト列を16進文字列にする" },
  "引数": { "text": "元の文字列" },
  "戻り値": { "hex": "小文字の16進" }
} */
std::string to_hex(const std::string& text) {
    static constexpr char kDigits[] = "0123456789abcdef";
    std::string hex;
    hex.reserve(text.size() * 2);
    for (const char c : text) {
        const auto byte = static_cast<unsigned char>(c);
        hex.push_back(kDigits[byte >> 4]);
        hex.push_back(kDigits[byte & 0x0F]);
    }
    return hex;
}

/* {
  "責務": { "from_hex": "16進文字列を元のバイト列へ戻す" },
  "引数": { "hex": "to_hex の出力" },
  "戻り値": { "text": "元の文字列" },
  "エラー": { "std::runtime_error": "16進として壊れている場合" }
} */
std::string from_hex(const std::string& hex) {
    const auto digit = [](const char c) {
        if (c >= '0' && c <= '9')
            return c - '0';
        if (c >= 'a' && c <= 'f')
            return c - 'a' + 10;
        throw std::runtime_error("fetch checkpoint is corrupted");
    };
    if (hex.size() % 2 != 0)
        throw std::runtime_error("fetch checkpoint is corrupted");
    std::string text;
    for (std::size_t i = 0; i < hex.size(); i += 2)
        text.push_back(static_cast<char>(digit(hex[i]) * 16 + digit(hex[i + 1])));
    return text;
}

/* {
  "責務": { "write_file": "内容をファイルへ書き、失敗を例外にする" },
  "引数": { "path": "書き込み先", "body": "内容" },
  "副作用": "ファイルを上書きする",
  "エラー": { "std::runtime_error": "書き込みに失敗した場合" }
} */
void write_file(const std::filesystem::path& path, const std::string& body) {
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    out << body;
    out.close();
    if (!out)
        throw std::runtime_error("cannot write fetch file");
}

} // namespace

FileFetchStore::FileFetchStore(std::filesystem::path directory) : directory_(std::move(directory)) {
    std::filesystem::create_directories(directory_ / "records");
}

FetchCheckpoint FileFetchStore::load() const {
    FetchCheckpoint checkpoint;
    const auto path = directory_ / "checkpoint";
    if (!std::filesystem::exists(path))
        return checkpoint;
    std::ifstream in(path, std::ios::binary);
    std::string line;
    if (!std::getline(in, line) || line != "v1" || !std::getline(in, line))
        throw std::runtime_error("fetch checkpoint is corrupted");
    checkpoint.cursor = from_hex(line);
    while (std::getline(in, line))
        checkpoint.seen_ids.insert(from_hex(line));
    return checkpoint;
}

void FileFetchStore::commit(const std::vector<FetchedRecord>& records, const FetchCheckpoint& checkpoint) const {
    for (const auto& record : records) {
        if (record.id.empty() || record.id.size() > kMaxIdBytes)
            throw std::invalid_argument("record id must be 1..120 bytes");
        write_file(directory_ / "records" / to_hex(record.id), record.body);
    }
    std::string body = "v1\n" + to_hex(checkpoint.cursor) + "\n";
    for (const auto& id : checkpoint.seen_ids)
        body += to_hex(id) + "\n";
    write_file(directory_ / "checkpoint.tmp", body);
    std::filesystem::rename(directory_ / "checkpoint.tmp", directory_ / "checkpoint");
}

FetchSummary run_fetch(FetchTransport& transport, const FileFetchStore& store, const FetcherConfig& config,
                       const std::size_t max_pages, const std::function<void(std::chrono::milliseconds)>& sleep,
                       const std::function<bool()>& kill_switch) {
    using std::chrono::milliseconds;
    // 利用条件が未確認のまま要求を出さない。
    if (!config.terms_confirmed || config.policy_version.empty())
        throw std::invalid_argument("source terms must be confirmed before fetching");
    if (config.min_interval <= milliseconds{0} || config.jitter < milliseconds{0} ||
        config.initial_backoff <= milliseconds{0} || config.max_backoff < config.initial_backoff ||
        config.max_attempts == 0 || !sleep || !kill_switch)
        throw std::invalid_argument("invalid fetcher config");

    std::mt19937_64 rng(config.seed);
    auto checkpoint = store.load();
    FetchSummary summary;
    for (std::size_t page = 0; page < max_pages; ++page) {
        FetchResponse response;
        milliseconds backoff = config.initial_backoff;
        milliseconds extra{0};
        for (std::size_t attempt = 1;; ++attempt) {
            if (kill_switch()) {
                summary.stop = FetchStop::kill_switch;
                return summary;
            }
            const auto spread = static_cast<std::uint64_t>(config.jitter.count()) + 1;
            sleep(config.min_interval + milliseconds{static_cast<milliseconds::rep>(rng() % spread)} + extra);
            // 長い待機の間に停止指示が来た場合も要求しない。
            if (kill_switch()) {
                summary.stop = FetchStop::kill_switch;
                return summary;
            }
            response = transport.get(checkpoint.cursor);
            ++summary.requests;
            if (response.status != 429 && (response.status < 500 || response.status > 599))
                break;
            if (attempt >= config.max_attempts) {
                summary.stop = FetchStop::retries_exhausted;
                return summary;
            }
            extra = std::max(backoff, response.retry_after.value_or(milliseconds{0}));
            backoff = std::min(backoff * 2, config.max_backoff);
        }
        if (response.status != 200) {
            summary.stop = FetchStop::request_rejected;
            return summary;
        }
        if (response.policy_version != config.policy_version) {
            summary.stop = FetchStop::policy_changed;
            return summary;
        }
        std::vector<FetchedRecord> fresh;
        for (auto& record : response.records) {
            if (checkpoint.seen_ids.insert(record.id).second)
                fresh.push_back(std::move(record));
            else
                ++summary.duplicates;
        }
        const bool advanced = !response.next_cursor.empty() && response.next_cursor != checkpoint.cursor;
        if (advanced)
            checkpoint.cursor = response.next_cursor;
        store.commit(fresh, checkpoint);
        summary.stored += fresh.size();
        if (response.end) {
            summary.stop = FetchStop::end_of_data;
            return summary;
        }
        if (!advanced) {
            summary.stop = FetchStop::stalled;
            return summary;
        }
    }
    summary.stop = FetchStop::page_limit;
    return summary;
}

} // namespace kadoka::human_policy
