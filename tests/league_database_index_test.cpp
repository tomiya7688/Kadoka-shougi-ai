#undef NDEBUG
#include "kadoka/best/participant_registry.hpp"
#include "kadoka/league_index/league_database_index.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/usi.hpp"

#include <cassert>
#include <cmath>
#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

using namespace kadoka::shogi;
using namespace kadoka::shogi::league_index;

namespace {

// {
//   責務: [make_record: 平手開始の棋譜を作る（テスト用）],
//   引数: [seq: 棋譜番号] [timestamp: 開始時刻] [family: 系統名] [result: 結果名] [moves: USI の指し手列]],
//   戻り値: [棋譜]
// }
LeagueGameRecord make_record(std::uint64_t seq, std::int64_t timestamp, const std::string& family,
                             const std::string& result, const std::vector<std::string>& moves) {
    LeagueGameRecord record;
    record.game_seq = seq;
    record.game_id = "g" + std::to_string(seq);
    record.timestamp = timestamp;
    record.family = family;
    record.result = result;
    record.start_sfen = Position::startpos().to_sfen();
    record.moves_usi = moves;
    return record;
}

// {
//   責務: [index_of_usi: 合法手の列から USI の位置を探す],
//   引数: [moves: 合法手の列] [text: USI],
//   戻り値: [位置。無ければ SIZE_MAX 相当の大きい値]
// }
std::size_t index_of_usi(const std::vector<Move>& moves, const std::string& text) {
    for (std::size_t i = 0; i < moves.size(); ++i) {
        if (move_to_usi(moves[i]) == text) {
            return i;
        }
    }
    return moves.size();
}

// {
//   責務: [expect_throws: 関数が std::exception を投げることを確かめる],
//   引数: [fn: 呼び出す関数]
// }
template <typename Fn> void expect_throws(Fn&& fn) {
    bool thrown = false;
    try {
        fn();
    } catch (const std::exception&) {
        thrown = true;
    }
    assert(thrown);
}

// 既知局面で、最頻手と勝率最大手が異なる棋譜群を作る（GO との違いの検証用）
// {
//   責務: [build_frequency_vs_winrate: 7g7f は 3 局とも負け、2g2f は 2 局とも勝ちの棋譜群を作る],
//   戻り値: [棋譜の列]
// }
std::vector<LeagueGameRecord> build_frequency_vs_winrate() {
    std::vector<LeagueGameRecord> records;
    for (std::uint64_t i = 0; i < 3; ++i) {
        records.push_back(make_record(10 + i, 100, "fam_a", "white_win", {"7g7f"}));
    }
    for (std::uint64_t i = 0; i < 2; ++i) {
        records.push_back(make_record(20 + i, 100, "fam_b", "black_win", {"2g2f"}));
    }
    return records;
}

} // namespace

int main() {
    // 既知局面の最頻手を選び、勝率最大の手（GO 型）とは区別する
    {
        LeagueDatabaseIndex index;
        for (const LeagueGameRecord& record : build_frequency_vs_winrate()) {
            assert(index.add_game(record));
        }
        const Position start = Position::startpos();
        const std::vector<Move> legal = generate_legal_moves(start);
        const std::optional<IndexSelection> chosen = index.select(start, legal);
        assert(chosen.has_value());
        assert(move_to_usi(legal[chosen->move_index]) == "7g7f");
        assert(chosen->level == IndexLevel::Exact);
        assert(chosen->samples == 5);
        const std::optional<std::size_t> win_rate = index.select_by_win_rate(start, legal);
        assert(win_rate.has_value());
        assert(move_to_usi(legal[*win_rate]) == "2g2f");
    }

    // 同じ入力なら同じ手を返す（決定性）
    {
        LeagueDatabaseIndex index;
        for (const LeagueGameRecord& record : build_frequency_vs_winrate()) {
            index.add_game(record);
        }
        const std::vector<Move> legal = generate_legal_moves(Position::startpos());
        const auto first = index.select(Position::startpos(), legal);
        const auto second = index.select(Position::startpos(), legal);
        assert(first && second && first->move_index == second->move_index);
    }

    // 同点は USI の辞書順で最小の手（2g2f < 7g7f）
    {
        LeagueDatabaseIndex index;
        index.add_game(make_record(1, 1, "fam", "draw", {"7g7f"}));
        index.add_game(make_record(2, 1, "fam", "draw", {"2g2f"}));
        const std::vector<Move> legal = generate_legal_moves(Position::startpos());
        const auto chosen = index.select(Position::startpos(), legal);
        assert(chosen && move_to_usi(legal[chosen->move_index]) == "2g2f");
    }

    // 未知局面は細かい段階から戻る（exact なし → fine）
    {
        LeagueDatabaseIndex index;
        index.add_game(make_record(1, 1, "fam", "draw", {"7g7f", "3c3d", "2g2f", "8c8d"}));
        Position after_four = Position::startpos();
        for (const char* usi : {"7g7f", "3c3d", "2g2f", "8c8d"}) {
            const std::optional<Move> move = move_from_usi(after_four, usi);
            assert(move.has_value());
            after_four = after_four.after_move(*move);
        }
        const std::vector<Move> legal = generate_legal_moves(after_four);
        const auto chosen = index.select(after_four, legal);
        assert(chosen && chosen->level == IndexLevel::Fine);
        assert(chosen->move_index < legal.size());
    }

    // 持ち駒の違う未知局面は構造の段階へ戻る（fine は外れ、structural は当たる）
    {
        LeagueDatabaseIndex index;
        index.add_game(make_record(1, 1, "fam", "draw", {"7g7f", "3c3d", "2g2f", "8c8d"}));
        // 平手に双方の歩を持ち駒として足す。素材差は 0 のまま、持ち駒の区分だけが変わる
        const Position with_hand =
            Position::from_sfen("lnsgkgsnl/1r5b1/ppppppppp/9/9/9/PPPPPPPPP/1B5R1/LNSGKGSNL b Pp 1");
        const std::vector<Move> legal = generate_legal_moves(with_hand);
        const auto chosen = index.select(with_hand, legal);
        assert(chosen && chosen->level == IndexLevel::Structural);
    }

    // GlobalPattern は文脈を使わず大域の手型を使い、ExactFrequency は既知外で大域へ戻る
    {
        LeagueDatabaseIndex global_index(IndexConfig{IndexPolicyMode::GlobalPattern, 1});
        LeagueDatabaseIndex frequency_index(IndexConfig{IndexPolicyMode::ExactFrequency, 1});
        for (const LeagueGameRecord& record : build_frequency_vs_winrate()) {
            global_index.add_game(record);
            frequency_index.add_game(record);
        }
        const std::vector<Move> legal = generate_legal_moves(Position::startpos());
        const auto global_choice = global_index.select(Position::startpos(), legal);
        assert(global_choice && global_choice->level == IndexLevel::Global);
        // 持ち駒の違う局面は既知局面ではないため、大域の手型へ戻る
        const Position unknown_position =
            Position::from_sfen("lnsgkgsnl/1r5b1/ppppppppp/9/9/9/PPPPPPPPP/1B5R1/LNSGKGSNL b Pp 1");
        const auto unknown = frequency_index.select(unknown_position, generate_legal_moves(unknown_position));
        assert(unknown && unknown->level == IndexLevel::Global);
    }

    // 強さによる絞り込みをせず、全 eligible 棋譜が入る。不正な棋譜だけ除外する
    {
        LeagueDatabaseIndex index;
        assert(index.add_game(make_record(1, 1, "strong", "black_win", {"7g7f"})));
        assert(index.add_game(make_record(2, 1, "weak", "draw", {"2g2f"})));
        assert(index.add_game(make_record(3, 1, "weak", "white_win", {"7g7f"})));
        // 合法でない手を含む棋譜は不正
        assert(!index.add_game(make_record(4, 1, "broken", "black_win", {"1a1b"})));
        // 未知の結果名も不正
        assert(!index.add_game(make_record(5, 1, "broken", "unresolved", {"7g7f"})));
        const LeagueDBSnapshot snapshot = index.snapshot();
        assert(snapshot.game_count == 3);
        assert(snapshot.position_count == 3);
        assert(snapshot.eligible_filter == "all_eligible_no_strength_filter");
    }

    // 凍結は開始時刻より前の棋譜だけを使い、未来の棋譜を参照しない
    {
        std::vector<LeagueGameRecord> records;
        records.push_back(make_record(1, 10, "fam", "black_win", {"7g7f"}));
        records.push_back(make_record(2, 20, "fam", "white_win", {"2g2f"}));
        records.push_back(make_record(3, 500, "fam", "draw", {"7g7f"}));
        const LeagueDatabaseIndex frozen = freeze_league_snapshot(records, 100);
        const LeagueDBSnapshot snapshot = frozen.snapshot();
        assert(snapshot.game_count == 2);
        assert(snapshot.max_game_id == 2);
        assert(snapshot.max_timestamp == 20);
        // 未来の棋譜を含めると結果が変わるため、凍結の範囲を確かめる
        const LeagueDatabaseIndex all = freeze_league_snapshot(records, 1000);
        assert(all.snapshot().game_count == 3);
        assert(all.snapshot().checksum != snapshot.checksum);
    }

    // 増分の更新は一括の凍結と同じ checksum と規模になる
    {
        const std::vector<LeagueGameRecord> records = build_frequency_vs_winrate();
        LeagueDatabaseIndex incremental;
        for (const LeagueGameRecord& record : records) {
            incremental.add_game(record);
        }
        const LeagueDatabaseIndex batch = freeze_league_snapshot(records, 1000);
        assert(incremental.snapshot().checksum == batch.snapshot().checksum);
        assert(incremental.snapshot().game_count == batch.snapshot().game_count);
        assert(incremental.snapshot().snapshot_id == batch.snapshot().snapshot_id);
    }

    // 系統の人口を重みとして扱い（1 局 1 票）、Zeitgeist の比較に使う分布の差を返す
    {
        LeagueDatabaseIndex lhs;
        LeagueDatabaseIndex rhs;
        lhs.add_game(make_record(1, 1, "fam", "draw", {"7g7f"}));
        rhs.add_game(make_record(1, 1, "fam", "draw", {"7g7f"}));
        assert(style_drift(lhs, rhs) == 0.0);
        // 手型は座標に依らないため、歩と同じ型の 2g2f では差は出ない。玉の手で差を作る
        LeagueGameRecord king_game = make_record(2, 1, "fam", "draw", {"5i5h"});
        king_game.start_sfen = "4k4/9/9/9/9/9/9/9/4K4 b - 1";
        assert(rhs.add_game(king_game));
        assert(style_drift(lhs, rhs) > 0.0);
    }

    /* Zeitgeist の記録行: 2 つの snapshot_id と距離を 1 行にする */
    {
        LeagueDBSnapshot lhs;
        lhs.snapshot_id = "snap-a";
        LeagueDBSnapshot rhs;
        rhs.snapshot_id = "snap-b";
        assert(zeitgeist_record_row(lhs, rhs, 0.5) == "| snap-a | snap-b | 0.5000 |");
    }

    /* GO 比較: 既知局面で最頻手（INDEX）と勝率最大手（GO 型）が違うことを数える */
    {
        LeagueDatabaseIndex index;
        for (const LeagueGameRecord& record : build_frequency_vs_winrate()) {
            assert(index.add_game(record));
        }
        const std::string start = Position::startpos().to_sfen();
        const GoComparison differ = compare_with_go(index, {start});
        assert(differ.positions == 1 && differ.known == 1 && differ.agreed == 0);
        assert(differ.agreement_rate == 0.0);
        /* 統計が無い局面は known に数えず、一致率は 0 */
        const GoComparison unknown = compare_with_go(index, {"4k4/9/9/9/9/9/9/9/4K4 b - 1"});
        assert(unknown.positions == 1 && unknown.known == 0 && unknown.agreed == 0);
        assert(unknown.agreement_rate == 0.0);
        /* 空の入力は局面 0 の結果になる */
        const GoComparison empty = compare_with_go(index, {});
        assert(empty.positions == 0 && empty.known == 0 && empty.agreement_rate == 0.0);
        /* 読めない SFEN は拒否する */
        expect_throws([&] { (void)compare_with_go(index, {"not-a-sfen"}); });
    }

    // 中位の位置。空なら 0.5
    {
        assert(league_percentile(2.0, {1.0, 2.0, 3.0}) == 0.5);
        assert(league_percentile(0.0, {1.0, 2.0, 3.0}) == 0.0);
        assert(league_percentile(1.0, {}) == 0.5);
    }

    // Engine: 合法手を返す。中断や統計なしでも合法手
    {
        auto index = std::make_shared<LeagueDatabaseIndex>();
        for (const LeagueGameRecord& record : build_frequency_vs_winrate()) {
            index->add_game(record);
        }
        LeagueIndexEngine engine(index);
        assert(engine.name() == "league_database_index");
        const Position start = Position::startpos();
        const std::vector<Move> legal = generate_legal_moves(start);
        const SearchResult chosen = engine.search(start, SearchLimits{});
        assert(index_of_usi(legal, move_to_usi(chosen.best_move)) < legal.size());
        assert(move_to_usi(chosen.best_move) == "7g7f");

        engine.request_cancel();
        const SearchResult cancelled = engine.search(start, SearchLimits{});
        assert(index_of_usi(legal, move_to_usi(cancelled.best_move)) < legal.size());
        assert(cancelled.info.find("stop=cancel") != std::string::npos);
        engine.clear_cancel();
    }

    // 統計が閾値に届かなければ、Engine は合法手の既定値を返す
    {
        auto index = std::make_shared<LeagueDatabaseIndex>(IndexConfig{IndexPolicyMode::HierarchicalBackoff, 1000});
        for (const LeagueGameRecord& record : build_frequency_vs_winrate()) {
            index->add_game(record);
        }
        LeagueIndexEngine engine(index);
        const Position start = Position::startpos();
        const std::vector<Move> legal = generate_legal_moves(start);
        const SearchResult result = engine.search(start, SearchLimits{});
        assert(index_of_usi(legal, move_to_usi(result.best_move)) < legal.size());
        assert(result.info.find("stop=fallback") != std::string::npos);
    }

    // 空の索引の Engine は作れない
    expect_throws([] { (void)LeagueIndexEngine(nullptr); });

    // Registry: 同じ索引の状態と設定なら同じ ID。二重登録は拒否する
    {
        LeagueDatabaseIndex index;
        for (const LeagueGameRecord& record : build_frequency_vs_winrate()) {
            index.add_game(record);
        }
        const LeagueDBSnapshot snapshot = index.snapshot();
        kadoka::best::ParticipantRegistry registry;
        const kadoka::best::Participant registered = register_league_index_participant(registry, snapshot);
        assert(registered.family == "league_database_index");
        assert(make_league_index_participant(snapshot).id == registered.id);
        const kadoka::best::Participant other =
            make_league_index_participant(snapshot, IndexConfig{IndexPolicyMode::GlobalPattern, 1});
        assert(other.id != registered.id);
        expect_throws([&] { (void)register_league_index_participant(registry, snapshot); });
    }

    // 系統別の人口（強さで重みを変えず、棋譜数の比がそのまま出る）
    {
        LeagueDatabaseIndex index;
        for (const LeagueGameRecord& record : build_frequency_vs_winrate()) {
            index.add_game(record);
        }
        const std::map<std::string, std::uint64_t> counts = index.family_counts();
        assert(counts.size() == 2 && counts.at("fam_a") == 3 && counts.at("fam_b") == 2);
        const std::map<std::string, double> shares = index.family_shares();
        assert(std::abs(shares.at("fam_a") - 0.6) < 1e-12);
        assert(std::abs(shares.at("fam_b") - 0.4) < 1e-12);
        assert(LeagueDatabaseIndex().family_counts().empty());
        assert(LeagueDatabaseIndex().family_shares().empty());
    }

    // 中位仮説: 中央の評価は中位、端の評価は中位でない（#346 の H1 の実測用）
    {
        const std::vector<double> league{1.0, 2.0, 3.0, 4.0, 5.0};
        const MiddleRankEvaluation middle = evaluate_middle_rank(3.0, league);
        assert(middle.median == 3.0);
        assert(middle.distance_from_median == 0.0);
        assert(middle.percentile == 0.5);
        assert(middle.in_middle_band);
        assert(!evaluate_middle_rank(5.0, league).in_middle_band);
        // 偶数個の中央値は中の 2 つの平均
        const MiddleRankEvaluation even = evaluate_middle_rank(2.0, {1.0, 2.0, 3.0, 4.0});
        assert(even.median == 2.5);
        assert(even.in_middle_band);
        // 帯の幅 0 なら中央ちょうどだけが中位
        assert(evaluate_middle_rank(3.0, league, 0.0).in_middle_band);
        assert(!evaluate_middle_rank(4.0, league, 0.0).in_middle_band);
        // 不正な入力は拒否する
        expect_throws([] { (void)evaluate_middle_rank(1.0, {}); });
        expect_throws([&] { (void)evaluate_middle_rank(1.0, league, 0.6); });
        expect_throws([&] { (void)evaluate_middle_rank(std::nan(""), league); });
        expect_throws([] { (void)evaluate_middle_rank(1.0, {1.0, std::nan("")}); });
        // 設計書へ貼る 1 行の記録
        LeagueDBSnapshot snapshot;
        snapshot.snapshot_id = "snap-test";
        assert(middle_rank_record_row(snapshot, middle) == "| snap-test | 3.0000 | 3.0000 | 0.0000 | 0.5000 | yes |");
    }

    // 方針の参照名
    {
        assert(policy_reference_name(IndexPolicyMode::ExactFrequency) == "pure_league_frequency_policy_v1");
        assert(policy_reference_name(IndexPolicyMode::HierarchicalBackoff) == "pure_hierarchical_index_backoff_v1");
        assert(policy_reference_name(IndexPolicyMode::GlobalPattern) == "pure_global_move_pattern_v1");
    }

    return 0;
}
