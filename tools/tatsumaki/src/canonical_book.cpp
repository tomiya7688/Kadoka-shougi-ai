#include "kadoka/tatsumaki/canonical_book.hpp"

#include "kadoka/movegen.hpp"
#include "kadoka/usi.hpp"

#include <algorithm>
#include <atomic>
#include <fstream>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string_view>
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

std::string position_key(const Position& position) {
    const std::string sfen = position.to_sfen();
    // SFEN の先頭 3 項目（盤面・手番・持ち駒）を残し、手数の項目を捨てる
    std::string key;
    int fields = 0;
    for (const char c : sfen) {
        if (c == ' ') {
            if (++fields == 3) {
                break;
            }
        }
        key.push_back(c);
    }
    return key;
}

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

SearchResult PureBookEngine::search(const Position& position, const SearchLimits& limits) {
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
    if (chosen != nullptr) {
        SearchResult result;
        result.best_move = chosen->move;
        result.info = "book";
        return result;
    }
    std::atomic<bool> cancel{false};
    const std::vector<Position> history{position};
    return run_tatsumaki(position, history, limits, fallback_, cancel).result;
}

namespace {

/*
{
  "責務": { "pure_variant_book_lines": "個体名に対応して定跡に使う手順を決める（領域なしの探索も定跡ありの版は同じ手順を使う）" },
  "処理": [
    "pure_kamaitachi_book_v1 と pure_opening_specialization_kamaitachi_v1 は lines をそのまま使う",
    "pure_kamaitachi_territory_v1 は定跡なし（空）にする",
    "上の 3 件以外は拒否する"
  ],
  "引数": { "variant": "Pure/Reference の個体名", "lines": "取り込み済みの定跡の手順" },
  "戻り値": { "lines": "定跡に使う手順" },
  "エラー": { "std::invalid_argument": "個体名が未知" }
}
*/
std::vector<CanonicalLine> pure_variant_book_lines(std::string_view variant, const std::vector<CanonicalLine>& lines) {
    if (variant == kPureKamaitachiBookV1 || variant == kPureOpeningSpecializationKamaitachiV1) {
        return lines;
    }
    if (variant == kPureKamaitachiTerritoryV1) {
        return {};
    }
    throw std::invalid_argument("unknown pure variant");
}

/*
{
  "責務": { "pure_variant_fallback": "個体名に対応する定跡が無い局面の探索設定を返す" },
  "処理": ["pure_kamaitachi_book_v1 だけ territory_enabled=false、他は true にする（既定の探索設定）"],
  "引数": { "variant": "Pure/Reference の個体名（pure_variant_book_lines で検証済み）" },
  "戻り値": { "config": "fallback の探索設定" }
}
*/
TatsumakiConfig pure_variant_fallback(std::string_view variant) {
    TatsumakiConfig config;
    config.territory_enabled = variant != kPureKamaitachiBookV1;
    return config;
}

/*
{
  "責務": { "book_lines_text": "定跡の手順を config hash に入れる固定の文字列にする" },
  "引数": { "lines": "定跡に使う手順" },
  "戻り値": { "text": "名前・枝 ID・指し手を区切り文字で連結した文字列（空の定跡は空文字）" }
}
*/
std::string book_lines_text(const std::vector<CanonicalLine>& lines) {
    std::string text;
    for (const CanonicalLine& line : lines) {
        text += line.name + "|" + line.branch_id + "|";
        for (const std::string& usi : line.usi) {
            text += usi + " ";
        }
        text += ";";
    }
    return text;
}

} // namespace

/*
{
  "責務": { "make_pure_variant_engine": "Pure/Reference の個体名に対応する定跡版 Engine を作る" },
  "処理": [
    "個体名に応じて定跡の手順を決め（pure_variant_book_lines）、InMemoryOpeningProvider を作る",
    "個体名と定跡、fallback 設定（pure_variant_fallback）で PureBookEngine を作る"
  ],
  "引数": { "variant": "Pure/Reference の個体名", "lines": "取り込み済みの定跡の手順" },
  "戻り値": { "engine": "PureBookEngine。name() は個体名と同じ" },
  "エラー": { "std::invalid_argument": "個体名が未知" }
}
*/
std::unique_ptr<PureBookEngine> make_pure_variant_engine(std::string_view variant,
                                                         const std::vector<CanonicalLine>& lines) {
    const std::vector<CanonicalLine> book_lines = pure_variant_book_lines(variant, lines);
    auto book = std::make_shared<opening::InMemoryOpeningProvider>(build_canonical_book(book_lines));
    return std::make_unique<PureBookEngine>(std::string(variant), book, pure_variant_fallback(variant));
}

/*
{
  "責務": { "make_pure_participant": "Pure/Reference の個体を Registry 用に作る（定跡の内容と fallback 設定を config hash に入れる）" },
  "処理": [
    "make_pure_variant_engine と同じ定跡の手順を使う（領域なし版は定跡ありの手順、領域つき定跡なし版は空）",
    "family と model_id に個体名を入れる",
    "定跡の手順と fallback 設定を search_config_hash に入れ、ID を設定する"
  ],
  "引数": { "variant": "Pure/Reference の個体名", "lines": "取り込み済みの定跡の手順" },
  "戻り値": { "participant": "config hash と ID を設定した個体" },
  "エラー": { "std::invalid_argument": "個体名が未知" }
}
*/
best::Participant make_pure_participant(std::string_view variant, const std::vector<CanonicalLine>& lines) {
    const std::vector<CanonicalLine> book_lines = pure_variant_book_lines(variant, lines);
    const TatsumakiConfig fallback = pure_variant_fallback(variant);
    best::Participant participant;
    participant.kind = best::ParticipantKind::classical;
    participant.family = std::string(variant);
    participant.layer = best::LayerType::raw;
    participant.model_id = std::string(variant);
    participant.model_version = "v1";
    participant.search_config_hash = best::compute_config_hash({
        {"book", book_lines_text(book_lines)},
        {"search_depth", std::to_string(fallback.search_depth)},
        {"node_budget", std::to_string(fallback.node_budget)},
        {"affinity_weight_cp", std::to_string(fallback.affinity_weight_cp)},
        {"affinity_bonus_cap_cp", std::to_string(fallback.affinity_bonus_cap_cp)},
        {"safety_floor_cp", std::to_string(fallback.safety_floor_cp)},
        {"recovery_bonus_cp", std::to_string(fallback.recovery_bonus_cp)},
        {"recovery_bonus_cap_cp", std::to_string(fallback.recovery_bonus_cap_cp)},
        {"territory_enabled", fallback.territory_enabled ? "true" : "false"},
        {"evaluator", "material"},
    });
    participant.orchestrator_config_hash = best::compute_config_hash({{"mode", "none"}});
    participant.time_control_config_hash = best::compute_config_hash({{"limit", "node_or_time_limit"}});
    participant.id = best::participant_id(participant);
    return participant;
}

} // namespace kadoka::shogi::tatsumaki
