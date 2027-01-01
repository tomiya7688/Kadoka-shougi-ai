#undef NDEBUG
#include "kadoka/best/participant_registry.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/trend_machine/trend_machine.hpp"
#include "kadoka/usi.hpp"

#include <cassert>
#include <cstdint>
#include <set>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

using namespace kadoka::shogi;
using namespace kadoka::shogi::trend_machine;

namespace {

constexpr std::string_view kStartSfen = "lnsgkgsnl/1r5b1/ppppppppp/9/9/9/PPPPPPPPP/1B5R1/LNSGKGSNL b - 1";
constexpr std::string_view kStartSfenLaterPly = "lnsgkgsnl/1r5b1/ppppppppp/9/9/9/PPPPPPPPP/1B5R1/LNSGKGSNL b - 40";

// 処理: USI 文字列を、指定局面の合法手として解決する。解決できなければ検査を失敗させる。
Move usi_move(const Position& position, std::string_view text) {
    const std::optional<Move> move = move_from_usi(position, text);
    assert(move.has_value());
    return *move;
}

// 処理: 指定の手が局面の合法手に含まれるかを確かめる。
bool is_legal(const Position& position, const Move& move) {
    for (const Move& candidate : generate_legal_moves(position)) {
        if (same_move(candidate, move)) {
            return true;
        }
    }
    return false;
}

// 処理: 完全一致の局面では、最後に観測された相手の手を指すことを確かめる（最新性・頻度より最後の1回）。
void latest_observation_is_imitated_not_frequency() {
    const Position start = Position::from_sfen(std::string(kStartSfen));
    TrendMemory memory;
    for (int index = 0; index < 3; ++index) {
        memory.observe(start, usi_move(start, "7g7f"), "A", "g1");
    }
    const std::uint64_t last = memory.observe(start, usi_move(start, "2g2f"), "B", "g2");
    assert(last == 4);

    const TrendSelection selection = select_trend_move(start, memory, TrendScope::Global, "", 7);
    assert(selection.reason == "trend_hit");
    assert(move_to_usi(selection.move) == "2g2f");
    assert(selection.trend_age_sequence.has_value() && *selection.trend_age_sequence == 0);
}

// 処理: 未観測の局面は seed 付きの一様ランダムで合法手を選び、同じ seed なら同じ手になることを確かめる。
void cold_start_is_random_legal_and_reproducible() {
    const Position start = Position::from_sfen(std::string(kStartSfen));
    const TrendMemory memory;

    std::set<std::string> distinct;
    for (std::uint64_t seed = 1; seed <= 20; ++seed) {
        const TrendSelection first = select_trend_move(start, memory, TrendScope::Global, "", seed);
        const TrendSelection second = select_trend_move(start, memory, TrendScope::Global, "", seed);
        assert(first.reason == "random_unobserved");
        assert(!first.trend_age_sequence.has_value());
        assert(is_legal(start, first.move));
        assert(move_to_usi(first.move) == move_to_usi(second.move));
        distinct.insert(move_to_usi(first.move));
    }
    assert(distinct.size() >= 2);
}

// 処理: 完全一致でない局面（盤面が1手進んだ局面）では観測を使わず、未観測として扱うことを確かめる。
void exact_match_only_uses_the_same_board() {
    const Position start = Position::from_sfen(std::string(kStartSfen));
    TrendMemory memory;
    memory.observe(start, usi_move(start, "7g7f"), "A", "g1");

    const Position after = start.after_move(usi_move(start, "7g7f"));
    const TrendSelection selection = select_trend_move(after, memory, TrendScope::Global, "", 3);
    assert(selection.reason == "random_unobserved");
    assert(is_legal(after, selection.move));
}

// 処理: 手数（ply）だけが違う同一盤面は同じ PositionKey になり、完全一致として引けることを確かめる。
void position_key_ignores_ply() {
    const Position start = Position::from_sfen(std::string(kStartSfen));
    const Position later = Position::from_sfen(std::string(kStartSfenLaterPly));
    assert(canonical_position_key(start) == canonical_position_key(later));

    TrendMemory memory;
    memory.observe(start, usi_move(start, "7g7f"), "A", "g1");
    const TrendSelection selection = select_trend_move(later, memory, TrendScope::Global, "", 3);
    assert(selection.reason == "trend_hit");
    assert(move_to_usi(selection.move) == "7g7f");
}

// 処理: PerOpponent では相手ごとの最新を使い、Global では全相手横断の最新を使うことを確かめる。
void per_opponent_scope_separates_latest_moves() {
    const Position start = Position::from_sfen(std::string(kStartSfen));
    TrendMemory memory;
    memory.observe(start, usi_move(start, "7g7f"), "A", "g1");
    memory.observe(start, usi_move(start, "2g2f"), "B", "g2");

    const TrendSelection global = select_trend_move(start, memory, TrendScope::Global, "A", 5);
    assert(global.reason == "trend_hit");
    assert(move_to_usi(global.move) == "2g2f");

    const TrendSelection per_a = select_trend_move(start, memory, TrendScope::PerOpponent, "A", 5);
    assert(per_a.reason == "trend_hit");
    assert(move_to_usi(per_a.move) == "7g7f");

    const TrendSelection per_c = select_trend_move(start, memory, TrendScope::PerOpponent, "C", 5);
    assert(per_c.reason == "random_unobserved");
}

// 処理: 合法手でない観測は DB に入れず、例外で拒否することを確かめる。
void illegal_observation_is_rejected_without_changes() {
    const Position start = Position::from_sfen(std::string(kStartSfen));
    TrendMemory memory;
    Move illegal{};
    illegal.from = Square{5, 5};
    illegal.to = Square{5, 4};

    bool rejected = false;
    try {
        memory.observe(start, illegal, "A", "g1");
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    assert(rejected);
    assert(memory.observation_count() == 0);
    assert(memory.max_sequence_id() == 0);
}

// 処理: 保存された最新手が現局面で不合法なら、記録を使わず合法手からランダムに選ぶことを確かめる。
void illegal_latest_falls_back_to_random_legal_move() {
    const Position start = Position::from_sfen(std::string(kStartSfen));
    Move illegal{};
    illegal.from = Square{5, 5};
    illegal.to = Square{5, 4};

    const std::vector<TrendObservation> stored = {
        TrendObservation{canonical_position_key(start), illegal, 1, "A", "g1"},
    };
    const TrendMemory memory = TrendMemory::replay(stored);

    const TrendSelection selection = select_trend_move(start, memory, TrendScope::Global, "", 9);
    assert(selection.reason == "random_illegal_latest");
    assert(is_legal(start, selection.move));
    assert(selection.trend_age_sequence.has_value() && *selection.trend_age_sequence == 0);
}

// 処理: 観測ログを順不同で replay しても、ライブで作った索引と同じ最新手になり、重複・0 の順序番号は拒否することを確かめる。
void replay_rebuilds_latest_index_and_rejects_bad_sequences() {
    const Position start = Position::from_sfen(std::string(kStartSfen));
    TrendMemory live;
    live.observe(start, usi_move(start, "7g7f"), "A", "g1");
    live.observe(start, usi_move(start, "2g2f"), "B", "g2");

    std::vector<TrendObservation> shuffled = live.log();
    std::swap(shuffled[0], shuffled[1]);
    const TrendMemory replayed = TrendMemory::replay(shuffled);
    assert(replayed.observation_count() == 2);
    assert(replayed.max_sequence_id() == 2);
    assert(replayed.position_count() == 1);

    const std::optional<TrendObservation> latest = replayed.latest(start, TrendScope::Global, "");
    assert(latest.has_value() && move_to_usi(latest->move) == "2g2f");

    bool duplicate_rejected = false;
    try {
        static_cast<void>(TrendMemory::replay({shuffled[0], shuffled[0]}));
    } catch (const std::invalid_argument&) {
        duplicate_rejected = true;
    }
    assert(duplicate_rejected);

    bool zero_rejected = false;
    try {
        static_cast<void>(
            TrendMemory::replay({TrendObservation{canonical_position_key(start), shuffled[0].move, 0, "A", "g1"}}));
    } catch (const std::invalid_argument&) {
        zero_rejected = true;
    }
    assert(zero_rejected);
}

// 処理: TrendMachineEngine が合法手を返し、同じ入力では同じ手と名前を返すことを確かめる。
void engine_returns_reproducible_legal_move() {
    const Position start = Position::from_sfen(std::string(kStartSfen));
    TrendMemory memory;
    memory.observe(start, usi_move(start, "2g2f"), "A", "g2");

    TrendMachineEngine engine(memory, TrendMachineConfig{TrendScope::Global, "", 11});
    assert(engine.name() == "pure_latest_opponent_move_v1");
    const SearchResult first = engine.search(start, SearchLimits{});
    const SearchResult second = engine.search(start, SearchLimits{});
    assert(first.info == "trend_hit");
    assert(move_to_usi(first.best_move) == "2g2f");
    assert(move_to_usi(first.best_move) == move_to_usi(second.best_move));
    assert(is_legal(start, first.best_move));
    assert(engine.memory().observation_count() == 1);
}

// 処理: snapshot_upto は指定時点までの観測だけを持ち、未来の観測を混ぜず、元の DB を変えないことを確かめる。
void snapshot_hides_future_observations() {
    const Position start = Position::from_sfen(std::string(kStartSfen));
    TrendMemory live;
    live.observe(start, usi_move(start, "7g7f"), "A", "g1");
    live.observe(start, usi_move(start, "2g2f"), "B", "g2");

    const TrendMemory past = live.snapshot_upto(1);
    assert(past.observation_count() == 1);
    assert(past.max_sequence_id() == 1);
    const std::optional<TrendObservation> seen = past.latest(start, TrendScope::Global, "");
    assert(seen.has_value() && move_to_usi(seen->move) == "7g7f");

    const TrendMemory empty = live.snapshot_upto(0);
    assert(empty.observation_count() == 0);
    assert(!empty.latest(start, TrendScope::Global, "").has_value());

    assert(live.observation_count() == 2);
    assert(move_to_usi(live.latest(start, TrendScope::Global, "")->move) == "2g2f");
}

// 処理: 盤面が同じでも手番が違えば別の局面として扱い、完全一致で引かないことを確かめる。
void side_to_move_flip_is_a_different_position() {
    const Position black_to_move = Position::from_sfen(std::string(kStartSfen));
    const Position white_to_move =
        Position::from_sfen("lnsgkgsnl/1r5b1/ppppppppp/9/9/9/PPPPPPPPP/1B5R1/LNSGKGSNL w - 1");
    assert(canonical_position_key(black_to_move) != canonical_position_key(white_to_move));

    TrendMemory memory;
    memory.observe(black_to_move, usi_move(black_to_move, "7g7f"), "A", "g1");
    const TrendSelection selection = select_trend_move(white_to_move, memory, TrendScope::Global, "", 9);
    assert(selection.reason == "random_unobserved");
    assert(is_legal(white_to_move, selection.move));
}

// 処理: Pure / Reference の名前定数が Issue #415 の名前と一致することを確かめる。
void pure_reference_names_match_the_issue() {
    assert(kPureLatestOpponentMoveName == "pure_latest_opponent_move_v1");
    assert(kPureTrendLiveWriteName == "pure_trend_live_write_v1");
    assert(kPureTrendGameCommitName == "pure_trend_game_commit_v1");
    assert(kPurePerOpponentLatestName == "pure_per_opponent_latest_v1");
}

// 処理: GAME_COMMIT では、保留した観測が対局の確定まで DB に見えず、確定後に記録順で sequence_id が割り当たることを確かめる。
void game_commit_is_invisible_until_commit() {
    const Position start = Position::from_sfen(std::string(kStartSfen));
    TrendMemory memory;
    TrendGameCommitBuffer buffer;
    buffer.stage("g1", start, usi_move(start, "7g7f"), "A");
    buffer.stage("g1", start, usi_move(start, "2g2f"), "B");
    assert(buffer.pending_count("g1") == 2);
    assert(memory.observation_count() == 0);
    assert(!memory.latest(start, TrendScope::Global, "").has_value());

    const std::size_t committed = buffer.commit_game(memory, "g1");
    assert(committed == 2);
    assert(buffer.pending_count("g1") == 0);
    assert(memory.max_sequence_id() == 2);
    const std::optional<TrendObservation> latest = memory.latest(start, TrendScope::Global, "");
    assert(latest.has_value() && same_move(latest->move, usi_move(start, "2g2f")));
    assert(latest->sequence_id == 2 && latest->source_game_id == "g1");
}

// 処理: 対局の確定順が sequence_id の割当順になり、確定済みの対局を二度確定しても増えないことを確かめる。
void game_commit_order_decides_recency() {
    const Position start = Position::from_sfen(std::string(kStartSfen));
    TrendMemory memory;
    TrendGameCommitBuffer buffer;
    buffer.stage("late-start", start, usi_move(start, "2g2f"), "B");
    buffer.stage("early-start", start, usi_move(start, "7g7f"), "A");

    // 処理: 先に確定した対局の手が古く、後に確定した対局の手が最新になる。
    assert(buffer.commit_game(memory, "early-start") == 1);
    assert(buffer.commit_game(memory, "late-start") == 1);
    assert(buffer.commit_game(memory, "late-start") == 0);
    assert(buffer.commit_game(memory, "unknown") == 0);
    assert(memory.observation_count() == 2);
    const std::optional<TrendObservation> latest = memory.latest(start, TrendScope::Global, "");
    assert(latest.has_value() && latest->opponent_id == "B" && latest->sequence_id == 2);
}

// 処理: 局面の合法手に無い手は保留されず、既存の保留も変わらないことを確かめる。
void game_commit_rejects_illegal_stage_without_changes() {
    const Position start = Position::from_sfen(std::string(kStartSfen));
    TrendGameCommitBuffer buffer;
    buffer.stage("g1", start, usi_move(start, "7g7f"), "A");

    Move illegal{};
    illegal.from = Square{5, 5};
    illegal.to = Square{5, 4};
    bool rejected = false;
    try {
        buffer.stage("g1", start, illegal, "A");
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    assert(rejected);
    assert(buffer.pending_count("g1") == 1);
}

// 処理: Registry 個体が検証を通り、設定で ID が変わり、Registry が重複を拒否することを確かめる（Issue #415 の Pure/Reference 登録）。
void registry_participant_is_valid_and_reproducible() {
    const TrendMachineConfig config;
    const auto participant = make_trend_machine_participant(config);
    assert(kadoka::best::validate_participant(participant).empty());
    assert(participant.family == kPureLatestOpponentMoveName);
    assert(participant.id.value.rfind("sha256:", 0) == 0);
    assert(make_trend_machine_participant(config).id == participant.id);

    TrendMachineConfig other_seed = config;
    other_seed.seed = 2;
    assert(!(make_trend_machine_participant(other_seed).id == participant.id));

    kadoka::best::ParticipantRegistry registry;
    registry.register_participant(participant);
    const kadoka::best::Participant* found = registry.find(participant.id);
    assert(found != nullptr && found->family == kPureLatestOpponentMoveName);
    bool duplicate_rejected = false;
    try {
        registry.register_participant(participant);
    } catch (const std::invalid_argument&) {
        duplicate_rejected = true;
    }
    assert(duplicate_rejected);
}

} // namespace

// 処理: 同一局面の履歴は全相手横断で sequence_id 昇順に並び、別局面の観測が混ざらないことを確かめる。
void history_lists_same_position_in_sequence_order() {
    const Position start = Position::from_sfen(std::string(kStartSfen));
    const Position after = start.after_move(usi_move(start, "7g7f"));
    TrendMemory memory;
    memory.observe(start, usi_move(start, "7g7f"), "A", "g1");
    memory.observe(after, usi_move(after, "3c3d"), "B", "g2");
    memory.observe(start, usi_move(start, "2g2f"), "B", "g3");

    const std::vector<TrendObservation> seen = memory.history(start);
    assert(seen.size() == 2);
    assert(seen[0].sequence_id == 1 && seen[1].sequence_id == 3);
    assert(move_to_usi(seen[0].move) == "7g7f");
    assert(move_to_usi(seen[1].move) == "2g2f");
    assert(seen[1].opponent_id == "B");

    const std::vector<TrendObservation> after_seen = memory.history(after);
    assert(after_seen.size() == 1 && after_seen[0].sequence_id == 2);
    assert(memory.history(after.after_move(usi_move(after, "3c3d"))).empty());
}

// 処理: snapshot_upto と replay（逆順の列でも可）で、同一局面の履歴が過去時点の観測だけに揃うことを確かめる。
void history_follows_snapshot_and_replay() {
    const Position start = Position::from_sfen(std::string(kStartSfen));
    const Position after = start.after_move(usi_move(start, "7g7f"));
    TrendMemory live;
    live.observe(start, usi_move(start, "7g7f"), "A", "g1");
    live.observe(start, usi_move(start, "2g2f"), "B", "g2");
    live.observe(after, usi_move(after, "3c3d"), "B", "g3");

    const TrendMemory past = live.snapshot_upto(2);
    assert(past.history(start).size() == 2);
    assert(past.history(after).empty());

    const std::vector<TrendObservation> reversed(live.log().rbegin(), live.log().rend());
    const TrendMemory rebuilt = TrendMemory::replay(reversed);
    const std::vector<TrendObservation> rebuilt_seen = rebuilt.history(start);
    assert(rebuilt_seen.size() == 2);
    assert(rebuilt_seen[0].sequence_id == 1 && rebuilt_seen[1].sequence_id == 2);
    assert(rebuilt.history(after).size() == 1);
}

// 処理: 同一局面の観測列から、変化回数・異なる手・末尾の連続件数・volatility が定義どおり求まることを確かめる。
void position_statistics_follow_the_definitions() {
    const Position start = Position::from_sfen(std::string(kStartSfen));
    TrendMemory memory;
    const std::vector<std::string> moves = {"7g7f", "7g7f", "2g2f", "7g7f", "7g7f"};
    for (const std::string& text : moves) {
        memory.observe(start, usi_move(start, text), "A", "g");
    }

    const TrendPositionStatistics stats = position_trend_statistics(memory.history(start));
    assert(stats.observation_count == 5);
    assert(stats.change_count == 2);
    assert(stats.unique_move_count == 2);
    assert(stats.current_run_length == 2);
    assert(stats.volatility == 0.5);

    const TrendPositionStatistics empty = position_trend_statistics({});
    assert(empty.observation_count == 0 && empty.change_count == 0 && empty.unique_move_count == 0);
    assert(empty.current_run_length == 0 && empty.volatility == 0.0);

    std::vector<TrendObservation> unsorted = memory.history(start);
    std::swap(unsorted[0], unsorted[1]);
    bool rejected = false;
    try {
        static_cast<void>(position_trend_statistics(unsorted));
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    assert(rejected);
}

// 処理: 選択理由の列から命中率と fallback 率が件数どおりに求まり、未知の理由は拒否されることを確かめる。
void selection_rates_count_hits_and_fallbacks() {
    const Position start = Position::from_sfen(std::string(kStartSfen));
    const Position after = start.after_move(usi_move(start, "7g7f"));
    TrendMemory memory;
    memory.observe(start, usi_move(start, "7g7f"), "A", "g1");

    std::vector<TrendSelection> selections;
    selections.push_back(select_trend_move(start, memory, TrendScope::Global, "", 1));
    selections.push_back(select_trend_move(start, memory, TrendScope::Global, "", 2));
    selections.push_back(select_trend_move(after, memory, TrendScope::Global, "", 3));
    TrendSelection illegal_latest{};
    illegal_latest.reason = std::string(kRandomIllegalLatestReason);
    selections.push_back(illegal_latest);

    const TrendSelectionStatistics stats = summarize_selections(selections);
    assert(stats.selection_count == 4);
    assert(stats.trend_hit_count == 2);
    assert(stats.random_fallback_count == 2);
    assert(stats.exact_hit_rate == 0.5);
    assert(stats.random_fallback_rate == 0.5);

    const TrendSelectionStatistics empty = summarize_selections({});
    assert(empty.selection_count == 0 && empty.exact_hit_rate == 0.0 && empty.random_fallback_rate == 0.0);

    TrendSelection unknown{};
    unknown.reason = "unknown_reason";
    bool rejected = false;
    try {
        static_cast<void>(summarize_selections({unknown}));
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    assert(rejected);
}

// 処理: 合法手が無い局面（詰み）では、観測が無くても select_trend_move が例外で拒否し、DB を変えないことを確かめる。
void empty_candidates_are_rejected() {
    // 先手玉 1i が 1a の後手飛車・2h の後手金（2g の後手歩に守られる）で詰んでいる。先手に合法手は無い。
    const Position mated = Position::from_sfen("k7r/9/9/9/9/9/7p1/7g1/8K b - 1");
    assert(generate_legal_moves(mated).empty());

    TrendMemory memory;
    bool rejected = false;
    try {
        static_cast<void>(select_trend_move(mated, memory, TrendScope::Global, "", 3));
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    assert(rejected);
    assert(memory.observation_count() == 0);
}

int main() {
    empty_candidates_are_rejected();
    latest_observation_is_imitated_not_frequency();
    cold_start_is_random_legal_and_reproducible();
    exact_match_only_uses_the_same_board();
    position_key_ignores_ply();
    per_opponent_scope_separates_latest_moves();
    illegal_observation_is_rejected_without_changes();
    illegal_latest_falls_back_to_random_legal_move();
    replay_rebuilds_latest_index_and_rejects_bad_sequences();
    engine_returns_reproducible_legal_move();
    snapshot_hides_future_observations();
    side_to_move_flip_is_a_different_position();
    pure_reference_names_match_the_issue();
    game_commit_is_invisible_until_commit();
    game_commit_order_decides_recency();
    game_commit_rejects_illegal_stage_without_changes();
    registry_participant_is_valid_and_reproducible();
    history_lists_same_position_in_sequence_order();
    history_follows_snapshot_and_replay();
    position_statistics_follow_the_definitions();
    selection_rates_count_hits_and_fallbacks();
    return 0;
}
