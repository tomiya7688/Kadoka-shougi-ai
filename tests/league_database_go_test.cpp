#undef NDEBUG
#include "kadoka/league_database_go/league_database_go.hpp"
#include "kadoka/league_database_go/league_database_go_league.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/usi.hpp"

#include <atomic>
#include <cassert>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <fstream>
#include <memory>
#include <set>
#include <span>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

using namespace kadoka::shogi;
using namespace kadoka::shogi::league_db_go;

namespace {

// {
//   責務: [game: テスト用の棋譜を 1 局作る],
//   引数: [id: 対局 ID] [ts: 時刻] [family: 系統名] [moves: 指し手の USI 列] [result: 結果],
//   戻り値: [record: 棋譜]
// }
LeagueGameRecord game(std::uint64_t id, std::int64_t ts, const std::string& family, std::vector<std::string> moves,
                      GameResult result) {
    LeagueGameRecord record;
    record.game_id = id;
    record.timestamp = ts;
    record.source_family = family;
    record.moves_usi = std::move(moves);
    record.result = result;
    return record;
}

// {
//   責務: [play: 局面に USI の手を 1 手指した局面を返す],
//   引数: [position: 元の局面] [usi: 指す手],
//   戻り値: [next: 指した後の局面]
// }
Position play(const Position& position, const std::string& usi) {
    const std::optional<Move> move = move_from_usi(position, usi);
    assert(move);
    return position.after_move(*move);
}

// {
//   責務: [legal_set: 局面の合法手を USI の集合にする],
//   引数: [position: 対象の局面],
//   戻り値: [usi: 合法手の集合]
// }
std::set<std::string> legal_set(const Position& position) {
    std::set<std::string> usi;
    for (const Move& move : generate_legal_moves(position)) {
        usi.insert(move_to_usi(move));
    }
    return usi;
}

// {
//   責務: [decide_at: 履歴 1 件の局面で決定を得る],
//   引数: [engine: 対象の Engine] [position: 局面],
//   戻り値: [decision: 決定]
// }
LeagueDecision decide_at(const LeagueDatabaseGoEngine& engine, const Position& position) {
    return engine.decide(position, std::span<const Position>(&position, 1), SearchLimits{});
}

// {
//   責務: [chosen_usi: 決定した手を USI にする],
//   引数: [decision: 決定],
//   戻り値: [usi: 手の文字列（手が無ければ空）]
// }
std::string chosen_usi(const LeagueDecision& decision) {
    return decision.move ? move_to_usi(*decision.move) : std::string();
}

// {
//   責務: [expect_throws: 関数が例外を投げることを確かめる],
//   引数: [action: 試す処理]
// }
template <typename Action> void expect_throws(Action&& action) {
    bool rejected = false;
    try {
        action();
    } catch (const std::exception&) {
        rejected = true;
    }
    assert(rejected);
}

// {
//   責務: [exact_records: 開始局面の完全一致の経験を 3 手に分けて作る（7g7f 2/3、2g2f 3/4、5g5f 1/1）],
//   戻り値: [records: 棋譜の列]
// }
std::vector<LeagueGameRecord> exact_records() {
    return {
        game(1, 1, "a", {"7g7f", "3c3d"}, GameResult::BlackWin),
        game(2, 2, "a", {"7g7f", "5c5d"}, GameResult::BlackWin),
        game(3, 3, "a", {"7g7f", "7c7d"}, GameResult::WhiteWin),
        game(4, 4, "b", {"2g2f", "3c3d"}, GameResult::BlackWin),
        game(5, 5, "b", {"2g2f", "5c5d"}, GameResult::BlackWin),
        game(6, 6, "b", {"2g2f", "7c7d"}, GameResult::BlackWin),
        game(7, 7, "c", {"2g2f", "2c2d"}, GameResult::WhiteWin),
        game(8, 8, "c", {"5g5f"}, GameResult::BlackWin),
    };
}

// {
//   責務: [test_exact_best_win_rate: 70%・75%・100% の 3 手から 100% の手が選ばれ、出所が exact になる],
// }
void test_exact_best_win_rate() {
    const auto snapshot = build_league_db_snapshot(exact_records());
    LeagueDatabaseGoEngine engine(LeagueDatabaseGoConfig{}, snapshot);
    const Position start = Position::startpos();
    const LeagueDecision decision = decide_at(engine, start);
    assert(chosen_usi(decision) == "5g5f");
    assert(decision.provenance.selection_source == "exact");
    assert(decision.provenance.exact_match_count == 8);
    assert(decision.provenance.selected_move == "5g5f");
    assert(decision.provenance.snapshot_id == snapshot->snapshot_id);
    assert(decision.provenance.weighting_config_hash.rfind("fnv1a64:", 0) == 0);
    assert(decision.provenance.top_alternatives.size() == 3);
    assert(decision.provenance.top_alternatives[0].move_usi == "5g5f");
    assert(decision.provenance.top_alternatives[1].move_usi == "2g2f");
    assert(decision.provenance.top_alternatives[2].move_usi == "7g7f");
}

// {
//   責務: [test_tie_break: 同率は件数、次に USI 順で決まり、再解析の寄与は完全一致を上書きしない],
// }
void test_tie_break_and_reanalysis() {
    // 件数が多い方（5g5f 2/2）が 2g2f 1/1 より優先される
    const auto counts = build_league_db_snapshot(std::vector<LeagueGameRecord>{
        game(1, 1, "a", {"2g2f", "3c3d"}, GameResult::BlackWin),
        game(2, 2, "a", {"5g5f", "5c5d"}, GameResult::BlackWin),
        game(3, 3, "a", {"5g5f", "7c7d"}, GameResult::BlackWin),
    });
    LeagueDatabaseGoEngine by_count(LeagueDatabaseGoConfig{}, counts);
    assert(chosen_usi(decide_at(by_count, Position::startpos())) == "5g5f");

    // 件数も勝ち数も同じなら USI 文字列の昇順（2g2f が 7g7f より先）
    const auto canonical = build_league_db_snapshot(std::vector<LeagueGameRecord>{
        game(1, 1, "a", {"7g7f"}, GameResult::BlackWin),
        game(2, 2, "a", {"2g2f"}, GameResult::BlackWin),
    });
    LeagueDatabaseGoEngine by_usi(LeagueDatabaseGoConfig{}, canonical);
    assert(chosen_usi(decide_at(by_usi, Position::startpos())) == "2g2f");

    // 再解析の評価値が大きくても、観測の勝率で決まる（上書きしない）
    LeagueGameRecord reanalyzed = game(2, 2, "a", {"5g5f"}, GameResult::BlackWin);
    reanalyzed.reanalysis_cp_by_ply = {std::optional<std::int32_t>(5000)};
    const auto with_reanalysis = build_league_db_snapshot(std::vector<LeagueGameRecord>{
        game(1, 1, "a", {"2g2f"}, GameResult::BlackWin),
        reanalyzed,
    });
    LeagueDatabaseGoEngine reanalysis_engine(LeagueDatabaseGoConfig{}, with_reanalysis);
    assert(chosen_usi(decide_at(reanalysis_engine, Position::startpos())) == "2g2f");
    const auto& stats = with_reanalysis->exact_index.at(position_features(Position::startpos()).key);
    assert(stats.at("5g5f").reanalysis_count == 1);
}

// {
//   責務: [test_legality_guard_and_bad_population: 不正な棋譜は削除せず異常として残し、出力は必ず合法手],
// }
void test_legality_guard_and_bad_population() {
    const auto snapshot = build_league_db_snapshot(std::vector<LeagueGameRecord>{
        game(9, 9, "a", {"5e5d"}, GameResult::BlackWin),
    });
    assert(snapshot->game_count == 1);
    assert(snapshot->anomaly_games == 1);
    assert(snapshot->position_count == 0);

    LeagueDatabaseGoEngine engine(LeagueDatabaseGoConfig{}, snapshot);
    const Position start = Position::startpos();
    const SearchResult result = engine.search(start, SearchLimits{});
    assert(legal_set(start).count(move_to_usi(result.best_move)) == 1);
    assert(result.info.find("source=fallback") != std::string::npos);
}

// {
//   責務: [test_frozen_and_live: Frozen は対局開始時の pin を変えず、Live は最新を使う],
// }
void test_frozen_and_live() {
    const auto snap_a = build_league_db_snapshot(std::vector<LeagueGameRecord>{
        game(1, 1, "a", {"7g7f"}, GameResult::BlackWin),
    });
    const auto snap_b = build_league_db_snapshot(std::vector<LeagueGameRecord>{
        game(2, 2, "a", {"2g2f"}, GameResult::BlackWin),
    });
    assert(snap_a->snapshot_id != snap_b->snapshot_id);
    const Position start = Position::startpos();

    LeagueDatabaseGoConfig frozen_config;
    frozen_config.pin_mode = PinMode::Frozen;
    LeagueDatabaseGoEngine frozen(frozen_config, snap_a);
    assert(chosen_usi(decide_at(frozen, start)) == "7g7f");
    frozen.update_snapshot(snap_b);
    assert(chosen_usi(decide_at(frozen, start)) == "7g7f");
    frozen.begin_game();
    assert(chosen_usi(decide_at(frozen, start)) == "2g2f");

    LeagueDatabaseGoConfig live_config;
    live_config.pin_mode = PinMode::Live;
    LeagueDatabaseGoEngine live(live_config, snap_a);
    assert(chosen_usi(decide_at(live, start)) == "7g7f");
    live.update_snapshot(snap_b);
    assert(chosen_usi(decide_at(live, start)) == "2g2f");

    expect_throws([&] { LeagueDatabaseGoEngine empty(LeagueDatabaseGoConfig{}, nullptr); });
    expect_throws([&] { frozen.update_snapshot(nullptr); });
}

// {
//   責務: [test_temporal_snapshot: カットオフより後と除外 ID の棋譜を含めず、同じ入力から同じ checksum になる],
// }
void test_temporal_snapshot() {
    const std::vector<LeagueGameRecord> records{
        game(1, 10, "a", {"7g7f"}, GameResult::BlackWin),
        game(2, 100, "a", {"2g2f"}, GameResult::BlackWin),
        game(3, 101, "a", {"2g2f", "3c3d"}, GameResult::BlackWin),
    };
    SnapshotBuildOptions cut;
    cut.cutoff_timestamp = 50;
    const auto before = build_league_db_snapshot(records, cut);
    assert(before->excluded_future_games == 2);
    assert(before->game_count == 1);
    assert(before->max_timestamp == 10);
    LeagueDatabaseGoEngine engine(LeagueDatabaseGoConfig{}, before);
    assert(chosen_usi(decide_at(engine, Position::startpos())) == "7g7f");

    // カットオフが無ければ 2g2f の 2/2 が 7g7f の 1/1 より件数で優先される
    const auto all = build_league_db_snapshot(records);
    LeagueDatabaseGoEngine full(LeagueDatabaseGoConfig{}, all);
    assert(chosen_usi(decide_at(full, Position::startpos())) == "2g2f");

    SnapshotBuildOptions excluded;
    excluded.excluded_game_ids = {1};
    const auto without_first = build_league_db_snapshot(records, excluded);
    assert(without_first->game_count == 2);
    assert(build_league_db_snapshot(records, cut)->checksum == before->checksum);
}

// {
//   責務: [test_self_and_family_weights: 自己の重みに上限を掛け、系統の逆頻度で各系統の重み和を揃える],
// }
void test_self_and_family_weights() {
    const auto snapshot = build_league_db_snapshot(std::vector<LeagueGameRecord>{
        game(1, 1, "other", {"7g7f"}, GameResult::Draw),
        game(2, 2, "league_database_go", {"7g7f", "3c3d"}, GameResult::Draw),
    });
    double other_weight = -1.0;
    double self_weight = -1.0;
    for (const PlyObservation& observation : snapshot->observations) {
        if (observation.move_usi != "7g7f" || observation.mover != Color::Black) {
            continue;
        }
        if (observation.family == "other") {
            other_weight = observation.weight;
        } else {
            self_weight = observation.weight;
        }
    }
    assert(other_weight > 0.0);
    assert(std::abs(self_weight / other_weight - SnapshotBuildOptions{}.self_weight_cap) < 1e-12);

    const auto families = build_league_db_snapshot(std::vector<LeagueGameRecord>{
        game(1, 1, "a", {"7g7f"}, GameResult::Unknown),
        game(2, 2, "a", {"2g2f"}, GameResult::Unknown),
        game(3, 3, "a", {"5g5f"}, GameResult::Unknown),
        game(4, 4, "b", {"1g1f"}, GameResult::Unknown),
    });
    double sum_a = 0.0;
    double sum_b = 0.0;
    for (const PlyObservation& observation : families->observations) {
        (observation.family == "a" ? sum_a : sum_b) += observation.weight;
    }
    assert(families->family_game_counts.at("a") == 3);
    assert(std::abs(sum_a - sum_b) < 1e-12);
}

// {
//   責務: [test_unknown_position: 完全一致が無い局面は全 DB の重み付き一般化で、合法な手を選ぶ],
// }
void test_unknown_position() {
    const auto snapshot = build_league_db_snapshot(std::vector<LeagueGameRecord>{
        game(1, 1, "a", {"7g7f", "3c3d", "2g2f"}, GameResult::BlackWin),
    });
    const Position query = play(play(Position::startpos(), "7g7f"), "8c8d");
    assert(snapshot->exact_index.count(position_features(query).key) == 0);

    LeagueDatabaseGoEngine engine(LeagueDatabaseGoConfig{}, snapshot);
    const LeagueDecision decision = decide_at(engine, query);
    assert(decision.provenance.selection_source == "unknown");
    assert(chosen_usi(decision) == "2g2f");
    assert(decision.provenance.neighbor_count >= 1);
    assert(decision.provenance.effective_sample_size > 0.0);
    assert(!decision.provenance.top_source_families.empty());
    assert(legal_set(query).count(chosen_usi(decision)) == 1);

    // 類似 1 件の Pure 構成要素は同じ手を選ぶ
    LeagueDatabaseGoConfig similar_config;
    similar_config.component = ComponentKind::PurePositionSimilarityDbV1;
    LeagueDatabaseGoEngine similar(similar_config, snapshot);
    const LeagueDecision similar_decision = decide_at(similar, query);
    assert(similar_decision.provenance.selection_source == "similar_record");
    assert(chosen_usi(similar_decision) == "2g2f");
}

// {
//   責務: [test_pure_components: Pure 構成要素は各自の規則だけを使い、根拠が無ければ合法手の先頭を返す],
// }
void test_pure_components() {
    const auto snapshot = build_league_db_snapshot(exact_records());
    const Position start = Position::startpos();

    LeagueDatabaseGoConfig exact_only;
    exact_only.component = ComponentKind::PureExactLeagueLookupV1;
    LeagueDatabaseGoEngine exact_engine(exact_only, snapshot);
    assert(decide_at(exact_engine, start).provenance.selection_source == "exact");
    const Position query = play(play(start, "7g7f"), "8c8d");
    const LeagueDecision fallback = decide_at(exact_engine, query);
    assert(fallback.provenance.selection_source == "fallback");
    assert(legal_set(query).count(chosen_usi(fallback)) == 1);

    LeagueDatabaseGoConfig weighted;
    weighted.component = ComponentKind::PureWeightedLeagueVoteV1;
    LeagueDatabaseGoEngine weighted_engine(weighted, snapshot);
    const LeagueDecision vote = decide_at(weighted_engine, start);
    assert(vote.provenance.selection_source == "weighted_vote");
    assert(vote.provenance.exact_match_count == 0);
    assert(legal_set(start).count(chosen_usi(vote)) == 1);

    LeagueDatabaseGoConfig memory;
    memory.component = ComponentKind::PureLeagueMemoryV1;
    LeagueDatabaseGoEngine memory_engine(memory, snapshot);
    assert(chosen_usi(decide_at(memory_engine, start)) == "5g5f");
    assert(component_name(memory.component) == "pure_league_memory_v1");
}

// {
//   責務: [test_explorer_and_prior: DB explorer と記憶の事前分布が完全一致の履歴を読み取り専用で返す],
// }
void test_explorer_and_prior() {
    const auto snapshot = build_league_db_snapshot(exact_records());
    const Position start = Position::startpos();
    const ExplorerView view = explore_position(*snapshot, start);
    assert(view.exact_games == 8);
    assert(view.rows.size() == 3);
    assert(view.rows.front().move_usi == "5g5f");
    assert(view.family_distribution.at("a") == 3);

    const auto prior = league_memory_prior(*snapshot, start);
    assert(prior.size() == 3);
    double total = 0.0;
    double best = 0.0;
    std::string best_usi;
    for (const auto& [usi, probability] : prior) {
        total += probability;
        if (probability > best) {
            best = probability;
            best_usi = usi;
        }
    }
    assert(std::abs(total - 1.0) < 1e-9);
    assert(best_usi == "5g5f");
    assert(league_memory_prior(*snapshot, play(play(start, "7g7f"), "8c8d")).empty());
}

// {
//   責務: [test_cancel_and_time: 中断と時間切れでも合法手を返し、理由を残す],
// }
void test_cancel_and_time() {
    const auto snapshot = build_league_db_snapshot(exact_records());
    LeagueDatabaseGoEngine engine(LeagueDatabaseGoConfig{}, snapshot);
    const Position start = Position::startpos();

    engine.request_cancel();
    assert(engine.cancel_requested());
    const SearchResult cancelled = engine.search(start, SearchLimits{});
    assert(cancelled.info.find("stop=cancel") != std::string::npos);
    assert(legal_set(start).count(move_to_usi(cancelled.best_move)) == 1);
    engine.clear_cancel();
    assert(!engine.cancel_requested());

    SearchLimits expired;
    expired.time_limit = std::chrono::milliseconds(0);
    const SearchResult timed_out = engine.search(start, expired);
    assert(timed_out.info.find("stop=time_limit") != std::string::npos);
    assert(legal_set(start).count(move_to_usi(timed_out.best_move)) == 1);
}

// {
//   責務: [test_determinism_and_history: 同じ入力は同じ手を返し、履歴の末尾が局面と違う要求は拒否する],
// }
void test_determinism_and_history() {
    const auto snapshot = build_league_db_snapshot(exact_records());
    LeagueDatabaseGoEngine first(LeagueDatabaseGoConfig{}, snapshot);
    LeagueDatabaseGoEngine second(LeagueDatabaseGoConfig{}, snapshot);
    const Position start = Position::startpos();
    assert(chosen_usi(decide_at(first, start)) == chosen_usi(decide_at(second, start)));
    assert(chosen_usi(decide_at(first, start)) == chosen_usi(decide_at(first, start)));
    assert(first.history_aware());

    const Position other = play(start, "7g7f");
    SearchRequest mismatched{other, SearchLimits{}, SearchHistoryView{std::span<const Position>(&start, 1)}};
    expect_throws([&] { (void)first.search(mismatched); });
    SearchRequest matched{start, SearchLimits{}, SearchHistoryView{std::span<const Position>(&start, 1)}};
    assert(move_to_usi(first.search(matched).best_move) == "5g5f");
}

// {
//   責務: [test_registry_and_league: Registry の ID は構成要素ごとに決まり、対局ハーネスが 2 局を完走する],
// }
void test_registry_and_league() {
    const auto snapshot = build_league_db_snapshot(exact_records());
    kadoka::best::ParticipantRegistry registry;
    LeagueDatabaseGoConfig main_config;
    LeagueDatabaseGoConfig exact_config;
    exact_config.component = ComponentKind::PureExactLeagueLookupV1;
    const kadoka::best::Participant main_p = register_league_database_go_participant(registry, main_config, *snapshot);
    const kadoka::best::Participant exact_p =
        register_league_database_go_participant(registry, exact_config, *snapshot);
    assert(main_p.id.value != exact_p.id.value);
    assert(main_p.family == "league_database_go");
    assert(make_league_database_go_participant(main_config, *snapshot).id.value == main_p.id.value);
    expect_throws([&] { register_league_database_go_participant(registry, main_config, *snapshot); });

    LeagueDatabaseGoEngine main_engine(main_config, snapshot);
    LeagueDatabaseGoEngine exact_engine(exact_config, snapshot);
    const std::vector<LeagueEntrant> entrants{{main_p, &main_engine}, {exact_p, &exact_engine}};
    kadoka::shogi::runtime::MatchLimits limits;
    limits.black_search.node_limit = 6;
    limits.white_search.node_limit = 6;
    limits.max_plies = 12;
    const LeagueRun run =
        run_league_database_go_league(entrants, kadoka::league::SchedulerOptions{}, limits, Position::startpos());
    assert(run.games.size() == 2);
    assert(run.registry_text.find("league_database_go") != std::string::npos);
    for (const LeagueGameLog& log : run.games) {
        assert(log.black_illegal == 0 && log.white_illegal == 0);
        assert(log.plies > 0);
    }
    expect_throws([&] { (void)run_league_database_go_league({entrants.front()}, {}, limits, Position::startpos()); });
}

/*
{
  "責務": { "test_generation_and_metrics": "世代タグの件数と標本量の telemetry が生の件数どおりに数えられることを確かめる" },
  "処理": [
    "exact_records に世代タグを付け、世代ごとの件数を確かめる",
    "完全一致索引の局面数・手の組数・件数 1 の組・1/1 の組・系統数・世代数を確かめる",
    "世代タグは重みに使わないため、決定が世代タグで変わらないことを確かめる"
  ]
}
*/
void test_generation_and_metrics() {
    std::vector<LeagueGameRecord> records = exact_records();
    records[0].generation = 2;
    records[1].generation = 2;
    records[2].generation = 1;
    const auto snapshot = build_league_db_snapshot(records);
    assert(snapshot->generation_game_counts.at(2) == 2);
    assert(snapshot->generation_game_counts.at(1) == 1);
    assert(snapshot->generation_game_counts.at(0) == 5);

    /* 局面は開始局面・7g7f 後・2g2f 後の 3 つ。手の組は 3 + 3 + 4 = 10 */
    const SnapshotMetrics metrics = snapshot_metrics(*snapshot);
    assert(metrics.exact_position_count == 3);
    assert(metrics.exact_move_count == 10);
    assert(metrics.max_games_per_move == 4);
    /* 件数 1 の組は 7g7f 後の 3 つ、2g2f 後の 4 つ、開始局面の 5g5f の 1 つ */
    assert(metrics.single_game_move_count == 8);
    /* 件数 1 で勝ちも 1 の組は 7c7d（7g7f 後）、2c2d（2g2f 後）、5g5f */
    assert(metrics.single_win_move_count == 3);
    assert(metrics.family_count == 3);
    assert(metrics.generation_count == 3);

    const SnapshotMetrics empty = snapshot_metrics(LeagueDBSnapshot{});
    assert(empty.exact_move_count == 0);
    assert(empty.max_games_per_move == 0);

    /* 世代タグだけを変えても、完全一致の決定と snapshot の checksum は変わらない */
    const auto untagged = build_league_db_snapshot(exact_records());
    assert(untagged->checksum == snapshot->checksum);
    LeagueDatabaseGoEngine engine(LeagueDatabaseGoConfig{}, snapshot);
    assert(chosen_usi(decide_at(engine, Position::startpos())) == "5g5f");
}

// {
//   責務: [SameEmbedder: 埋め込み層の接続口を確かめる固定値の実装],
// }
class SameEmbedder final : public PositionEmbedder {
  public:
    // { 責務: [id: 固定の識別子を返す], 戻り値: [id: 文字列] }
    [[nodiscard]] std::string id() const override {
        return "same_v1";
    }
    // { 責務: [similarity: 常に 1 を返す], 引数: [lhs: 局面] [rhs: 局面], 戻り値: [similarity: 1] }
    [[nodiscard]] double similarity(const PositionFeatures&, const PositionFeatures&) const override {
        return 1.0;
    }
};

// {
//   責務: [test_reanalysis_import: 再評価が観測と分かれ、完全一致を上書きせず、時系列と不正の除外と未知局面への寄与を持つ],
// }
void test_reanalysis_import() {
    const Position start = Position::startpos();
    const std::string sfen = start.to_sfen();
    SnapshotBuildOptions options;
    options.cutoff_timestamp = 100;
    options.excluded_game_ids = {99};
    options.reanalysis = {
        {sfen, "2g2f", 3000, 4, 100, "x", 10, 0}, {sfen, "2g2f", 2000, 5, 200, "x", 20, 0},
        {sfen, "7g7f", 0, 1, 1, "x", 200, 0},     {sfen, "7g7f", 0, 1, 1, "x", 10, 99},
        {sfen, "1a1b", 0, 1, 1, "x", 10, 0},      {"broken", "7g7f", 0, 1, 1, "x", 10, 0},
    };
    const auto snapshot = build_league_db_snapshot(exact_records(), options);
    assert(snapshot->reanalysis.size() == 1);
    assert(snapshot->reanalysis[0].score_cp == 2000);
    assert(snapshot->rejected_reanalysis == 2);
    assert(snapshot->excluded_future_reanalysis == 1);
    assert(snapshot->position_count == build_league_db_snapshot(exact_records())->position_count);
    assert(snapshot->checksum != build_league_db_snapshot(exact_records())->checksum);
    LeagueDatabaseGoEngine engine(LeagueDatabaseGoConfig{}, snapshot);
    assert(chosen_usi(decide_at(engine, start)) == "5g5f");

    // 観測が無くても再評価だけで未知局面の寄与になる。PureLeagueMemory は使わない
    const auto only = build_league_db_snapshot(std::vector<LeagueGameRecord>{}, options);
    LeagueDatabaseGoEngine by_reanalysis(LeagueDatabaseGoConfig{}, only);
    const LeagueDecision decision = decide_at(by_reanalysis, start);
    assert(chosen_usi(decision) == "2g2f");
    assert(decision.provenance.reanalysis_observations == 1);
    LeagueDatabaseGoConfig memory;
    memory.component = ComponentKind::PureLeagueMemoryV1;
    assert(decide_at(LeagueDatabaseGoEngine(memory, only), start).provenance.selection_source == "fallback");

    // relabeler の記録は成功した評価だけを取り込む
    kadoka::relabel::RelabelRecord record;
    record.source.position_sfen = sfen;
    kadoka::relabel::RelabelEvaluation good;
    good.participant.value = "evaluator";
    good.status = kadoka::relabel::RelabelEvaluationStatus::completed;
    good.search_result = SearchResult{};
    good.search_result->best_move = *move_from_usi(start, "7g7f");
    good.search_result->score_cp = 120;
    record.evaluations = {good, kadoka::relabel::RelabelEvaluation{}};
    const std::vector<ReanalysisEntry> entries = reanalysis_entries_from_relabel(record, 5);
    assert(entries.size() == 1);
    assert(entries[0].move_usi == "7g7f" && entries[0].score_cp == 120 && entries[0].timestamp == 5);
}

// {
//   責務: [test_generation_decay_and_embedding: 古い自己世代の重みが下がり、埋め込み層が類似度と設定 hash に入る],
// }
void test_generation_decay_and_embedding() {
    std::vector<LeagueGameRecord> records{
        game(1, 1, "league_database_go", {"7g7f"}, GameResult::BlackWin),
        game(2, 2, "league_database_go", {"2g2f"}, GameResult::BlackWin),
    };
    records[0].generation = 1;
    records[1].generation = 3;
    const auto snapshot = build_league_db_snapshot(records);
    assert(std::abs(snapshot->observations[0].weight - 0.64 * snapshot->observations[1].weight) < 1e-12);
    assert(snapshot->self_game_count == 2);
    assert(snapshot_metrics(*snapshot).self_game_ratio == 1.0);
    assert(snapshot_metrics(*snapshot).family_concentration == 1.0);

    const PositionFeatures a = position_features(Position::startpos());
    const PositionFeatures b = position_features(play(Position::startpos(), "7g7f"));
    LeagueDatabaseGoConfig with;
    with.embedder = std::make_shared<SameEmbedder>();
    assert(similarity(a, b, with) > similarity(a, b, LeagueDatabaseGoConfig{}));
    LeagueDatabaseGoEngine plain(LeagueDatabaseGoConfig{}, snapshot);
    LeagueDatabaseGoEngine embedded(with, snapshot);
    assert(decide_at(plain, Position::startpos()).provenance.weighting_config_hash !=
           decide_at(embedded, Position::startpos()).provenance.weighting_config_hash);
    assert(make_league_database_go_participant(with, *snapshot).id.value !=
           make_league_database_go_participant(LeagueDatabaseGoConfig{}, *snapshot).id.value);
}

// {
//   責務: [test_expert_and_explorer_json: #16 向けの要約と #323 向けの JSON が件数どおりに出る],
// }
void test_expert_and_explorer_json() {
    const auto snapshot = build_league_db_snapshot(exact_records());
    const LeagueMemoryExpertReport report = league_memory_expert(*snapshot, Position::startpos());
    assert(report.exact_games == 8 && report.prior.size() == 3 && !report.rare);
    assert(report.disagreement > 0.0 && report.disagreement <= 1.0);
    const LeagueMemoryExpertReport none = league_memory_expert(LeagueDBSnapshot{}, Position::startpos());
    assert(none.exact_games == 0 && none.prior.empty() && !none.rare);

    const std::string json = explorer_json(*snapshot, Position::startpos(), {}, 2);
    assert(json.find("\"exact_games\":8") != std::string::npos);
    assert(json.find("\"decision\":{\"move\":\"5g5f\"") != std::string::npos);
    assert(json.find("\"neighbors\":[{\"sfen\":") != std::string::npos);
    assert(json.find("\"growth\":[[1,1],") != std::string::npos);
    if (const char* path = std::getenv("LEAGUE_DB_EXPLORER_JSON")) {
        std::ofstream(path) << json;
    }
}

} // namespace

int main() {
    test_exact_best_win_rate();
    test_tie_break_and_reanalysis();
    test_legality_guard_and_bad_population();
    test_frozen_and_live();
    test_temporal_snapshot();
    test_self_and_family_weights();
    test_unknown_position();
    test_pure_components();
    test_explorer_and_prior();
    test_cancel_and_time();
    test_determinism_and_history();
    test_registry_and_league();
    test_generation_and_metrics();
    test_reanalysis_import();
    test_generation_decay_and_embedding();
    test_expert_and_explorer_json();
    return 0;
}
