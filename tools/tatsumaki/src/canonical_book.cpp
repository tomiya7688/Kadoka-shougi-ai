#include "kadoka/tatsumaki/canonical_book.hpp"

#include "kadoka/movegen.hpp"
#include "kadoka/usi.hpp"

#include <algorithm>
#include <atomic>
#include <fstream>
#include <map>
#include <optional>
#include <set>
#include <sstream>
#include <stdexcept>
#include <utility>

namespace kadoka::shogi::tatsumaki {

namespace {

// {
//   責務: [split: 文字列を区切り文字で分ける（空の項目も残す）],
//   引数: [text: 分ける文字列] [delimiter: 区切り文字],
//   戻り値: [parts: 分けた項目の列]
// }
std::vector<std::string> split(std::string_view text, char delimiter) {
    std::vector<std::string> parts;
    std::string current;
    for (const char c : text) {
        if (c == delimiter) {
            parts.push_back(current);
            current.clear();
        } else {
            current.push_back(c);
        }
    }
    parts.push_back(current);
    return parts;
}

// {
//   責務: [is_listed_move: 指し手が局面の合法手として存在するかを USI の文字列で比べる],
//   引数: [position: 局面] [move: 確かめる指し手]
//   戻り値: [listed: 合法手に含まれれば true]
// }
bool is_listed_move(const Position& position, const Move& move) {
    const std::string text = move_to_usi(move);
    const std::vector<Move> legal = generate_legal_moves(position);
    return std::any_of(legal.begin(), legal.end(),
                       [&](const Move& candidate) { return move_to_usi(candidate) == text; });
}

} // namespace

std::vector<CanonicalLine> parse_canonical_lines(std::string_view text, const Position& start) {
    std::vector<CanonicalLine> lines;
    std::set<std::string> names;
    std::istringstream stream{std::string(text)};
    std::string raw;
    std::size_t line_no = 0;
    while (std::getline(stream, raw)) {
        ++line_no;
        if (!raw.empty() && raw.back() == '\r') {
            raw.pop_back();
        }
        if (raw.empty() || raw.front() == '#') {
            continue;
        }
        const auto fail = [&](const std::string& reason) {
            throw std::invalid_argument("canonical line " + std::to_string(line_no) + ": " + reason);
        };
        const std::vector<std::string> fields = split(raw, '\t');
        if (fields.size() != 3) {
            fail("expected 3 tab-separated fields (name, branch_id, moves)");
        }
        CanonicalLine line;
        line.name = fields[0];
        line.branch_id = fields[1];
        if (line.name.empty() || line.branch_id.empty()) {
            fail("name and branch_id must not be empty");
        }
        if (!names.insert(line.name).second) {
            fail("duplicate name: " + line.name);
        }
        for (const std::string& token : split(fields[2], ' ')) {
            if (!token.empty()) {
                line.usi.push_back(token);
            }
        }
        if (line.usi.empty()) {
            fail("moves must not be empty");
        }
        line.history.push_back(start);
        for (const std::string& usi : line.usi) {
            const std::optional<Move> move = move_from_usi(line.history.back(), usi);
            if (!move) {
                fail("illegal move: " + usi);
            }
            line.history.push_back(line.history.back().after_move(*move));
        }
        lines.push_back(std::move(line));
    }
    return lines;
}

std::vector<CanonicalLine> read_canonical_file(const std::string& path, const Position& start) {
    std::ifstream file(path, std::ios::binary);
    if (!file) {
        throw std::runtime_error("cannot open canonical file: " + path);
    }
    std::ostringstream buffer;
    buffer << file.rdbuf();
    return parse_canonical_lines(buffer.str(), start);
}

opening::InMemoryOpeningProvider build_canonical_book(const std::vector<CanonicalLine>& lines) {
    struct Entry {
        Move move{};
        std::size_t count{0};
    };
    // 局面の識別子 → 指し手の USI → 件数
    std::map<std::string, std::map<std::string, Entry>> table;
    std::map<std::string, std::size_t> totals;
    for (const CanonicalLine& line : lines) {
        for (std::size_t index = 0; index < line.usi.size(); ++index) {
            const Position& before = line.history[index];
            const std::optional<Move> move = move_from_usi(before, line.usi[index]);
            if (!move) {
                throw std::invalid_argument("canonical line has an illegal move: " + line.usi[index]);
            }
            const std::string key = position_key(before);
            Entry& entry = table[key][line.usi[index]];
            if (entry.count == 0) {
                entry.move = *move;
            }
            ++entry.count;
            ++totals[key];
        }
    }
    opening::InMemoryOpeningProvider book;
    for (const auto& [key, moves] : table) {
        const double total = static_cast<double>(totals[key]);
        std::vector<opening::OpeningCandidate> candidates;
        for (const auto& [usi, entry] : moves) {
            candidates.push_back(opening::OpeningCandidate{entry.move, static_cast<double>(entry.count) / total,
                                                           static_cast<double>(entry.count)});
        }
        book.add(key, std::move(candidates));
    }
    return book;
}

PureBookEngine::PureBookEngine(std::string name, std::shared_ptr<const opening::OpeningProvider> book,
                               TatsumakiConfig fallback)
    : name_(std::move(name)), book_(std::move(book)), fallback_(std::move(fallback)) {
    if (name_.empty()) {
        throw std::invalid_argument("pure book engine name must not be empty");
    }
    if (!book_) {
        throw std::invalid_argument("pure book engine requires a book provider");
    }
    // 探索へ戻す設定の範囲は TatsumakiEngine と同じ検証を通す
    (void)TatsumakiEngine(fallback_);
}

std::string PureBookEngine::name() const {
    return name_;
}

// {
//   責務: [book_result: 定跡の合法な候補を信頼度と重みの順に選ぶ],
//   引数: [position: 局面],
//   戻り値: [result: 定跡の結果。無ければ空]
// }
std::optional<SearchResult> PureBookEngine::book_result(const Position& position) const {
    const std::vector<opening::OpeningCandidate> candidates = book_->candidates(position_key(position));
    const opening::OpeningCandidate* chosen = nullptr;
    for (const opening::OpeningCandidate& candidate : candidates) {
        if (!is_listed_move(position, candidate.move)) {
            continue;
        }
        // 信頼度が高い候補を選ぶ。同じなら重みが大きい候補、それも同じなら先頭（候補の順）を選ぶ
        if (chosen == nullptr || candidate.confidence > chosen->confidence ||
            (candidate.confidence == chosen->confidence && candidate.weight > chosen->weight)) {
            chosen = &candidate;
        }
    }
    if (chosen == nullptr) {
        return std::nullopt;
    }
    SearchResult result;
    result.best_move = chosen->move;
    result.info = "book";
    return result;
}

// {
//   責務: [search: 定跡が無ければ局面だけを履歴として fallback で指す],
//   引数: [position: 局面] [limits: 探索の上限],
//   戻り値: [result: 探索結果]
// }
SearchResult PureBookEngine::search(const Position& position, const SearchLimits& limits) {
    if (const std::optional<SearchResult> booked = book_result(position)) {
        return *booked;
    }
    std::atomic<bool> cancel{false};
    const std::vector<Position> history{position};
    return run_tatsumaki(position, history, limits, fallback_, cancel).result;
}

// {
//   責務: [history_aware: 履歴つき探索を実装していることを返す],
//   戻り値: [aware: true]
// }
bool PureBookEngine::history_aware() const {
    return true;
}

// {
//   責務: [search: 定跡が無ければ実対局の履歴つきで fallback の探索をする],
//   引数: [request: 局面・上限・履歴],
//   戻り値: [result: 探索結果]
// }
SearchResult PureBookEngine::search(const SearchRequest& request) {
    if (const std::optional<SearchResult> booked = book_result(request.position)) {
        return *booked;
    }
    std::atomic<bool> cancel{false};
    return run_tatsumaki(request.position, request.history.positions, request.limits, fallback_, cancel).result;
}

} // namespace kadoka::shogi::tatsumaki
