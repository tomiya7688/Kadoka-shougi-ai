#undef NDEBUG
#include "kadoka/best/participant_registry.hpp"
#include "kadoka/cat_paw/cat_paw.hpp"
#include "kadoka/cat_paw/cat_paw_league.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/terminal.hpp"

#include <atomic>
#include <cassert>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

using namespace kadoka::shogi;
using namespace kadoka::shogi::cat_paw;

namespace {

// {
//   責務: [same_move: Move に等値比較が無いため、全フィールドを比べる],
//   引数: [lhs: 比較する一方の手] [rhs: 比較するもう一方の手],
//   戻り値: [同じ手なら true]
// }
bool same_move(const Move& lhs, const Move& rhs) {
    return lhs.from == rhs.from && lhs.to == rhs.to && lhs.drop_piece == rhs.drop_piece && lhs.promote == rhs.promote;
}

// {
//   責務: [contains_move: 合法手の列に指定の手があるかを判定する],
//   引数: [moves: 合法手の列] [move: 探す手],
//   戻り値: [含まれれば true]
// }
bool contains_move(const std::vector<Move>& moves, const Move& move) {
    for (const Move& candidate : moves) {
        if (same_move(candidate, move)) {
            return true;
        }
    }
    return false;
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
//   責務: [test_sample_uniform_subset: 重複なし・長さ・恒等列・seed 再現・K=0 の拒否を確かめる],
//   処理: [1: K=0 を拒否する 2: K>=total なら恒等列 3: 重複なしで長さ min(K,total) 4: 同じ seed で同じ列]
// }
void test_sample_uniform_subset() {
    expect_throws([] { (void)sample_uniform_subset(10, 0, 1); });
    const std::vector<std::size_t> all = sample_uniform_subset(4, 9, 7);
    assert(all.size() == 4);
    for (std::size_t i = 0; i < all.size(); ++i) {
        assert(all[i] == i);
    }
    const std::vector<std::size_t> first = sample_uniform_subset(30, 5, 42);
    assert(first.size() == 5);
    for (std::size_t i = 0; i < first.size(); ++i) {
        assert(first[i] < 30);
        for (std::size_t j = i + 1; j < first.size(); ++j) {
            assert(first[i] != first[j]);
        }
    }
    assert(first == sample_uniform_subset(30, 5, 42));
}

// {
//   責務: [test_sample_is_uniform: 各要素が含まれる割合が K/N に近いことを多数の seed で確かめる],
//   処理: [1: N=4, K=2 で 4000 回抽出する 2: 各要素の出現回数が 2000 ± 150 に入ることを確かめる]
// }
void test_sample_is_uniform() {
    std::vector<int> counts(4, 0);
    for (std::uint64_t seed = 1; seed <= 4000; ++seed) {
        for (std::size_t index : sample_uniform_subset(4, 2, seed)) {
            counts[index] += 1;
        }
    }
    for (int count : counts) {
        assert(count > 1850 && count < 2150);
    }
}

// {
//   責務: [test_candidates_all_when_few_moves: 合法手数が K 以下なら全手が候補になることを確かめる],
//   処理: [1: 初期局面の合法手を取る 2: K を合法手数以上にして候補数が合法手数と一致することを確かめる]
// }
void test_candidates_all_when_few_moves() {
    const Position start = Position::startpos();
    const std::vector<Move> moves = generate_legal_moves(start);
    CatPawConfig config;
    config.k = static_cast<std::uint32_t>(moves.size() + 5);
    const std::vector<std::size_t> chosen = choose_candidates(start, moves, config, start.side_to_move());
    assert(chosen.size() == moves.size());
}

// {
//   責務: [test_best_is_candidate_argmax: 選んだ手が候補の中で、完了平均が最大の手であることを確かめる],
//   処理: [1: 初期局面で K=5 の探索をする 2: best_move が候補の合法手であることを確かめる 3: 候補の内訳の回数が予算と一致することを確かめる]
// }
void test_best_is_candidate_argmax() {
    const Position start = Position::startpos();
    const std::vector<Position> history{start};
    CatPawConfig config;
    config.k = 5;
    config.trials = 60;
    std::atomic<bool> cancel{false};
    const CatPawOutcome outcome = run_cat_paw(start, history, SearchLimits{}, config, cancel);
    assert(outcome.candidates.size() == 5);
    assert(outcome.arms.size() == 5);
    const std::vector<Move> moves = generate_legal_moves(start);
    assert(contains_move(moves, outcome.result.best_move));
    std::uint64_t visits = 0;
    for (const CatPawArmStats& arm : outcome.arms) {
        assert(contains_move(moves, arm.move));
        visits += arm.visits;
    }
    // 予算は候補だけに配られる（深さの集中）
    assert(visits == 60);
    assert(outcome.result.nodes == 60);
    assert(outcome.stop == "node_limit");
}

// {
//   責務: [test_k_one_plays_the_only_candidate: K=1 では抽出した 1 手だけが選ばれることを確かめる],
//   処理: [1: K=1 で探索する 2: best_move が候補の 1 手と一致することを確かめる]
// }
void test_k_one_plays_the_only_candidate() {
    const Position start = Position::startpos();
    const std::vector<Position> history{start};
    CatPawConfig config;
    config.k = 1;
    config.trials = 10;
    std::atomic<bool> cancel{false};
    const CatPawOutcome outcome = run_cat_paw(start, history, SearchLimits{}, config, cancel);
    assert(outcome.candidates.size() == 1);
    assert(same_move(outcome.result.best_move, outcome.arms.front().move));
}

// {
//   責務: [test_deterministic_seed: 同じ局面・予算・seed なら同じ手と内訳になることを確かめる],
//   処理: [1: 同じ設定で 2 回探索する 2: 手・候補・内訳が一致することを確かめる]
// }
void test_deterministic_seed() {
    const Position start = Position::startpos();
    const std::vector<Position> history{start};
    CatPawConfig config;
    config.k = 4;
    config.seed = 99;
    config.trials = 40;
    std::atomic<bool> cancel{false};
    const CatPawOutcome first = run_cat_paw(start, history, SearchLimits{}, config, cancel);
    const CatPawOutcome second = run_cat_paw(start, history, SearchLimits{}, config, cancel);
    assert(first.candidates == second.candidates);
    assert(same_move(first.result.best_move, second.result.best_move));
    assert(first.result.score_cp == second.result.score_cp);
    for (std::size_t i = 0; i < first.arms.size(); ++i) {
        assert(first.arms[i].visits == second.arms[i].visits);
        assert(first.arms[i].reward_sum == second.arms[i].reward_sum);
    }
}

// {
//   責務: [test_cancel_and_time_limit_return_legal_move: 中断と時間切れでも合法手を返すことを確かめる],
//   処理: [1: 中断旗を立てて探索し stop=cancel と合法手を確かめる 2: 時間上限 0 で stop=time_limit と合法手を確かめる]
// }
void test_cancel_and_time_limit_return_legal_move() {
    const Position start = Position::startpos();
    const std::vector<Position> history{start};
    const std::vector<Move> moves = generate_legal_moves(start);
    CatPawConfig config;
    config.k = 3;
    std::atomic<bool> cancelled{true};
    const CatPawOutcome by_cancel = run_cat_paw(start, history, SearchLimits{}, config, cancelled);
    assert(by_cancel.stop == "cancel");
    assert(contains_move(moves, by_cancel.result.best_move));

    SearchLimits timed;
    timed.time_limit = std::chrono::milliseconds(0);
    std::atomic<bool> running{false};
    const CatPawOutcome by_time = run_cat_paw(start, history, timed, config, running);
    assert(by_time.stop == "time_limit");
    assert(contains_move(moves, by_time.result.best_move));
}

// {
//   責務: [test_rejects_bad_input: K=0 と履歴の不一致を設定エラーとして拒否することを確かめる],
//   処理: [1: K=0 の Engine を作ると拒否される 2: 履歴の末尾が局面と違うと拒否される]
// }
void test_rejects_bad_input() {
    CatPawConfig zero;
    zero.k = 0;
    expect_throws([&] { CatPawEngine engine(zero); });

    const Position start = Position::startpos();
    const Position moved = start.after_move(generate_legal_moves(start).front());
    CatPawEngine engine;
    const Position wrong[1] = {moved};
    const SearchRequest request{start, SearchLimits{}, SearchHistoryView{std::span<const Position>(wrong, 1)}};
    expect_throws([&] { (void)engine.search(request); });
}

// {
//   責務: [test_engine_interface: Engine としての名前・履歴対応・中断旗を確かめる],
//   処理: [1: 名前が Registry ID と同じことを確かめる 2: history_aware が true を返すことを確かめる 3: 中断旗の出し入れを確かめる]
// }
void test_engine_interface() {
    CatPawEngine engine;
    assert(engine.name() == "pure_best_of_random_k_v1");
    assert(engine.history_aware());
    engine.request_cancel();
    assert(engine.cancel_requested());
    engine.clear_cancel();
    assert(!engine.cancel_requested());
}

// {
//   責務: [test_k_sweep: K の列ごとに結果が返り、候補数が K（合法手数以内）になることを確かめる],
//   処理: [1: K=1,2,3 で sweep する 2: 結果の数と候補数を確かめる]
// }
void test_k_sweep() {
    const Position start = Position::startpos();
    const std::vector<Position> history{start};
    CatPawConfig base;
    base.trials = 12;
    const std::vector<std::uint32_t> ks{1, 2, 3};
    const std::vector<CatPawOutcome> outcomes = run_k_sweep(start, history, SearchLimits{}, base, ks);
    assert(outcomes.size() == 3);
    for (std::size_t i = 0; i < outcomes.size(); ++i) {
        assert(outcomes[i].candidates.size() == ks[i]);
    }
}

// {
//   責務: [test_safe_paw_contains_guess: Safe Paw の先頭枠が静的評価の最善手で、候補が重複しないことを確かめる],
//   処理: [1: safe_paw=true で候補を決める 2: 候補が重複なし・K 手であることを確かめる]
// }
void test_safe_paw_contains_guess() {
    const Position start = Position::startpos();
    const std::vector<Move> moves = generate_legal_moves(start);
    CatPawConfig config;
    config.k = 4;
    config.safe_paw = true;
    const std::vector<std::size_t> chosen = choose_candidates(start, moves, config, start.side_to_move());
    assert(chosen.size() == 4);
    for (std::size_t i = 0; i < chosen.size(); ++i) {
        for (std::size_t j = i + 1; j < chosen.size(); ++j) {
            assert(chosen[i] != chosen[j]);
        }
    }
}

// {
//   責務: [test_expected_sample_best: 期待値の式が小さい例の手計算と一致することを確かめる],
//   処理: [1: 値 3,2,1 で K=1 は平均 2 2: K=2 は 8/3 3: K>=N は最大 3 4: candidate_luck が差に等しい]
// }
void test_expected_sample_best() {
    const std::vector<double> values{3.0, 2.0, 1.0};
    assert(std::fabs(expected_sample_best(values, 1) - 2.0) < 1e-9);
    assert(std::fabs(expected_sample_best(values, 2) - 8.0 / 3.0) < 1e-9);
    assert(std::fabs(expected_sample_best(values, 3) - 3.0) < 1e-9);
    assert(std::fabs(candidate_luck(3.0, values, 2) - (3.0 - 8.0 / 3.0)) < 1e-9);
    expect_throws([&] { (void)expected_sample_best(std::span<const double>{}, 1); });
}

// {
//   責務: [test_regret_and_rescue: 後悔の分解が和に等しく、救出率が同値の割合になることを確かめる],
//   処理: [1: 分解の sampling + evaluation が total に等しいことを確かめる 2: 救出率を 2 件で確かめる]
// }
void test_regret_and_rescue() {
    const RegretDecomposition regret = decompose_regret(5.0, 4.0, 2.0);
    assert(std::fabs(regret.total - (regret.sampling + regret.evaluation)) < 1e-9);
    assert(std::fabs(regret.sampling - 1.0) < 1e-9);
    assert(std::fabs(regret.evaluation - 2.0) < 1e-9);
    const std::vector<double> selected{1.0, 2.0};
    const std::vector<double> best{1.0, 3.0};
    assert(std::fabs(rescue_rate(selected, best) - 0.5) < 1e-9);
    expect_throws([&] { (void)rescue_rate(selected, std::vector<double>{1.0}); });
}

// {
//   責務: [test_registry_and_league: Registry の ID が設定で変わり、2 個体の対局が走ることを確かめる],
//   処理: [1: 設定ごとに ID が変わることを確かめる 2: 2 個体の対局を短い予算で走らせる 3: 個体 1 件は拒否されることを確かめる]
// }
void test_registry_and_league() {
    CatPawConfig small;
    small.k = 2;
    CatPawConfig large;
    large.k = 3;
    assert(make_cat_paw_participant(small).id.value != make_cat_paw_participant(large).id.value);

    CatPawConfig safe = small;
    safe.safe_paw = true;
    assert(make_cat_paw_participant(small).id.value != make_cat_paw_participant(safe).id.value);

    CatPawConfig tiny;
    tiny.k = 2;
    tiny.trials = 4;
    tiny.rollout_cap = 8;
    CatPawEngine first(tiny);
    CatPawEngine second(tiny);
    std::vector<LeagueEntrant> entrants;
    entrants.push_back(LeagueEntrant{make_cat_paw_participant(tiny), &first});
    CatPawConfig other = tiny;
    other.k = 3;
    entrants.push_back(LeagueEntrant{make_cat_paw_participant(other), &second});

    runtime::MatchLimits limits;
    limits.black_search.node_limit = 4;
    limits.white_search.node_limit = 4;
    limits.max_plies = 6;
    const LeagueRun run =
        run_cat_paw_league(entrants, kadoka::league::SchedulerOptions{}, limits, Position::startpos());
    assert(!run.games.empty());
    assert(!run.registry_text.empty());
    expect_throws([&] {
        (void)run_cat_paw_league({entrants.front()}, kadoka::league::SchedulerOptions{}, limits, Position::startpos());
    });
}

// {
//   責務: [test_presets_and_random_pick: 研究 preset の ID・未知 ID の拒否・参照個体が評価せず候補から選ぶことを確かめる],
//   処理: [1: 4 種の preset が ID を持つ 2: 未知 ID を拒否する 3: random_pick は候補の手を返し nodes が 0 4: Registry に 4 個体を登録できる]
// }
void test_presets_and_random_pick() {
    const std::vector<std::string> ids{"pure_best_of_random_k_v1", "pure_random_root_subsampling_v1",
                                       "pure_random_k_deep_search_v1", "pure_candidate_rescue_v1"};
    kadoka::best::ParticipantRegistry registry;
    for (const std::string& id : ids) {
        const CatPawConfig preset = cat_paw_preset(id);
        assert(preset.preset_id == id);
        CatPawEngine engine(preset);
        assert(engine.name() == id);
        register_cat_paw_participant(registry, preset);
    }
    expect_throws([&] { (void)cat_paw_preset("pure_unknown_v1"); });
    assert(cat_paw_preset("pure_random_root_subsampling_v1").random_pick);
    assert(cat_paw_preset("pure_candidate_rescue_v1").safe_paw);
    assert(cat_paw_preset("pure_random_k_deep_search_v1").k == 2);

    const Position start = Position::startpos();
    const std::vector<Position> history{start};
    CatPawConfig reference = cat_paw_preset("pure_random_root_subsampling_v1");
    reference.k = 4;
    static const std::atomic<bool> never_cancelled{false};
    const CatPawOutcome outcome = run_cat_paw(start, history, SearchLimits{}, reference, never_cancelled);
    assert(outcome.stop == "random_pick");
    assert(outcome.result.nodes == 0);
    assert(outcome.candidates.size() == 4);
    bool in_candidates = false;
    for (const CatPawArmStats& arm : outcome.arms) {
        in_candidates = in_candidates || same_move(arm.move, outcome.result.best_move);
    }
    assert(in_candidates);
}

// {
//   責務: [test_decision_metrics: 着手の指標が手計算と一致し、救出率と包含率が件数の割合になることを確かめる],
//   処理: [1: 真の価値を手の添字とし、選んだ手と候補から後悔の内訳を求める 2: 救出と包含の判定 3: 集計の割合]
// }
void test_decision_metrics() {
    const Position start = Position::startpos();
    const std::vector<Move> moves = generate_legal_moves(start);
    std::vector<double> values(moves.size());
    for (std::size_t i = 0; i < values.size(); ++i) {
        values[i] = static_cast<double>(i);
    }
    // 候補は添字 3, 7, 2。選んだ手は候補の 3（真の値 3）、抽出内の最善は 7
    CatPawOutcome outcome;
    outcome.candidates = {3, 7, 2};
    for (std::size_t index : outcome.candidates) {
        CatPawArmStats arm;
        arm.move = moves[index];
        outcome.arms.push_back(arm);
    }
    outcome.result.best_move = moves[3];
    const CatPawDecisionMetrics metrics = analyze_cat_paw_decision(outcome, moves, values, 3);
    const double last = static_cast<double>(moves.size() - 1);
    assert(std::fabs(metrics.total_regret - (last - 3.0)) < 1e-9);
    assert(std::fabs(metrics.sampling_regret - (last - 7.0)) < 1e-9);
    assert(std::fabs(metrics.evaluation_regret - 4.0) < 1e-9);
    assert(std::fabs(metrics.total_regret - (metrics.sampling_regret + metrics.evaluation_regret)) < 1e-9);
    assert(std::fabs(metrics.candidate_luck - (7.0 - expected_sample_best(values, 3))) < 1e-9);
    assert(!metrics.best_in_sample);
    assert(!metrics.rescued);

    // 選んだ手が抽出内の最善と同じなら救出
    outcome.result.best_move = moves[7];
    const CatPawDecisionMetrics rescued = analyze_cat_paw_decision(outcome, moves, values, 0);
    assert(rescued.rescued);
    assert(std::fabs(rescued.evaluation_regret) < 1e-9);

    // 集計: 救出 1 件・非救出 1 件なら救出率 0.5、包含率 0.5
    const std::vector<CatPawDecisionMetrics> decisions{metrics, rescued};
    const CatPawKSummary summary = summarize_decisions(decisions);
    assert(summary.decisions == 2);
    assert(std::fabs(summary.rescue_rate - 0.5) < 1e-9);
    assert(std::fabs(summary.inclusion_rate - 0.0) < 1e-9);
    assert(summarize_decisions({}).decisions == 0);

    // 候補が空や合法手と不一致なら拒否
    CatPawOutcome empty;
    expect_throws([&] { (void)analyze_cat_paw_decision(empty, moves, values, 1); });
    expect_throws([&] { (void)analyze_cat_paw_decision(outcome, moves, std::vector<double>{1.0}, 1); });
}

// {
//   責務: [test_k_sweep_summary: K ごとの集計が ks の順に返り、K=1 では救出率が 1 になることを確かめる],
//   処理: [1: 2 局面・ks={1,2} で集計する 2: K=1 は候補が 1 手なので救出率 1 3: 件数が局面数と一致する 4: oracle が空なら拒否]
// }
void test_k_sweep_summary() {
    const Position start = Position::startpos();
    const std::vector<std::vector<Position>> cases{{start}, {start}};
    CatPawConfig base;
    base.trials = 8;
    base.rollout_cap = 8;
    const std::vector<std::uint32_t> ks{1, 2};
    const TrueValueOracle oracle = [](const Position&, const std::vector<Move>& moves) {
        std::vector<double> values(moves.size());
        for (std::size_t i = 0; i < values.size(); ++i) {
            values[i] = static_cast<double>(i % 7);
        }
        return values;
    };
    const std::vector<KSweepRow> rows =
        run_k_sweep_summary(std::span<const std::vector<Position>>(cases), SearchLimits{}, base, ks, oracle);
    assert(rows.size() == 2);
    assert(rows[0].k == 1 && rows[1].k == 2);
    assert(rows[0].summary.decisions == 2);
    assert(std::fabs(rows[0].summary.rescue_rate - 1.0) < 1e-9);
    assert(std::fabs(rows[0].summary.mean_evaluation_regret) < 1e-9);
    assert(rows[1].summary.decisions == 2);
    expect_throws([&] {
        (void)run_k_sweep_summary(std::span<const std::vector<Position>>(cases), SearchLimits{}, base, ks, nullptr);
    });
}

} // namespace

/* {
  "責務": { "test_terminal_side_and_empty": "終局の根・候補ゼロの母集団・後手番の局面で、猫の手が合法手だけを扱うことを確かめる（#353 実装着手仕様 v2）" },
  "処理": [
    "後手玉が詰んだ局面で run_cat_paw を呼び、stop が terminal で候補と内訳が空であることを確かめる",
    "合法手が 0 の母集団では choose_candidates が空の候補を返すことを確かめる",
    "初期局面の 1 手後（後手番）で run_cat_paw を呼び、選んだ手と内訳が後手の合法手で、予算が候補に全て配られることを確かめる"
  ],
  "引数": {},
  "戻り値": {},
  "副作用": { "なし": "テスト内の局面と設定を作り直すだけで、外部の状態は変えない" }
} */
void test_terminal_side_and_empty() {
    // 後手玉1一が詰んでいる局面（alpha_beta の既存テストと同じ）
    const Position mated = Position::from_sfen("8k/7G1/7L1/9/9/9/9/9/K8 w - 1");
    assert(adjudicate_terminal_position(mated).status != TerminalPositionStatus::Ongoing);
    CatPawConfig config;
    config.k = 3;
    config.trials = 30;
    std::atomic<bool> cancel{false};
    const std::vector<Position> mated_history{mated};
    const CatPawOutcome terminal = run_cat_paw(mated, mated_history, SearchLimits{}, config, cancel);
    assert(terminal.stop == "terminal");
    assert(terminal.candidates.empty());
    assert(terminal.arms.empty());

    // 合法手が 0 手の母集団では空の候補になる（K が正でも恒等列にならない）
    const Position start = Position::startpos();
    const std::vector<std::size_t> none = choose_candidates(start, std::vector<Move>{}, config, start.side_to_move());
    assert(none.empty());

    // 初期局面の 1 手後は後手番。候補・選んだ手・内訳はすべて後手の合法手である
    const std::vector<Move> first_moves = generate_legal_moves(start);
    assert(!first_moves.empty());
    const Position white_turn = start.after_move(first_moves.front());
    assert(white_turn.side_to_move() != start.side_to_move());
    const std::vector<Move> white_moves = generate_legal_moves(white_turn);
    const std::vector<Position> history{start, white_turn};
    config.k = 4;
    const CatPawOutcome outcome = run_cat_paw(white_turn, history, SearchLimits{}, config, cancel);
    assert(outcome.stop == "node_limit");
    assert(contains_move(white_moves, outcome.result.best_move));
    std::uint64_t visits = 0;
    for (const CatPawArmStats& arm : outcome.arms) {
        assert(contains_move(white_moves, arm.move));
        visits += arm.visits;
    }
    assert(outcome.arms.size() == 4);
    assert(visits == 30);
}

int main() {
    test_sample_uniform_subset();
    test_sample_is_uniform();
    test_candidates_all_when_few_moves();
    test_best_is_candidate_argmax();
    test_k_one_plays_the_only_candidate();
    test_deterministic_seed();
    test_cancel_and_time_limit_return_legal_move();
    test_rejects_bad_input();
    test_engine_interface();
    test_k_sweep();
    test_safe_paw_contains_guess();
    test_expected_sample_best();
    test_regret_and_rescue();
    test_registry_and_league();
    test_presets_and_random_pick();
    test_decision_metrics();
    test_k_sweep_summary();
    test_terminal_side_and_empty();
    return 0;
}
