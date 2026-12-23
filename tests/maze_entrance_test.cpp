#include "kadoka/best/participant_registry.hpp"
#include "kadoka/maze/maze_complexity.hpp"
#include "kadoka/maze/maze_entrance.hpp"
#include "kadoka/maze/maze_league.hpp"
#include "kadoka/movegen.hpp"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iostream>
#include <memory>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

/*
{
  "責務": {
    "expect": "失敗した契約検証を例外へ変換する"
  },
  "処理": [
    "1: 条件が偽なら例外を送出する"
  ],
  "引数": {
    "condition": "成立を期待する条件",
    "message": "失敗理由"
  }
}
*/
void expect(bool condition, const char* message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

/*
{
  "責務": {
    "is_legal": "指し手が局面の合法手に含まれるかを調べる"
  },
  "引数": {
    "position": "局面",
    "move": "調べる指し手"
  },
  "戻り値": {
    "legal": "含まれれば true"
  }
}
*/
bool is_legal(const kadoka::shogi::Position& position, const kadoka::shogi::Move& move) {
    for (const auto& candidate : kadoka::shogi::generate_legal_moves(position)) {
        if (candidate.from == move.from && candidate.to == move.to && candidate.drop_piece == move.drop_piece &&
            candidate.promote == move.promote) {
            return true;
        }
    }
    return false;
}

/*
{
  "責務": {
    "sample": "根手の入力を1つ作る"
  },
  "引数": {
    "score": "評価値",
    "replies": "相手の応手数",
    "plausible": "相手の有力応手数",
    "cached": "分析済みか"
  },
  "戻り値": {
    "sample": "入力"
  }
}
*/
kadoka::maze::RootCandidateSample sample(int score, std::uint32_t replies, std::uint32_t plausible,
                                         bool cached = false) {
    kadoka::maze::RootCandidateSample out;
    out.score_cp = score;
    out.opponent_replies = replies;
    out.opponent_plausible = plausible;
    out.cached = cached;
    return out;
}

/*
{
  "責務": {
    "test_safety_and_budget": "安全帯・勝ち帯・予算の境界を検証する"
  },
  "処理": [
    "1: 予算の境界を確かめる",
    "2: 負けの確定を除く",
    "3: 許容幅の外を除く",
    "4: 全て負けなら1つだけ残す"
  ]
}
*/
void test_safety_and_budget() {
    using namespace kadoka::maze;
    const SafetyConfig config;
    expect(budget_for_score(config.proven_win_cp, config) == MazeBudget::ProvenWin, "proven win budget");
    expect(budget_for_score(config.winning_cp, config) == MazeBudget::Ahead, "ahead budget");
    expect(budget_for_score(-config.winning_cp, config) == MazeBudget::Behind, "behind budget");
    expect(budget_for_score(0, config) == MazeBudget::Equal, "equal budget");
    for (const MazeBudget budget : {MazeBudget::Ahead, MazeBudget::Equal, MazeBudget::Behind, MazeBudget::ProvenWin}) {
        expect(tolerance_for_budget(budget) <= config.safety_cap_cp, "tolerance must not exceed the safety cap");
    }

    RootCandidateSample forced = sample(config.forced_loss_score_cp - 1, 3, 3);
    forced.forced_loss = true;
    const std::vector<RootCandidateSample> samples = {sample(100, 5, 1), sample(-150, 5, 1), sample(-900, 5, 1),
                                                      forced};
    const auto mask = safety_mask(samples, MazeBudget::Equal, config);
    expect(mask[0] && !mask[2] && !mask[3], "forced and far candidates must be excluded");
    expect(mask[1] == (-150 >= 100 - tolerance_for_budget(MazeBudget::Equal)), "tolerance band must be applied");

    const std::vector<RootCandidateSample> all_forced = {forced, forced};
    const auto fallback = safety_mask(all_forced, MazeBudget::Equal, config);
    expect(fallback[0] || fallback[1], "safety mask must keep at least one candidate");
    bool any = false;
    for (const bool flag : fallback) {
        any = any || flag;
    }
    expect(any, "safety mask must never be all false");

    bool threw = false;
    try {
        (void)safety_mask({}, MazeBudget::Equal, config);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    expect(threw, "empty samples must be rejected");
}

/*
{
  "責務": {
    "test_metrics": "有力手数・実効分岐・複雑性ベクトルを検証する"
  },
  "処理": [
    "1: 有力手数の数え方を確かめる",
    "2: 実効分岐の上下を確かめる",
    "3: 非対称性と Maze Memory の効果を確かめる"
  ]
}
*/
void test_metrics() {
    using namespace kadoka::maze;
    expect(plausible_count({100, 90, 10}, 15) == 2, "plausible count must include the best and in-band moves");
    expect(plausible_count({}, 15) == 0, "empty plausible count must be zero");
    expect(std::abs(effective_branching({0, 0, 0}, 100.0) - 3.0) < 1e-9, "uniform scores must give branching 3");
    expect(effective_branching({0, -5000, -5000}, 100.0) < 1.01, "dominant move must give branching near 1");
    bool threw = false;
    try {
        (void)effective_branching({0}, 0.0);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    expect(threw, "non-positive temperature must be rejected");

    const PredictorWeights weights;
    const ComplexityVector fresh = complexity_of(sample(0, 30, 4, false), weights);
    const ComplexityVector known = complexity_of(sample(0, 30, 4, true), weights);
    expect(std::abs(fresh.asymmetric - (fresh.opponent_difficulty - fresh.self_difficulty)) < 1e-9,
           "asymmetric must be opponent minus self");
    expect(known.self_difficulty == 0.0, "cached child must have no self difficulty");
    expect(known.asymmetric > fresh.asymmetric, "cached child must be easier for self");
}

/*
{
  "責務": {
    "test_choice": "変種ごとの選択と同点の規則を検証する"
  },
  "処理": [
    "1: 安全帯の外は選ばない",
    "2: 評価の下げ過ぎは支払いとして減らす",
    "3: 同点は評価の高い方、さらに添字の小さい方",
    "4: 空や不一致は例外"
  ]
}
*/
void test_choice() {
    using namespace kadoka::maze;
    const PredictorWeights weights;
    const std::vector<RootCandidateSample> samples = {sample(0, 20, 10), sample(-100, 40, 30), sample(-100, 40, 30),
                                                      sample(-400, 99, 99)};
    const std::vector<bool> mask = {true, true, true, false};
    // 同点の2手は評価が同じなので先頭が選ばれる
    expect(choose_candidate(samples, mask, MazeVariant::PureSafeComplexitySelector, 0, weights) == 1,
           "ties must pick the lower index");
    // 最大化は安全帯を使わないので、負けの確定を除いた全手が候補になる
    const std::vector<RootCandidateSample> maximizer = {sample(0, 20, 10), sample(-400, 99, 99)};
    expect(choose_candidate(maximizer, {true, true}, MazeVariant::PureComplexityMaximizer, 0, weights) == 1,
           "complexity maximizer must choose the most replies in its mask");
    // 公式版は評価の下げ過ぎを支払いとして差し引く
    // 2手目は評価を200cp下げ、有力応手が無いので複雑さの利益より支払いが大きい
    const std::vector<RootCandidateSample> overpay = {sample(0, 10, 2), sample(-200, 40, 0)};
    expect(choose_candidate(overpay, {true, true}, MazeVariant::Official, 0, weights) == 0,
           "official variant must pay for score loss");

    bool threw = false;
    try {
        (void)choose_candidate(samples, {false, false, false, false}, MazeVariant::Official, 0, weights);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    expect(threw, "an all-false mask must be rejected");
}

/*
{
  "責務": {
    "test_failure_and_conversion": "失敗分類と変換率・計算交換率を検証する"
  },
  "処理": [
    "1: 勝ちからの負けと引き分けを確かめる",
    "2: 自分の負けを確かめる",
    "3: 計算の損得と変換率を確かめる"
  ]
}
*/
void test_failure_and_conversion() {
    using namespace kadoka::maze;
    MazeEpisode episode;
    episode.won_before = true;
    episode.self_lost = true;
    expect(classify_failure(episode) == MazeFailure::WinConversionLoss, "winning then lost must be conversion loss");
    episode.self_lost = false;
    episode.won_before = true;
    episode.drew_from_winning = true;
    expect(classify_failure(episode) == MazeFailure::DrawMaze, "winning then drawn must be draw maze");

    MazeEpisode clean;
    clean.self_extra_nodes = 10.0;
    clean.opponent_extra_nodes = 100.0;
    clean.high_complexity = true;
    expect(classify_failure(clean) == MazeFailure::None, "a sound maze must not be classified");
    expect(failure_name(MazeFailure::SelfLostInMaze) == "SELF_LOST_IN_MAZE", "failure name must match the taxonomy");

    MazeEpisode lost = clean;
    lost.self_lost = true;
    lost.self_extra_nodes = 200.0;
    expect(classify_failure(lost) == MazeFailure::SelfLostInMaze, "self cost above opponent must be self-lost");

    MazeEpisode easy = clean;
    easy.opponent_extra_nodes = 0.0;
    easy.self_extra_nodes = 0.0;
    expect(classify_failure(easy) == MazeFailure::EasyForOpponent, "no opponent cost must be easy for opponent");

    const auto exchange = compute_exchange_rate(50.0, 10.0);
    expect(exchange && std::abs(*exchange - 5.0) < 1e-9, "exchange rate must divide opponent by self");
    expect(!compute_exchange_rate(50.0, 0.0), "zero self cost must give no exchange rate");

    const std::vector<ConversionSample> records = {{true, true}, {true, false}, {false, false}};
    const auto high = conversion_rate(records, true);
    expect(high && std::abs(*high - 0.5) < 1e-9, "conversion rate must be wins over high-complexity records");
    expect(!conversion_rate({}, true), "no records must give no conversion rate");
}

/*
{
  "責務": {
    "test_engine": "探索器の合法性・決定性・中断・予算切れ・詰み・履歴・Maze Memory を検証する"
  },
  "処理": [
    "1: 開始局面で合法手を返す",
    "2: 同じ条件で同じ手を返す",
    "3: 予算切れと中断でも合法手を返す",
    "4: 詰みは詰みの評価",
    "5: 履歴の不一致は例外",
    "6: Maze Memory が2回目に効く"
  ]
}
*/
void test_engine() {
    using namespace kadoka::shogi;
    using namespace kadoka::maze;
    const Position start = Position::startpos();
    MazeOptions options;
    options.default_node_limit = 3000;

    MazeEntranceEngine first(options);
    SearchLimits limits;
    limits.node_limit = 3000;
    const SearchResult a = first.search(start, limits);
    expect(is_legal(start, a.best_move), "official maze must return a legal move");
    expect(first.last_telemetry().stop == "completed", "normal search must complete");
    expect(a.info.find("maze_entrance") != std::string::npos, "info must name the variant");

    MazeEntranceEngine second(options);
    const SearchResult b = second.search(start, limits);
    expect(a.best_move.to == b.best_move.to && a.best_move.from == b.best_move.from && a.score_cp == b.score_cp &&
               a.info == b.info,
           "same input must give the same result");

    // 2回目は同じ根の子局面が Maze Memory にあるので、分析の自分の計算が減る
    const std::uint64_t first_analysis = first.last_telemetry().analysis_nodes;
    const SearchResult again = first.search(start, limits);
    expect(is_legal(start, again.best_move), "repeated search must return a legal move");
    expect(first.last_telemetry().cache_hits == first.last_telemetry().cache_lookups &&
               first.last_telemetry().cache_lookups > 0,
           "second search must hit the memory for every child");
    expect(first.last_telemetry().analysis_nodes == 0 && first_analysis > 0,
           "cached analysis must not spend own nodes again");

    MazeEntranceEngine tiny(options);
    SearchLimits one_node;
    one_node.node_limit = 1;
    const SearchResult cut = tiny.search(start, one_node);
    expect(is_legal(start, cut.best_move), "budget exhaustion must still return a legal move");
    expect(tiny.last_telemetry().stop == "budget_exhausted", "budget exhaustion must be reported");

    MazeEntranceEngine cancelled(options);
    cancelled.request_cancel();
    const SearchResult stopped = cancelled.search(start, limits);
    expect(is_legal(start, stopped.best_move), "cancelled search must still return a legal move");
    expect(cancelled.last_telemetry().stop == "cancelled", "cancellation must be reported");
    cancelled.clear_cancel();
    expect(is_legal(start, cancelled.search(start, limits).best_move), "cleared engine must search again");

    // 後手番の局面でも、先後を反転せずに手番側の合法手を返す
    const Position white_to_move = Position::from_sfen("4k4/4G4/4P4/9/9/9/9/9/4K4 w - 1");
    MazeEntranceEngine mated(options);
    const SearchResult no_moves = mated.search(white_to_move, limits);
    expect(no_moves.info.find("no_legal_moves") != std::string::npos, "mated position must report no legal moves");
    expect(no_moves.score_cp < -20000, "mated side must get the mate score");

    const SearchRequest request{start, limits, SearchHistoryView{std::span<const Position>(&start, 1)}};
    expect(is_legal(start, first.search(request).best_move), "history-aware search must return a legal move");
    const Position other = Position::from_sfen("4k4/4G4/4P4/9/9/9/9/9/4K4 w - 1");
    const SearchRequest mismatch{start, limits, SearchHistoryView{std::span<const Position>(&other, 1)}};
    bool threw = false;
    try {
        (void)first.search(mismatch);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    expect(threw, "history that does not end at the position must be rejected");
    expect(first.history_aware(), "maze engine must report history awareness");
}

/*
{
  "責務": {
    "test_variants_and_registry": "4変種の合法性と Registry 登録を検証する"
  },
  "処理": [
    "1: 各変種が合法手を返す",
    "2: 変種ごとに ID が違う",
    "3: 同じ ID の二重登録は拒否される"
  ]
}
*/
void test_variants_and_registry() {
    using namespace kadoka::shogi;
    using namespace kadoka::maze;
    const Position start = Position::startpos();
    SearchLimits limits;
    limits.node_limit = 2000;
    for (const MazeVariant variant :
         {MazeVariant::Official, MazeVariant::PureComplexityMaximizer, MazeVariant::PureSafeComplexitySelector,
          MazeVariant::PureAsymmetricSearchComplexity}) {
        MazeOptions options;
        options.variant = variant;
        options.default_node_limit = 2000;
        MazeEntranceEngine engine(options);
        expect(engine.name() == std::string(variant_registry_id(variant)), "engine name must be the registry id");
        expect(is_legal(start, engine.search(start, limits).best_move), "every variant must return a legal move");
    }

    kadoka::best::ParticipantRegistry registry;
    const auto participants = register_maze_participants(registry);
    expect(participants.size() == 4, "four variants must be registered");
    for (std::size_t i = 0; i < participants.size(); ++i) {
        for (std::size_t j = i + 1; j < participants.size(); ++j) {
            expect(participants[i].id.value != participants[j].id.value, "participant ids must differ");
        }
    }
    bool threw = false;
    try {
        registry.register_participant(participants.front());
    } catch (const std::exception&) {
        threw = true;
    }
    expect(threw, "duplicate participant must be rejected");
}

/*
{
  "責務": {
    "test_league": "時間設定の名前・制限・リーグ対局の規則を検証する"
  },
  "処理": [
    "1: 時間設定の名前を確かめる",
    "2: 2個体で総当たりを行い、不正出力が無いことを確かめる",
    "3: 同じ seed で同じ結果になることを確かめる"
  ]
}
*/
void test_league() {
    using namespace kadoka::shogi;
    using namespace kadoka::maze;
    expect(time_control_name(TimeControlProfile::UltraFast) == "ultra_fast", "time control name");
    expect(search_limits_for(TimeControlProfile::Long).time_limit.has_value(), "time control must set a time limit");

    MazeOptions options;
    options.default_node_limit = 1500;
    auto official = std::make_unique<MazeEntranceEngine>(options);
    MazeOptions pure = options;
    pure.variant = MazeVariant::PureSafeComplexitySelector;
    auto safe = std::make_unique<MazeEntranceEngine>(pure);

    const std::vector<MazeLeagueEntrant> entrants = {
        {make_maze_participant(MazeVariant::Official, options), official.get()},
        {make_maze_participant(MazeVariant::PureSafeComplexitySelector, options), safe.get()},
    };
    kadoka::shogi::runtime::MatchLimits limits;
    limits.black_search.node_limit = 1500;
    limits.white_search.node_limit = 1500;
    limits.max_plies = 40;
    kadoka::league::SchedulerOptions schedule;
    schedule.seed = 7;

    const MazeLeagueRun first = run_maze_league(entrants, schedule, limits, Position::startpos());
    expect(!first.games.empty(), "league must play at least one game");
    for (const MazeLeagueGame& game : first.games) {
        expect(game.black_illegal == 0 && game.white_illegal == 0, "league must not record illegal outputs");
    }
    expect(!first.registry_text.empty(), "league must store the registry");

    const MazeLeagueRun second = run_maze_league(entrants, schedule, limits, Position::startpos());
    expect(second.games.size() == first.games.size(), "same seed must give the same number of games");
    for (std::size_t i = 0; i < first.games.size(); ++i) {
        expect(first.games[i].result == second.games[i].result && first.games[i].plies == second.games[i].plies,
               "same seed must give the same game results");
    }

    bool threw = false;
    try {
        (void)run_maze_league({entrants.front()}, schedule, limits, Position::startpos());
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    expect(threw, "a league with one entrant must be rejected");
}

/*
{
  "責務": {
    "test_clock_pressure": "相手の時間の希少さと迷宮の圧力の境界・例外を検証する"
  },
  "処理": [
    "基準と等しい残りは1.0、半分の残りは2.0になることを確かめる",
    "0・極端な残りは既定の下限と上限へ収まることを確かめる",
    "不正な入力は例外になることを確かめる",
    "圧力は複雑性と希少さの積になることを確かめる"
  ]
}
*/
void test_clock_pressure() {
    using kadoka::maze::maze_pressure;
    using kadoka::maze::opponent_time_scarcity;

    expect(std::abs(opponent_time_scarcity(1000, 1000) - 1.0) < 1e-12, "equal remaining time must give scarcity 1.0");
    expect(std::abs(opponent_time_scarcity(500, 1000) - 2.0) < 1e-12, "half remaining time must give scarcity 2.0");
    expect(std::abs(opponent_time_scarcity(0, 1000) - 4.0) < 1e-12,
           "zero remaining time must clamp to the upper bound");
    expect(std::abs(opponent_time_scarcity(1000000, 1000) - 0.25) < 1e-12,
           "large remaining time must clamp to the lower bound");

    bool threw = false;
    try {
        (void)opponent_time_scarcity(-1, 1000);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    expect(threw, "negative remaining time must be rejected");

    threw = false;
    try {
        (void)opponent_time_scarcity(1000, 0);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    expect(threw, "non-positive reference time must be rejected");

    expect(std::abs(maze_pressure(2.0, 2.0) - 4.0) < 1e-12, "pressure must be complexity times scarcity");
    expect(std::abs(maze_pressure(2.0, 1.0) - 2.0) < 1e-12, "scarcity 1.0 must keep the complexity");

    threw = false;
    try {
        (void)maze_pressure(1.0, 0.0);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    expect(threw, "zero scarcity must be rejected");

    threw = false;
    try {
        (void)maze_pressure(1.0, std::nan(""));
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    expect(threw, "non-finite scarcity must be rejected");
}

} // namespace

int main() {
    try {
        test_safety_and_budget();
        test_metrics();
        test_choice();
        test_failure_and_conversion();
        test_engine();
        test_variants_and_registry();
        test_league();
        test_clock_pressure();
    } catch (const std::exception& error) {
        std::cerr << error.what() << "\n";
        return 1;
    }
    return 0;
}
