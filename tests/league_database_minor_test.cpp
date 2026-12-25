#undef NDEBUG
#include "kadoka/league_database_minor/league_database_minor.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/usi.hpp"

#include <atomic>
#include <cassert>
#include <chrono>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

using namespace kadoka::shogi;
using namespace kadoka::shogi::league_database_minor;

namespace {

/*
{
  "責務": { "usi_move": "USI 文字列から、その局面の合法手を得る（テスト用）" },
  "引数": { "position": "局面", "text": "USI 文字列" },
  "戻り値": { "move": "合法手。見つからなければ例外" }
}
*/
Move usi_move(const Position& position, const std::string& text) {
    const std::optional<Move> move = move_from_usi(position, text);
    if (!move) {
        throw std::logic_error("test move is not legal: " + text);
    }
    return *move;
}

/*
{
  "責務": { "same_move": "Move に等値比較が無いため、全フィールドを比べる（テスト用）" },
  "引数": { "lhs": "一方の手", "rhs": "もう一方の手" },
  "戻り値": { "same": "同じ手なら true" }
}
*/
bool same_move(const Move& lhs, const Move& rhs) {
    return lhs.from == rhs.from && lhs.to == rhs.to && lhs.drop_piece == rhs.drop_piece && lhs.promote == rhs.promote;
}

/*
{
  "責務": { "build_snapshot": "指定の棋譜列を startpos から取り込み、凍結する（テスト用）" },
  "引数": { "games": "USI の指し手列の列" },
  "戻り値": { "snapshot": "凍結された snapshot" }
}
*/
std::shared_ptr<const LeagueDatabaseSnapshot> build_snapshot(const std::vector<std::vector<std::string>>& games) {
    LeagueDatabaseSnapshotBuilder builder;
    for (const auto& game : games) {
        Position position = Position::startpos();
        std::vector<Move> moves;
        for (const std::string& text : game) {
            const Move move = usi_move(position, text);
            moves.push_back(move);
            position = position.after_move(move);
        }
        builder.add_game(Position::startpos(), moves);
    }
    return builder.freeze();
}

/*
{
  "責務": { "legal_contains": "指定の手が Core の合法手に含まれるかを返す（テスト用）" },
  "引数": { "position": "局面", "move": "調べる手" },
  "戻り値": { "contains": "含まれれば true" }
}
*/
bool legal_contains(const Position& position, const Move& move) {
    for (const Move& legal : generate_legal_moves(position)) {
        if (same_move(legal, move)) {
            return true;
        }
    }
    return false;
}

void test_zero_count_move_is_selected() {
    /* リーグでは 7g7f だけが 1 回指されている。0 回の合法手が argmin として選ばれること */
    const auto snapshot = build_snapshot({{"7g7f"}});
    const Position start = Position::startpos();
    const std::vector<Move> legal = canonical_legal_moves(start);
    const MinorDecision decision = select_least_played_move(*snapshot, start, legal);
    assert(decision.level == MinorBackoffLevel::Exact);
    assert(decision.selected_count == 0);
    assert(move_to_usi(decision.move) != "7g7f");
    assert(decision.zero_count_moves == legal.size() - 1);
    assert(decision.tag == DiscoveryTag::FirstLeagueMove);
}

void test_selected_move_is_legal_and_deterministic() {
    const auto snapshot = build_snapshot({{"7g7f", "3c3d"}, {"2g2f"}});
    const Position start = Position::startpos();
    const std::vector<Position> history_first{start};
    const std::atomic<bool> cancel{false};
    const SearchLimits limits{};
    const MinorSearchOutcome first =
        run_league_database_minor(start, history_first, limits, *snapshot, LeagueDatabaseMinorConfig{}, cancel);
    const MinorSearchOutcome second =
        run_league_database_minor(start, history_first, limits, *snapshot, LeagueDatabaseMinorConfig{}, cancel);
    assert(legal_contains(start, first.result.best_move));
    assert(same_move(first.result.best_move, second.result.best_move));
    assert(first.result.info == second.result.info);
    assert(first.stop == "decided");
}

void test_illegal_game_is_rejected_without_changes() {
    LeagueDatabaseSnapshotBuilder builder;
    builder.add_game(Position::startpos(), std::vector<Move>{usi_move(Position::startpos(), "7g7f")});
    /* 5e から 5d への移動は startpos に駒が無いので不正 */
    const Move illegal{Square{5, 5}, Square{5, 4}, PieceType::None, false};
    bool thrown = false;
    try {
        builder.add_game(Position::startpos(), std::vector<Move>{illegal});
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    assert(thrown);
    const auto frozen = builder.freeze();
    assert(frozen->game_count() == 1);
}

void test_unknown_position_backs_off_in_order() {
    /* 黒番のまま局面が変わった（盤面は未知、持ち駒と手番は既知）。Fine は外れ、Mid で既知になる */
    const auto snapshot = build_snapshot({{"7g7f", "3c3d"}});
    const Position start = Position::startpos();
    const Position after_pair = start.after_move(usi_move(start, "7g7f"))
                                    .after_move(usi_move(start.after_move(usi_move(start, "7g7f")), "3c3d"));
    const std::vector<Move> legal = canonical_legal_moves(after_pair);
    const MinorDecision decision = select_least_played_move(*snapshot, after_pair, legal);
    assert(decision.level == MinorBackoffLevel::Mid);
}

void test_unknown_side_uses_global_pattern() {
    /* 後手番の局面は記録が無いため、最後の global move-pattern まで backoff する */
    const auto snapshot = build_snapshot({{"7g7f"}});
    const Position white_turn = Position::startpos().after_move(usi_move(Position::startpos(), "7g7f"));
    const std::vector<Move> legal = canonical_legal_moves(white_turn);
    const MinorDecision decision = select_least_played_move(*snapshot, white_turn, legal);
    assert(decision.level == MinorBackoffLevel::GlobalPattern);
    assert(legal_contains(white_turn, decision.move));
}

void test_coverage_is_consumed_by_own_game() {
    /* 自分の棋譜を取り込んだ次の snapshot では、同じ手が 0 回の手として優先されない */
    const Position start = Position::startpos();
    const auto before = build_snapshot({{"7g7f"}});
    const std::vector<Move> legal = canonical_legal_moves(start);
    const MinorDecision first = select_least_played_move(*before, start, legal);
    assert(first.selected_count == 0);

    LeagueDatabaseSnapshotBuilder builder;
    builder.add_game(start, std::vector<Move>{usi_move(start, "7g7f")});
    builder.add_game(start, std::vector<Move>{first.move});
    const auto after = builder.freeze();
    assert(after->exact_count(position_key(start), move_to_usi(first.move)) == 1);
    const MinorDecision second = select_least_played_move(*after, start, legal);
    assert(!same_move(second.move, first.move));
    assert(second.selected_count == 0);
}

void test_snapshot_identity_and_checksum() {
    const auto a = build_snapshot({{"7g7f"}, {"2g2f"}});
    const auto b = build_snapshot({{"7g7f"}, {"2g2f"}});
    const auto c = build_snapshot({{"2g2f"}, {"7g7f"}});
    assert(a->snapshot_id() == b->snapshot_id());
    assert(a->checksum() == b->checksum());
    assert(a->snapshot_id() != c->snapshot_id() || a->checksum() != c->checksum());
    assert(a->game_count() == 2);
}

void test_zero_legal_moves_are_never_illegal() {
    const auto snapshot = build_snapshot({{"7g7f"}});
    const Position start = Position::startpos();
    const std::vector<Position> history{start};
    const std::atomic<bool> cancel{false};
    const MinorSearchOutcome outcome =
        run_league_database_minor(start, history, SearchLimits{}, *snapshot, LeagueDatabaseMinorConfig{}, cancel);
    assert(legal_contains(start, outcome.result.best_move));
}

void test_cancel_and_time_limit_return_legal_move() {
    const auto snapshot = build_snapshot({{"7g7f"}});
    const Position start = Position::startpos();
    const std::vector<Position> history{start};
    const std::atomic<bool> cancelled{true};
    const MinorSearchOutcome cancel_outcome =
        run_league_database_minor(start, history, SearchLimits{}, *snapshot, LeagueDatabaseMinorConfig{}, cancelled);
    assert(cancel_outcome.stop == "cancel");
    assert(legal_contains(start, cancel_outcome.result.best_move));

    const std::atomic<bool> running{false};
    SearchLimits zero_time;
    zero_time.time_limit = std::chrono::milliseconds(0);
    const MinorSearchOutcome time_outcome =
        run_league_database_minor(start, history, zero_time, *snapshot, LeagueDatabaseMinorConfig{}, running);
    assert(time_outcome.stop == "time_limit");
    assert(legal_contains(start, time_outcome.result.best_move));
}

void test_engine_name_and_validation() {
    const auto snapshot = build_snapshot({{"7g7f"}});
    LeagueDatabaseMinorEngine official(snapshot);
    LeagueDatabaseMinorEngine safe(snapshot, LeagueDatabaseMinorConfig{MinorVariant::Safe});
    assert(official.name() == "league_database_minor");
    assert(safe.name() == "league_database_minor_safe");
    assert(official.history_aware());

    bool thrown = false;
    try {
        LeagueDatabaseMinorEngine empty(nullptr);
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    assert(thrown);

    const Position start = Position::startpos();
    official.request_cancel();
    assert(official.cancel_requested());
    const SearchResult result = official.search(start, SearchLimits{});
    assert(legal_contains(start, result.best_move));
    official.clear_cancel();
    assert(!official.cancel_requested());
}

void test_safe_variant_returns_legal_move() {
    const auto snapshot = build_snapshot({{"7g7f", "3c3d"}});
    LeagueDatabaseMinorEngine safe(snapshot, LeagueDatabaseMinorConfig{MinorVariant::Safe});
    const Position start = Position::startpos();
    const std::vector<Position> history{start};
    const SearchRequest request{start, SearchLimits{}, SearchHistoryView{std::span<const Position>(history)}};
    const SearchResult result = safe.search(request);
    assert(legal_contains(start, result.best_move));
}

void test_empty_candidates_throws() {
    const auto snapshot = build_snapshot({});
    bool thrown = false;
    try {
        (void)select_least_played_move(*snapshot, Position::startpos(), std::vector<Move>{});
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    assert(thrown);
}

} /* namespace */

int main() {
    test_zero_count_move_is_selected();
    test_selected_move_is_legal_and_deterministic();
    test_illegal_game_is_rejected_without_changes();
    test_unknown_position_backs_off_in_order();
    test_unknown_side_uses_global_pattern();
    test_coverage_is_consumed_by_own_game();
    test_snapshot_identity_and_checksum();
    test_zero_legal_moves_are_never_illegal();
    test_cancel_and_time_limit_return_legal_move();
    test_engine_name_and_validation();
    test_safe_variant_returns_legal_move();
    test_empty_candidates_throws();
    return 0;
}
