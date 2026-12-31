#include "kadoka/tatsumaki/branch_policy.hpp"

#include <algorithm>
#include <charconv>
#include <sstream>
#include <stdexcept>
#include <system_error>

namespace kadoka::shogi::tatsumaki {

namespace {

// {
//   責務: [parse_count: 10 進の非負整数を読む],
//   引数: [text: 読む文字列],
//   戻り値: [count: 値],
//   エラー: [std::invalid_argument: 整数でない]
// }
std::size_t parse_count(const std::string& text) {
    std::size_t count = 0;
    const char* end = text.data() + text.size();
    const auto parsed = std::from_chars(text.data(), end, count);
    if (parsed.ec != std::errc{} || parsed.ptr != end) {
        throw std::invalid_argument("branch policy count is not an integer: " + text);
    }
    return count;
}

} // namespace

std::string position_key(const Position& position) {
    const std::string sfen = position.to_sfen();
    // SFEN の先頭 3 項目（盤面・手番・持ち駒）を残し、手数の項目を捨てる
    std::string key;
    int fields = 0;
    for (const char c : sfen) {
        if (c == ' ' && ++fields == 3) {
            break;
        }
        key.push_back(c);
    }
    return key;
}

BranchPolicy::BranchPolicy(std::size_t min_visits) : min_visits_(min_visits) {
    if (min_visits_ == 0) {
        throw std::invalid_argument("branch policy min_visits must be positive");
    }
}

void BranchPolicy::add(const std::string& key, const std::string& usi, bool won) {
    if (key.empty() || usi.empty() || key.find_first_of("\t\r\n") != std::string::npos ||
        usi.find_first_of("\t\r\n") != std::string::npos) {
        throw std::invalid_argument("branch policy key and move must be non-empty single fields");
    }
    MoveRecord& record = table_[key][usi];
    won ? ++record.wins : ++record.losses;
}

double BranchPolicy::value(const std::string& key, const std::string& usi) const {
    const auto moves = table_.find(key);
    if (moves == table_.end()) {
        return 0.0;
    }
    const auto found = moves->second.find(usi);
    if (found == moves->second.end()) {
        return 0.0;
    }
    const std::size_t games = found->second.wins + found->second.losses;
    if (games < min_visits_) {
        return 0.0;
    }
    const double rate = (static_cast<double>(found->second.wins) + 1.0) / (static_cast<double>(games) + 2.0);
    return std::max(0.0, (rate - 0.5) * 2.0);
}

std::size_t BranchPolicy::size() const {
    std::size_t total = 0;
    for (const auto& entry : table_) {
        total += entry.second.size();
    }
    return total;
}

std::string BranchPolicy::serialize() const {
    std::string text;
    for (const auto& [key, moves] : table_) {
        for (const auto& [usi, record] : moves) {
            text += key + "\t" + usi + "\t" + std::to_string(record.wins) + "\t" + std::to_string(record.losses) + "\n";
        }
    }
    return text;
}

BranchPolicy BranchPolicy::parse(std::string_view text, std::size_t min_visits) {
    BranchPolicy policy(min_visits);
    std::istringstream stream{std::string(text)};
    std::string line;
    while (std::getline(stream, line)) {
        if (line.empty()) {
            continue;
        }
        std::istringstream fields(line);
        std::string key;
        std::string usi;
        std::string wins;
        std::string losses;
        std::string extra;
        if (!std::getline(fields, key, '\t') || !std::getline(fields, usi, '\t') || !std::getline(fields, wins, '\t') ||
            !std::getline(fields, losses, '\t') || std::getline(fields, extra, '\t') || key.empty() || usi.empty()) {
            throw std::invalid_argument("branch policy line must have 4 fields");
        }
        const MoveRecord record{parse_count(wins), parse_count(losses)};
        if (!policy.table_[key].emplace(usi, record).second) {
            throw std::invalid_argument("branch policy has a duplicate entry");
        }
    }
    return policy;
}

} // namespace kadoka::shogi::tatsumaki
