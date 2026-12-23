#undef NDEBUG
#include "kadoka/median_band/median_band.hpp"
#include "kadoka/median_band/median_band_league.hpp"
#include "kadoka/movegen.hpp"

#include <array>
#include <atomic>
#include <cassert>
#include <cstdint>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

using namespace kadoka::shogi;
using namespace kadoka::shogi::median_band;

namespace {

/* {"責務": "same_move: Move に等値比較が無いため、全フィールドを比べる", "引数": ["lhs: 比較する一方の手", "rhs: 比較するもう一方の手"], "戻り値": "同じ手ならtrue"} */
bool same_move(const Move& lhs, const Move& rhs) {
    return lhs.from == rhs.from && lhs.to == rhs.to && lhs.drop_piece == rhs.drop_piece && lhs.promote == rhs.promote;
}

/* {"責務": "contains_move: 合法手の列に指定の手があるかを判定する", "引数": ["moves: 合法手の列", "move: 探す手"], "戻り値": "含まれればtrue"} */
bool contains_move(const std::vector<Move>& moves, const Move& move) {
    for (const Move& candidate : moves) {
        if (same_move(candidate, move))
            return true;
    }
    return false;
}

/* {"責務": "expect_throws: 関数が例外を投げることを確かめる", "引数": "action: 試す処理"} */
template <typename Action> void expect_throws(Action&& action) {
    bool rejected = false;
    try {
        action();
    } catch (const std::exception&) {
        rejected = true;
    }
    assert(rejected);
}

/* {"責務": "test_extract_band_rank: 順位の中央帯が、奇数・偶数・同点・範囲外の場合に正しく取れることを検証する", "処理": ["1: 降順の列で中央窓を確かめる", "2: 入力が乱れた列で順位の順を確かめる", "3: 同点と境界を確かめる"]} */
void test_extract_band_rank() {
    using Band = std::vector<std::size_t>;
    const std::vector<int> five{50, 40, 30, 20, 10};
    assert((extract_band(five, 5, BandCenter::Rank) == Band{0, 1, 2, 3, 4}));
    const std::vector<int> seven{70, 60, 50, 40, 30, 20, 10};
    assert((extract_band(seven, 5, BandCenter::Rank) == Band{1, 2, 3, 4, 5}));
    assert((extract_band(seven, 1, BandCenter::Rank) == Band{3}));
    assert((extract_band(seven, 4, BandCenter::Rank) == Band{2, 3, 4, 5}));
    /* 偶数個は下側の中央を中心にする（N=4, K=2 は順位2と3） */
    const std::vector<int> four{4, 3, 2, 1};
    assert((extract_band(four, 2, BandCenter::Rank) == Band{1, 2}));
    /* 入力が乱れていても、評価値の降順で窓を取る（{1,9,5,7,3} の順位は 9,7,5,3,1） */
    const std::vector<int> shuffled{1, 9, 5, 7, 3};
    assert((extract_band(shuffled, 3, BandCenter::Rank) == Band{3, 2, 4}));
    /* 同点は入力の順で決まる */
    const std::vector<int> ties{5, 5, 5};
    assert((extract_band(ties, 1, BandCenter::Rank) == Band{1}));
    /* 候補が1つ、または無い場合 */
    assert((extract_band(std::vector<int>{7}, 5, BandCenter::Rank) == Band{0}));
    assert(extract_band(std::vector<int>{}, 5, BandCenter::Rank).empty());
    assert(extract_band(five, 0, BandCenter::Rank).empty());
}

/* {"責務": "test_extract_band_score: 評価値の中央値に近い手を、同距離は順位の上を優先して取ることを検証する", "処理": ["1: 奇数個の中央値を確かめる", "2: 偶数個の中央値（中央2つの平均）を確かめる"]} */
void test_extract_band_score() {
    using Band = std::vector<std::size_t>;
    /* 中央値は 2。K=1 は評価値 2 の手（添字4） */
    const std::vector<int> odd{10, 0, -10, 100, 2};
    assert((extract_band(odd, 1, BandCenter::Score) == Band{4}));
    /* K=3 は距離 0・2・8 の手。順位の順に並ぶ（添字0・4・1） */
    assert((extract_band(odd, 3, BandCenter::Score) == Band{0, 4, 1}));
    /* 偶数個の中央値は (4+2)/2 = 3。距離が同じ 4 と 2 は順位の上（4）を取る */
    const std::vector<int> even{4, 0, 2, 6};
    assert((extract_band(even, 1, BandCenter::Score) == Band{0}));
}

/* {"責務": "test_uniform_sampling: seed からの抽選が決定的で、各添字が偏りなく出ることを検証する", "処理": ["1: 同じ seed は同じ添字", "2: 5000 seed で各添字が 900 から 1100 回に入る"]} */
void test_uniform_sampling() {
    assert(sample_uniform_index(5, 42) == sample_uniform_index(5, 42));
    assert(sample_uniform_index(1, 9) == 0);
    std::array<int, 5> counts{};
    for (std::uint64_t seed = 0; seed < 5000; ++seed)
        counts[sample_uniform_index(5, seed)]++;
    for (int count : counts) {
        assert(count >= 900 && count <= 1100);
    }
}

/* {"責務": "test_distribution: 評価値の分布（最善・四分位・中央・平均・分散・歪度）を検証する", "処理": ["1: 1〜5 の一様な列で要約を確かめる", "2: 空の列は空を返す"]} */
void test_distribution() {
    const std::optional<ScoreDistribution> d = score_distribution({5, 1, 4, 2, 3});
    assert(d.has_value());
    assert(d->best == 5 && d->worst == 1);
    assert(d->median == 3.0 && d->q1 == 2.0 && d->q3 == 4.0);
    assert(d->mean == 3.0);
    assert(d->variance == 2.0);
    assert(d->skew == 0.0);
    assert(!score_distribution({}).has_value());
}

/* {"責務": "test_selector_on_startpos: 初期局面で、帯の大きさ・合法性・指標・決定性を検証する", "処理": ["1: 30手すべてを評価し、帯が K=5 になる", "2: 選んだ手が合法で、同じ seed で同じ手", "3: SAFE_MEDIAN も帯を作る"]} */
void test_selector_on_startpos() {
    const std::vector<Move> legal = generate_legal_moves(Position::startpos());
    const kadoka::alpha_beta::KingSafetyEvaluator evaluator;
    const MedianBandSelector selector(evaluator);
    MedianBandOptions options;
    options.depth = 1;
    options.seed = 11;

    const MedianBandOutcome first = selector.select(Position::startpos(), {}, options);
    assert(first.reason == "median_band");
    assert(!first.budget_interrupted);
    assert(first.candidates.size() == legal.size());
    assert(first.ranking.size() == legal.size());
    assert(first.band.size() == 5);
    assert(first.move && contains_move(legal, *first.move));
    assert(first.median_regret && *first.median_regret >= 0);
    assert(first.worst_gap && *first.worst_gap >= 0);
    assert(first.band_spread && *first.band_spread >= 0);
    assert(first.distribution.has_value());

    const MedianBandOutcome second = selector.select(Position::startpos(), {}, options);
    assert(second.move && same_move(*first.move, *second.move));

    /* 同じ局面の全候補が完了していれば、帯の中の手だけが選ばれる */
    assert(first.selected && contains_move(legal, first.candidates[*first.selected].move));
    bool in_band = false;
    for (std::size_t index : first.band)
        in_band = in_band || index == *first.selected;
    assert(in_band);

    MedianBandOptions safe = options;
    safe.safe_median = true;
    const MedianBandOutcome guarded = selector.select(Position::startpos(), {}, safe);
    assert(guarded.reason == "safe_median");
    assert(guarded.band.size() == 5);
    assert(guarded.move && contains_move(legal, *guarded.move));

    const std::string trace = trace_to_json(first);
    assert(trace.find("\"reason\":\"median_band\"") != std::string::npos);
}

/* {"責務": "test_saturated_and_score_center: 合法手が K 以下なら全手が帯になり、Score 中心でも合法手を返すことを検証する", "処理": ["1: K を 100 にして全手が帯になり saturated になる", "2: Score 中心でも帯が 5 手で合法"]} */
void test_saturated_and_score_center() {
    const kadoka::alpha_beta::KingSafetyEvaluator evaluator;
    const MedianBandSelector selector(evaluator);
    MedianBandOptions options;
    options.depth = 1;
    options.band_width = 100;
    const MedianBandOutcome all = selector.select(Position::startpos(), {}, options);
    assert(all.saturated);
    assert(all.band.size() == all.candidates.size());

    MedianBandOptions score = MedianBandOptions{};
    score.depth = 1;
    score.center = BandCenter::Score;
    const MedianBandOutcome by_score = selector.select(Position::startpos(), {}, score);
    assert(!by_score.saturated);
    assert(by_score.band.size() == 5);
    assert(by_score.move && contains_move(generate_legal_moves(Position::startpos()), *by_score.move));
}

/* {"責務": "test_budget_fallback: 予算・中断で候補が未完了でも合法手を返し、理由を記録することを検証する", "処理": ["1: 1ノード上限の深さ3で fallback になる", "2: 中断旗で fallback になる", "3: 総ノード上限で中断扱いになる"]} */
void test_budget_fallback() {
    const kadoka::alpha_beta::KingSafetyEvaluator evaluator;
    const MedianBandSelector selector(evaluator);
    const std::vector<Move> legal = generate_legal_moves(Position::startpos());

    MedianBandOptions tiny;
    tiny.depth = 3;
    tiny.node_limit_per_move = 1;
    const MedianBandOutcome starved = selector.select(Position::startpos(), {}, tiny);
    assert(starved.reason == "incomplete_fallback");
    assert(starved.budget_interrupted);
    assert(starved.move && contains_move(legal, *starved.move));
    assert(!starved.distribution.has_value());

    MedianBandOptions normal;
    normal.depth = 1;
    const std::atomic<bool> cancelled{true};
    const MedianBandOutcome stopped = selector.select(Position::startpos(), {}, normal, &cancelled);
    assert(stopped.reason == "incomplete_fallback");
    assert(stopped.move && contains_move(legal, *stopped.move));

    MedianBandOptions total = normal;
    total.total_node_limit = 1;
    const MedianBandOutcome partial = selector.select(Position::startpos(), {}, total);
    assert(partial.budget_interrupted);
    assert(partial.move && contains_move(legal, *partial.move));
}

/* {"責務": "test_stability: 同じ条件の2回の帯は一致し、未完了の帯は比べないことを検証する", "処理": ["1: 同じ深さの帯は一致度 1", "2: 未完了を含むと空を返す"]} */
void test_stability() {
    const kadoka::alpha_beta::KingSafetyEvaluator evaluator;
    const MedianBandSelector selector(evaluator);
    MedianBandOptions options;
    options.depth = 1;
    const MedianBandOutcome a = selector.select(Position::startpos(), {}, options);
    const MedianBandOutcome b = selector.select(Position::startpos(), {}, options);
    const std::optional<BandStability> same = band_stability(a, b);
    assert(same.has_value());
    assert(same->membership_stability == 1.0);
    assert(same->median_confidence == 1.0);

    const std::atomic<bool> cancelled{true};
    const MedianBandOutcome interrupted = selector.select(Position::startpos(), {}, options, &cancelled);
    assert(!band_stability(a, interrupted).has_value());
}

/* {"責務": "test_sweep_and_invalid: 深さの掃引と不正な設定の拒否を検証する", "処理": ["1: 深さ列ごとに記録が並ぶ", "2: 深さ0・帯0・ノード上限0・総ノード0を拒否する"]} */
void test_sweep_and_invalid() {
    MedianBandOptions options;
    const std::array<int, 2> depths{1, 2};
    const auto sweep = run_depth_sweep(Position::startpos(), {}, options, depths);
    assert(sweep.size() == 2);
    assert(sweep[0].first == 1 && sweep[1].first == 2);

    const kadoka::alpha_beta::KingSafetyEvaluator evaluator;
    const MedianBandSelector selector(evaluator);
    MedianBandOptions bad_depth;
    bad_depth.depth = 0;
    expect_throws([&] { (void)selector.select(Position::startpos(), {}, bad_depth); });
    MedianBandOptions bad_band;
    bad_band.band_width = 0;
    expect_throws([&] { (void)selector.select(Position::startpos(), {}, bad_band); });
    MedianBandOptions bad_node;
    bad_node.node_limit_per_move = 0;
    expect_throws([&] { (void)selector.select(Position::startpos(), {}, bad_node); });
    MedianBandOptions bad_total;
    bad_total.total_node_limit = 0;
    expect_throws([&] { (void)selector.select(Position::startpos(), {}, bad_total); });
}

/* {"責務": "test_engine_api: Engine の名前・履歴の検査・中断の旗・探索結果を検証する", "処理": ["1: 名前と履歴の有無を確かめる", "2: 中断の旗を立てて戻す", "3: 履歴の不一致を拒否する", "4: 探索が合法手を返す"]} */
void test_engine_api() {
    MedianBandOptions options;
    options.depth = 1;
    MedianBandEngine engine(options);
    assert(engine.name() == "pure_median_band_k5_v1");
    assert(engine.history_aware());

    engine.request_cancel();
    assert(engine.cancel_requested());
    SearchLimits limits;
    const SearchResult cancelled = engine.search(Position::startpos(), limits);
    assert(cancelled.info.find("incomplete_fallback") != std::string::npos);
    assert(contains_move(generate_legal_moves(Position::startpos()), cancelled.best_move));
    engine.clear_cancel();
    assert(!engine.cancel_requested());

    const Position start = Position::startpos();
    const std::vector<Position> history{start};
    SearchRequest good{start, limits, SearchHistoryView{history}};
    const SearchResult found = engine.search(good);
    assert(contains_move(generate_legal_moves(start), found.best_move));

    const std::vector<Position> empty{};
    SearchRequest no_history{start, limits, SearchHistoryView{empty}};
    expect_throws([&] { (void)engine.search(no_history); });
    const Position moved = start.after_move(generate_legal_moves(start).front());
    const std::vector<Position> wrong{moved};
    SearchRequest mismatch{start, limits, SearchHistoryView{wrong}};
    expect_throws([&] { (void)engine.search(mismatch); });
}

/* {"責務": "test_registry_and_league: 個体の ID の決定性・Registry の重複拒否・対局ハーネスを検証する", "処理": ["1: 同じ設定の ID は一致し、Score 中心では別の系統になる", "2: 同じ個体の再登録を拒否する", "3: 2個体で対局し、不正出力が無い"]} */
void test_registry_and_league() {
    const MedianBandOptions options;
    assert(make_median_band_participant(options).id == make_median_band_participant(options).id);
    MedianBandOptions score = options;
    score.center = BandCenter::Score;
    assert(make_median_band_participant(options).id != make_median_band_participant(score).id);

    kadoka::best::ParticipantRegistry registry;
    const kadoka::best::Participant registered = register_median_band_participant(registry, options);
    assert(registered.family == "pure_median_band_k5_v1");
    expect_throws([&] { (void)register_median_band_participant(registry, options); });

    MedianBandOptions second_options;
    second_options.depth = 1;
    second_options.seed = 7;
    MedianBandOptions first_options;
    first_options.depth = 1;
    MedianBandEngine first(first_options);
    MedianBandEngine second(second_options);
    const std::vector<LeagueEntrant> entrants{{make_median_band_participant(first_options), &first},
                                              {make_median_band_participant(second_options), &second}};
    kadoka::shogi::runtime::MatchLimits limits;
    limits.black_search.node_limit = 5000;
    limits.white_search.node_limit = 5000;
    limits.max_plies = 12;
    const LeagueRun run =
        run_median_band_league(entrants, kadoka::league::SchedulerOptions{}, limits, Position::startpos());
    assert(run.games.size() == 2);
    assert(run.registry_text.find("pure_median_band_k5_v1") != std::string::npos);
    for (const LeagueGameLog& game : run.games) {
        assert(game.black_illegal == 0 && game.white_illegal == 0);
        assert(game.plies > 0);
    }
    expect_throws([&] { (void)run_median_band_league({entrants.front()}, {}, limits, Position::startpos()); });
}

/* {"責務": "test_terminal_and_side: 合法手が無い局面は no_legal_move を返し、白番の局面でも白の合法手を選ぶことを検証する（Issue #354）", "処理": ["1: 白番の詰み局面は合法手が 0 で、手を返さず理由を記録する", "2: 白番の初期局面は白の合法手 30 手を並べ、選んだ手が白の合法手である"]} */
void test_terminal_and_side() {
    const Position mated = Position::from_sfen("8k/7G1/7L1/9/9/9/9/9/K8 w - 1");
    assert(generate_legal_moves(mated).empty());
    const kadoka::alpha_beta::KingSafetyEvaluator evaluator;
    const MedianBandSelector selector(evaluator);
    MedianBandOptions options;
    options.depth = 1;
    options.seed = 3;

    const MedianBandOutcome none = selector.select(mated, {}, options);
    assert(none.reason == "no_legal_move");
    assert(!none.move);
    assert(none.candidates.empty());

    const Position white_to_move =
        Position::from_sfen("lnsgkgsnl/1r5b1/ppppppppp/9/9/9/PPPPPPPPP/1B5R1/LNSGKGSNL w - 1");
    const std::vector<Move> white_legal = generate_legal_moves(white_to_move);
    assert(white_legal.size() == 30);
    const MedianBandOutcome white = selector.select(white_to_move, {}, options);
    assert(white.reason == "median_band");
    assert(white.band.size() == 5);
    assert(white.move && contains_move(white_legal, *white.move));
}

} /* namespace */

int main() {
    test_extract_band_rank();
    test_extract_band_score();
    test_uniform_sampling();
    test_distribution();
    test_selector_on_startpos();
    test_saturated_and_score_center();
    test_budget_fallback();
    test_stability();
    test_sweep_and_invalid();
    test_engine_api();
    test_registry_and_league();
    test_terminal_and_side();
    return 0;
}
