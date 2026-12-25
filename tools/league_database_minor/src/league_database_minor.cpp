#include "kadoka/league_database_minor/league_database_minor.hpp"

#include "kadoka/movegen.hpp"
#include "kadoka/repetition.hpp"
#include "kadoka/terminal.hpp"
#include "kadoka/usi.hpp"

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace kadoka::shogi::league_database_minor {

namespace {

/* FNV-1a 64bit の素数（checksum 用、#351） */
constexpr std::uint64_t kFnvPrime = 1099511628211ULL;

/*
{
  "責務": { "same_move": "Move に等値比較が無いため、全フィールドを比べる" },
  "引数": { "lhs": "比較する一方の手", "rhs": "比較するもう一方の手" },
  "戻り値": { "same": "同じ手なら true" }
}
*/
bool same_move(const Move& lhs, const Move& rhs) {
    return lhs.from == rhs.from && lhs.to == rhs.to && lhs.drop_piece == rhs.drop_piece && lhs.promote == rhs.promote;
}

/*
{
  "責務": { "split_tokens": "SFEN 風の文字列を空白で分ける" },
  "引数": { "text": "分ける文字列" },
  "戻り値": { "tokens": "空白で区切った要素の列" }
}
*/
std::vector<std::string> split_tokens(const std::string& text) {
    std::vector<std::string> tokens;
    std::string current;
    for (const char c : text) {
        if (c == ' ') {
            tokens.push_back(current);
            current.clear();
        } else {
            current.push_back(c);
        }
    }
    tokens.push_back(current);
    return tokens;
}

/*
{
  "責務": { "fnv_add": "文字列と区切りを FNV-1a 64bit のハッシュへ取り込む" },
  "引数": { "hash": "更新するハッシュ値", "text": "取り込む文字列" },
  "副作用": { "hash": "更新される" }
}
*/
void fnv_add(std::uint64_t& hash, std::string_view text) {
    for (const char c : text) {
        hash ^= static_cast<unsigned char>(c);
        hash *= kFnvPrime;
    }
    hash ^= static_cast<std::uint64_t>('\n');
    hash *= kFnvPrime;
}

/*
{
  "責務": { "elapsed_over": "開始からの経過が時間上限に達したかを判定する" },
  "引数": { "started": "開始時刻", "limit": "時間上限（無ければ判定しない）" },
  "戻り値": { "over": "上限に達していれば true" }
}
*/
bool elapsed_over(std::chrono::steady_clock::time_point started,
                  const std::optional<std::chrono::milliseconds>& limit) {
    if (!limit) {
        return false;
    }
    return std::chrono::steady_clock::now() - started >= *limit;
}

/*
{
  "責務": { "level_name": "階層を info 用の文字列にする" },
  "引数": { "level": "階層" },
  "戻り値": { "name": "階層名" }
}
*/
std::string level_name(MinorBackoffLevel level) {
    switch (level) {
    case MinorBackoffLevel::Exact:
        return "exact";
    case MinorBackoffLevel::Fine:
        return "fine";
    case MinorBackoffLevel::Mid:
        return "mid";
    case MinorBackoffLevel::Coarse:
        return "coarse";
    case MinorBackoffLevel::GlobalPattern:
        return "global_pattern";
    }
    return "unknown";
}

/*
{
  "責務": { "tag_name": "discovery tag を info 用の文字列にする" },
  "引数": { "tag": "discovery tag" },
  "戻り値": { "name": "tag 名" }
}
*/
std::string tag_name(DiscoveryTag tag) {
    switch (tag) {
    case DiscoveryTag::None:
        return "NONE";
    case DiscoveryTag::FirstLeagueMove:
        return "FIRST_LEAGUE_MOVE";
    case DiscoveryTag::FirstExactEdge:
        return "FIRST_EXACT_EDGE";
    case DiscoveryTag::FirstContextPattern:
        return "FIRST_CONTEXT_PATTERN";
    }
    return "NONE";
}

/*
{
  "責務": { "not_immediate_forced_loss": "SAFE の guard。相手の1手で自分が詰む（合法手が無くなる）手なら false" },
  "処理": [
    "指した後の局面で相手の合法手を Core から得る",
    "相手の各手の後に、自分が終局（合法手なし）になるかを Core の終端判定で調べる",
    "一つでもあれば false、無ければ true"
  ],
  "引数": { "position": "指す前の局面", "move": "候補の合法手" },
  "戻り値": { "safe": "guard を通れば true" },
  "補足": ["1手先の判定だけを行う guard（#351）。深い forced loss は扱わない"]
}
*/
bool not_immediate_forced_loss(const Position& position, const Move& move) {
    const Color mover = position.side_to_move();
    const Position after = position.after_move(move);
    for (const Move& reply : generate_legal_moves(after)) {
        const Position next = after.after_move(reply);
        const TerminalPositionResult terminal = adjudicate_terminal_position(next);
        if (terminal.status != TerminalPositionStatus::Ongoing && terminal.loser && *terminal.loser == mover) {
            return false;
        }
    }
    return true;
}

/*
{
  "責務": { "perpetual_check_loss": "千日手判定（Core）で、指す側が連続王手の反則により負けるかを返す" },
  "処理": ["履歴の末尾に指した後の局面を足して Core の adjudicate_repetition を呼ぶ", "反則を犯した側が mover なら true"],
  "引数": { "history": "指す前までの履歴", "after": "指した後の局面", "mover": "指す側" },
  "戻り値": { "loses": "mover が連続王手の反則で負けるなら true" }
}
*/
bool perpetual_check_loss(std::span<const Position> history, const Position& after, Color mover) {
    std::vector<Position> sequence(history.begin(), history.end());
    sequence.push_back(after);
    const RepetitionResult repetition = adjudicate_repetition(sequence);
    if (repetition.status == RepetitionStatus::BlackLosesPerpetualCheck) {
        return mover == Color::Black;
    }
    if (repetition.status == RepetitionStatus::WhiteLosesPerpetualCheck) {
        return mover == Color::White;
    }
    return false;
}

} /* namespace */

/*
{
  "責務": { "exact_count": "局面キーと USI の組の出現回数を返す" },
  "引数": { "position_key": "局面キー", "usi": "指し手の USI 文字列" },
  "戻り値": { "count": "出現回数。未出現なら 0" }
}
*/
std::uint64_t LeagueDatabaseSnapshot::exact_count(const std::string& position_key, const std::string& usi) const {
    const auto position = exact_moves_.find(position_key);
    if (position == exact_moves_.end()) {
        return 0;
    }
    const auto move = position->second.find(usi);
    return move == position->second.end() ? 0 : move->second;
}

/*
{
  "責務": { "exact_known": "局面キーがリーグで指し手の記録を持つかを返す" },
  "引数": { "position_key": "局面キー" },
  "戻り値": { "known": "1 手以上の記録があれば true" }
}
*/
bool LeagueDatabaseSnapshot::exact_known(const std::string& position_key) const {
    const auto position = exact_moves_.find(position_key);
    return position != exact_moves_.end() && !position->second.empty();
}

/*
{
  "責務": { "position_visit_count": "局面キーがリーグの棋譜で到達された回数を返す" },
  "引数": { "position_key": "局面キー" },
  "戻り値": { "count": "到達回数。未到達なら 0" }
}
*/
std::uint64_t LeagueDatabaseSnapshot::position_visit_count(const std::string& position_key) const {
    const auto found = position_visits_.find(position_key);
    return found == position_visits_.end() ? 0 : found->second;
}

/*
{
  "責務": { "global_move_count": "USI 指し手がリーグ全体で指された回数を返す" },
  "引数": { "usi": "指し手の USI 文字列" },
  "戻り値": { "count": "出現回数。未出現なら 0" }
}
*/
std::uint64_t LeagueDatabaseSnapshot::global_move_count(const std::string& usi) const {
    const auto found = global_moves_.find(usi);
    return found == global_moves_.end() ? 0 : found->second;
}

/*
{
  "責務": { "global_pattern_count": "move-pattern がリーグ全体で出た回数を返す" },
  "引数": { "pattern": "move-pattern の文字列" },
  "戻り値": { "count": "出現回数。未出現なら 0" }
}
*/
std::uint64_t LeagueDatabaseSnapshot::global_pattern_count(const std::string& pattern) const {
    const auto found = global_patterns_.find(pattern);
    return found == global_patterns_.end() ? 0 : found->second;
}

/*
{
  "責務": { "context_known": "backoff 階層の文脈がリーグで記録を持つかを返す" },
  "処理": [
    "Exact は exact_known で判定する",
    "GlobalPattern は棋譜が 1 局以上あるかで判定する",
    "Fine・Mid・Coarse は文脈の合計が 1 以上かで判定する"
  ],
  "引数": { "level": "階層", "context_key": "その階層の文脈キー" },
  "戻り値": { "known": "記録があれば true" }
}
*/
bool LeagueDatabaseSnapshot::context_known(MinorBackoffLevel level, const std::string& context_key) const {
    switch (level) {
    case MinorBackoffLevel::Exact:
        return exact_known(context_key);
    case MinorBackoffLevel::GlobalPattern:
        return game_count_ > 0;
    case MinorBackoffLevel::Fine:
    case MinorBackoffLevel::Mid:
    case MinorBackoffLevel::Coarse: {
        const ContextTable& table = level == MinorBackoffLevel::Fine  ? fine_
                                    : level == MinorBackoffLevel::Mid ? mid_
                                                                      : coarse_;
        const auto found = table.context_totals.find(context_key);
        return found != table.context_totals.end() && found->second > 0;
    }
    }
    return false;
}

/*
{
  "責務": { "context_pattern_count": "文脈内での move-pattern の出現回数を返す" },
  "引数": { "level": "階層（Fine・Mid・Coarse）", "context_key": "文脈キー", "pattern": "move-pattern" },
  "戻り値": { "count": "出現回数。未出現なら 0" },
  "処理": ["Exact と GlobalPattern は文脈を持たないため global_pattern_count と同じ値を返す"]
}
*/
std::uint64_t LeagueDatabaseSnapshot::context_pattern_count(MinorBackoffLevel level, const std::string& context_key,
                                                            const std::string& pattern) const {
    if (level == MinorBackoffLevel::Exact || level == MinorBackoffLevel::GlobalPattern) {
        return global_pattern_count(pattern);
    }
    const ContextTable& table = level == MinorBackoffLevel::Fine  ? fine_
                                : level == MinorBackoffLevel::Mid ? mid_
                                                                  : coarse_;
    const auto context = table.pattern_counts.find(context_key);
    if (context == table.pattern_counts.end()) {
        return 0;
    }
    const auto found = context->second.find(pattern);
    return found == context->second.end() ? 0 : found->second;
}

/*
{
  "責務": { "snapshot_id": "凍結 snapshot の識別子を返す" },
  "戻り値": { "id": "game 数と checksum から作る文字列" }
}
*/
const std::string& LeagueDatabaseSnapshot::snapshot_id() const noexcept {
    return snapshot_id_;
}

/*
{
  "責務": { "game_count": "取り込んだ棋譜数を返す" },
  "戻り値": { "count": "棋譜数" }
}
*/
std::uint64_t LeagueDatabaseSnapshot::game_count() const noexcept {
    return game_count_;
}

/*
{
  "責務": { "checksum": "取り込んだ棋譜列のハッシュを返す" },
  "戻り値": { "checksum": "FNV-1a 64bit の値" }
}
*/
std::uint64_t LeagueDatabaseSnapshot::checksum() const noexcept {
    return checksum_;
}

/*
{
  "責務": { "add_game": "1 局の開始局面と指し手列を取り込む" },
  "処理": [
    "各手を Core の合法手と照合し、合法なら局面を進める。途中で不正な手があれば何も取り込まない",
    "到達した局面、手の出現、move-pattern、文脈を集計する",
    "開始局面と指し手で checksum を更新する"
  ],
  "引数": { "start": "開始局面", "moves": "指し手列" },
  "副作用": { "snapshot_": "集計表が更新される" },
  "エラー": { "std::invalid_argument": "途中の手が合法手でない場合" }
}
*/
void LeagueDatabaseSnapshotBuilder::add_game(const Position& start, std::span<const Move> moves) {
    /* 途中で失敗しても表を汚さないよう、先に全手を検査して記録を作る */
    struct Step {
        std::string position_key;
        std::string usi;
        std::string pattern;
        std::string fine;
        std::string mid;
        std::string coarse;
        std::string after_key;
    };
    std::vector<Step> steps;
    steps.reserve(moves.size());
    Position current = start;
    for (const Move& move : moves) {
        const std::vector<Move> legal = generate_legal_moves(current);
        const bool found = std::any_of(legal.begin(), legal.end(),
                                       [&move](const Move& candidate) { return same_move(candidate, move); });
        if (!found) {
            throw std::invalid_argument("league game contains an illegal move");
        }
        Step step;
        step.position_key = position_key(current);
        step.usi = move_to_usi(move);
        step.pattern = move_pattern(current, move);
        step.fine = context_key(MinorBackoffLevel::Fine, current);
        step.mid = context_key(MinorBackoffLevel::Mid, current);
        step.coarse = context_key(MinorBackoffLevel::Coarse, current);
        current = current.after_move(move);
        step.after_key = position_key(current);
        steps.push_back(std::move(step));
    }

    /* 検査が終わってから表へ反映する */
    snapshot_.game_count_ += 1;
    fnv_add(snapshot_.checksum_, position_key(start));
    snapshot_.position_visits_[position_key(start)] += 1;
    for (const Step& step : steps) {
        fnv_add(snapshot_.checksum_, step.usi);
        snapshot_.position_visits_[step.after_key] += 1;
        snapshot_.exact_moves_[step.position_key][step.usi] += 1;
        snapshot_.global_moves_[step.usi] += 1;
        snapshot_.global_patterns_[step.pattern] += 1;
        const std::string* contexts[3] = {&step.fine, &step.mid, &step.coarse};
        LeagueDatabaseSnapshot::ContextTable* tables[3] = {&snapshot_.fine_, &snapshot_.mid_, &snapshot_.coarse_};
        for (std::size_t index = 0; index < 3; ++index) {
            tables[index]->context_totals[*contexts[index]] += 1;
            tables[index]->pattern_counts[*contexts[index]][step.pattern] += 1;
        }
    }
}

/*
{
  "責務": { "freeze": "集計済みの表から不変の snapshot を作る" },
  "処理": ["表を複製し、snapshot_id を game 数と checksum から作る", "shared_ptr<const> で返す"],
  "戻り値": { "snapshot": "凍結された snapshot" }
}
*/
std::shared_ptr<const LeagueDatabaseSnapshot> LeagueDatabaseSnapshotBuilder::freeze() const {
    LeagueDatabaseSnapshot frozen = snapshot_;
    static constexpr std::string_view kHex = "0123456789abcdef";
    std::string hex;
    for (int shift = 60; shift >= 0; shift -= 4) {
        hex.push_back(kHex[(frozen.checksum_ >> shift) & 0xFU]);
    }
    frozen.snapshot_id_ = "g" + std::to_string(frozen.game_count_) + "-" + hex;
    return std::make_shared<const LeagueDatabaseSnapshot>(std::move(frozen));
}

/*
{
  "責務": { "position_key": "局面の同一性を表すキーを作る。手数は含めない" },
  "処理": ["SFEN から手数（最後のトークン）を除いた文字列を返す"],
  "引数": { "position": "キーを作る局面" },
  "戻り値": { "key": "盤面・持ち駒・手番を表す文字列" }
}
*/
std::string position_key(const Position& position) {
    const std::string sfen = position.to_sfen();
    const std::size_t last_space = sfen.rfind(' ');
    return last_space == std::string::npos ? sfen : sfen.substr(0, last_space);
}

/*
{
  "責務": { "context_key": "階層の文脈キーを作る" },
  "処理": [
    "Exact は position_key を使う",
    "Fine は手番と盤面（持ち駒を除く）",
    "Mid は手番と持ち駒",
    "Coarse は手番と手数の帯（ply / 32）",
    "GlobalPattern は空文字列"
  ],
  "引数": { "level": "階層", "position": "対象の局面" },
  "戻り値": { "key": "文脈キー" }
}
*/
std::string context_key(MinorBackoffLevel level, const Position& position) {
    switch (level) {
    case MinorBackoffLevel::Exact:
        return position_key(position);
    case MinorBackoffLevel::GlobalPattern:
        return "";
    case MinorBackoffLevel::Coarse:
        /* 手数の帯幅は 32 手（#351） */
        return std::string(position.side_to_move() == Color::Black ? "b" : "w") + ":" +
               std::to_string(position.ply() / 32);
    case MinorBackoffLevel::Fine:
    case MinorBackoffLevel::Mid: {
        const std::vector<std::string> tokens = split_tokens(position.to_sfen());
        if (tokens.size() < 3) {
            throw std::logic_error("sfen must have board, side and hands");
        }
        if (level == MinorBackoffLevel::Fine) {
            return tokens[1] + " " + tokens[0];
        }
        return tokens[1] + " " + tokens[2];
    }
    }
    return "";
}

/*
{
  "責務": { "move_pattern": "指し手を局面に依らない形（駒種・相対位置・成り・打ち）で表す" },
  "処理": [
    "打つ手は D:駒種:打つ先の段",
    "動かす手は M:駒種:相対筋:相対段:成り の形で、相対筋と相対段は to - from"
  ],
  "引数": { "position": "指す前の局面", "move": "合法手" },
  "戻り値": { "pattern": "move-pattern の文字列" }
}
*/
std::string move_pattern(const Position& position, const Move& move) {
    if (move.is_drop()) {
        return "D:" + std::to_string(static_cast<int>(move.drop_piece)) + ":" + std::to_string(move.to.rank);
    }
    const Square from = *move.from;
    const int file_delta = static_cast<int>(move.to.file) - static_cast<int>(from.file);
    const int rank_delta = static_cast<int>(move.to.rank) - static_cast<int>(from.rank);
    const int piece = static_cast<int>(position.at(from).type);
    return "M:" + std::to_string(piece) + ":" + std::to_string(file_delta) + ":" + std::to_string(rank_delta) + ":" +
           (move.promote ? "1" : "0");
}

/*
{
  "責務": { "canonical_legal_moves": "合法手を Core から得て、USI 文字列の昇順に並べる（決定的な順序）" },
  "処理": ["generate_legal_moves で合法手を得る", "move_to_usi の文字列で昇順に並べる"],
  "引数": { "position": "対象の局面" },
  "戻り値": { "moves": "合法手の列（昇順）" }
}
*/
std::vector<Move> canonical_legal_moves(const Position& position) {
    std::vector<std::pair<std::string, Move>> keyed;
    for (const Move& move : generate_legal_moves(position)) {
        keyed.emplace_back(move_to_usi(move), move);
    }
    std::sort(keyed.begin(), keyed.end(), [](const auto& lhs, const auto& rhs) { return lhs.first < rhs.first; });
    std::vector<Move> moves;
    moves.reserve(keyed.size());
    for (const auto& entry : keyed) {
        moves.push_back(entry.second);
    }
    return moves;
}

/*
{
  "責務": { "select_least_played_move": "候補の中から出現回数が最少の手を決定的に選ぶ（既定の MINOR の主選択）" },
  "処理": [
    "局面が exact で既知なら exact の出現回数、未知なら Fine・Mid・Coarse・GlobalPattern の順に最初に既知の文脈を使う",
    "その階層での出現回数（move-pattern は文脈内の回数）が最少の候補を選ぶ",
    "同点は、遷移先の局面の到達回数が少ない手、move-pattern のリーグ全体回数が少ない手、USI の昇順の順で決める",
    "Pwin や評価値は使わない"
  ],
  "引数": {
    "snapshot": "凍結された棋譜表",
    "position": "現在の局面",
    "candidates": "候補手。Core の合法手であること"
  },
  "戻り値": { "decision": "選んだ手と統計" },
  "副作用": { "なし": "表と局面は変更しない" },
  "エラー": { "std::invalid_argument": "候補が空の場合" }
}
*/
MinorDecision select_least_played_move(const LeagueDatabaseSnapshot& snapshot, const Position& position,
                                       std::span<const Move> candidates) {
    if (candidates.empty()) {
        throw std::invalid_argument("least played selection needs at least one candidate");
    }
    /* 局面が既知なら exact、未知なら文脈の粗い順に backoff する（#351） */
    const std::string key = position_key(position);
    MinorBackoffLevel level = MinorBackoffLevel::GlobalPattern;
    std::string level_context;
    if (snapshot.exact_known(key)) {
        level = MinorBackoffLevel::Exact;
        level_context = key;
    } else {
        for (const MinorBackoffLevel candidate :
             {MinorBackoffLevel::Fine, MinorBackoffLevel::Mid, MinorBackoffLevel::Coarse}) {
            const std::string context = context_key(candidate, position);
            if (snapshot.context_known(candidate, context)) {
                level = candidate;
                level_context = context;
                break;
            }
        }
    }

    struct Scored {
        Move move;
        std::string usi;
        std::uint64_t primary{0};
        std::uint64_t downstream{0};
        std::uint64_t pattern_rarity{0};
    };
    std::vector<Scored> scored;
    scored.reserve(candidates.size());
    for (const Move& move : candidates) {
        Scored entry;
        entry.move = move;
        entry.usi = move_to_usi(move);
        const std::string pattern = move_pattern(position, move);
        if (level == MinorBackoffLevel::Exact) {
            entry.primary = snapshot.exact_count(key, entry.usi);
        } else {
            entry.primary = snapshot.context_pattern_count(level, level_context, pattern);
        }
        entry.downstream = snapshot.position_visit_count(position_key(position.after_move(move)));
        entry.pattern_rarity = snapshot.global_pattern_count(pattern);
        scored.push_back(std::move(entry));
    }

    /* 主基準の出現回数、次に遷移先の希少性、次に move-pattern の希少性、最後に USI 昇順 */
    const auto rarer = [](const Scored& lhs, const Scored& rhs) {
        if (lhs.primary != rhs.primary) {
            return lhs.primary < rhs.primary;
        }
        if (lhs.downstream != rhs.downstream) {
            return lhs.downstream < rhs.downstream;
        }
        if (lhs.pattern_rarity != rhs.pattern_rarity) {
            return lhs.pattern_rarity < rhs.pattern_rarity;
        }
        return lhs.usi < rhs.usi;
    };
    const Scored& best = *std::min_element(scored.begin(), scored.end(), rarer);

    MinorDecision decision;
    decision.move = best.move;
    decision.level = level;
    decision.selected_count = best.primary;
    decision.zero_count_moves = static_cast<std::uint64_t>(
        std::count_if(scored.begin(), scored.end(), [](const Scored& entry) { return entry.primary == 0; }));
    if (best.primary == 0) {
        if (snapshot.global_move_count(best.usi) == 0) {
            decision.tag = DiscoveryTag::FirstLeagueMove;
        } else if (level == MinorBackoffLevel::Exact) {
            decision.tag = DiscoveryTag::FirstExactEdge;
        } else {
            decision.tag = DiscoveryTag::FirstContextPattern;
        }
    }
    return decision;
}

/*
{
  "責務": { "run_league_database_minor": "局面と履歴から合法手を得て、MINOR の選択を行う探索本体" },
  "処理": [
    "根が終端なら指さずに terminal で終える。合法手が無ければ no_legal_moves で終える",
    "合法手を canonical 順で得る。中断旗か時間上限なら先頭の合法手を返す",
    "千日手で自分が連続王手の反則により負ける手（Core の判定）を候補から外す。全て外れる場合は外さない",
    "SAFE の場合は相手の1手で詰む手を候補から外す。全て外れる場合は全合法手から選び safe_fallback を立てる",
    "select_least_played_move で選び、統計と tag を info に書く"
  ],
  "引数": {
    "position": "探索対象の局面",
    "history": "実対局の局面履歴。末尾は position と一致すること",
    "limits": "time_limit のみ使う。node_limit と depth_limit は使わない",
    "snapshot": "凍結された棋譜表",
    "config": "種別の設定",
    "cancel": "中断旗"
  },
  "戻り値": { "outcome": "探索結果と停止理由" },
  "副作用": { "なし": "局面・履歴・表は変更しない" },
  "エラー": { "std::invalid_argument": "履歴が空、または末尾が局面と一致しない" }
}
*/
MinorSearchOutcome run_league_database_minor(const Position& position, std::span<const Position> history,
                                             const SearchLimits& limits, const LeagueDatabaseSnapshot& snapshot,
                                             const LeagueDatabaseMinorConfig& config, const std::atomic<bool>& cancel) {
    if (history.empty() || !detail::same_position(history.back(), position)) {
        throw std::invalid_argument("search request history must end at the searched position");
    }
    MinorSearchOutcome outcome;
    const auto started = std::chrono::steady_clock::now();
    const std::string variant = config.variant == MinorVariant::Safe ? "safe" : "official";

    const TerminalPositionResult root_terminal = adjudicate_terminal_position(position);
    if (root_terminal.status != TerminalPositionStatus::Ongoing) {
        outcome.stop = "terminal";
        outcome.result.info = "league_database_minor stop=terminal";
        return outcome;
    }
    const std::vector<Move> legal = canonical_legal_moves(position);
    if (legal.empty()) {
        outcome.stop = "no_legal_moves";
        outcome.result.info = "league_database_minor stop=no_legal_moves";
        return outcome;
    }

    /* 中断・時間切れでも合法手を返す。先頭の合法手は canonical 順なので決定的 */
    outcome.result.best_move = legal.front();
    if (cancel.load(std::memory_order_relaxed)) {
        outcome.stop = "cancel";
        outcome.result.info = "league_database_minor stop=cancel";
        return outcome;
    }
    if (elapsed_over(started, limits.time_limit)) {
        outcome.stop = "time_limit";
        outcome.result.info = "league_database_minor stop=time_limit";
        return outcome;
    }

    const Color mover = position.side_to_move();
    std::vector<Move> candidates;
    for (const Move& move : legal) {
        if (!perpetual_check_loss(history, position.after_move(move), mover)) {
            candidates.push_back(move);
        }
    }
    if (candidates.empty()) {
        candidates = legal;
    }

    if (config.variant == MinorVariant::Safe) {
        std::vector<Move> safe;
        for (const Move& move : candidates) {
            if (not_immediate_forced_loss(position, move)) {
                safe.push_back(move);
            }
        }
        if (safe.empty()) {
            outcome.safe_fallback = true;
        } else {
            candidates = safe;
        }
    }

    outcome.decision = select_least_played_move(snapshot, position, candidates);
    outcome.stop = "decided";
    outcome.result.best_move = outcome.decision.move;
    outcome.result.info =
        "league_database_minor stop=decided variant=" + variant + " level=" + level_name(outcome.decision.level) +
        " count=" + std::to_string(outcome.decision.selected_count) +
        " zero=" + std::to_string(outcome.decision.zero_count_moves) + " tag=" + tag_name(outcome.decision.tag) +
        " candidates=" + std::to_string(candidates.size()) + " snapshot=" + snapshot.snapshot_id() +
        " safe_fallback=" + std::string(outcome.safe_fallback ? "1" : "0");
    return outcome;
}

/*
{
  "責務": { "LeagueDatabaseMinorEngine": "snapshot と設定を受けて Engine を作る" },
  "引数": { "snapshot": "凍結された棋譜表。null は不可", "config": "種別の設定" },
  "エラー": { "std::invalid_argument": "snapshot が null" }
}
*/
LeagueDatabaseMinorEngine::LeagueDatabaseMinorEngine(std::shared_ptr<const LeagueDatabaseSnapshot> snapshot,
                                                     LeagueDatabaseMinorConfig config)
    : snapshot_(std::move(snapshot)), config_(config) {
    if (!snapshot_) {
        throw std::invalid_argument("league database minor needs a frozen snapshot");
    }
}

/*
{
  "責務": { "name": "種別に応じた個体名を返す" },
  "戻り値": { "name": "Official は league_database_minor、Safe は league_database_minor_safe" }
}
*/
std::string LeagueDatabaseMinorEngine::name() const {
    return config_.variant == MinorVariant::Safe ? "league_database_minor_safe" : "league_database_minor";
}

/*
{
  "責務": { "search": "履歴なしの探索。局面だけを履歴とみなして探索本体へ渡す" },
  "引数": { "position": "探索対象の局面", "limits": "探索の上限" },
  "戻り値": { "result": "探索結果" }
}
*/
SearchResult LeagueDatabaseMinorEngine::search(const Position& position, const SearchLimits& limits) {
    const Position single[1] = {position};
    const SearchRequest request{position, limits, SearchHistoryView{std::span<const Position>(single, 1)}};
    return search(request);
}

/*
{
  "責務": { "history_aware": "千日手判定に履歴を使うため true を返す" },
  "戻り値": { "aware": "true" }
}
*/
bool LeagueDatabaseMinorEngine::history_aware() const {
    return true;
}

/*
{
  "責務": { "search": "履歴つきの探索要求を処理する" },
  "引数": { "request": "局面・上限・履歴" },
  "戻り値": { "result": "探索結果" },
  "エラー": { "std::invalid_argument": "履歴が空、または末尾が局面と一致しない" }
}
*/
SearchResult LeagueDatabaseMinorEngine::search(const SearchRequest& request) {
    return run_league_database_minor(request.position, request.history.positions, request.limits, *snapshot_, config_,
                                     cancel_)
        .result;
}

/*
{
  "責務": { "request_cancel": "実行中または次の探索へ中断を要求する" },
  "副作用": { "cancel_": "true になる" }
}
*/
void LeagueDatabaseMinorEngine::request_cancel() noexcept {
    cancel_.store(true, std::memory_order_relaxed);
}

/*
{
  "責務": { "clear_cancel": "中断要求を取り消す" },
  "副作用": { "cancel_": "false になる" }
}
*/
void LeagueDatabaseMinorEngine::clear_cancel() noexcept {
    cancel_.store(false, std::memory_order_relaxed);
}

/*
{
  "責務": { "cancel_requested": "中断要求が立っているかを返す" },
  "戻り値": { "requested": "旗が立っていれば true" }
}
*/
bool LeagueDatabaseMinorEngine::cancel_requested() const noexcept {
    return cancel_.load(std::memory_order_relaxed);
}

} /* namespace kadoka::shogi::league_database_minor */
