#include "kadoka/movegen.hpp"
#include "kadoka/not_minus/not_minus_selector.hpp"
#include "kadoka/usi.hpp"

#include <algorithm>
#include <cstdint>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using kadoka::alpha_beta::Evaluator;
using kadoka::alpha_beta::KingSafetyEvaluator;
using kadoka::not_minus::BenchmarkSummary;
using kadoka::not_minus::CandidateTrace;
using kadoka::not_minus::NotMinusOptions;
using kadoka::not_minus::NotMinusResult;
using kadoka::not_minus::NotMinusSelector;
using kadoka::not_minus::ReanalysisResult;
using kadoka::not_minus::StabilityResult;
using kadoka::not_minus::StopReason;
using kadoka::shogi::Move;
using kadoka::shogi::Position;

/* {"責務": "require: Releaseでも回帰条件を評価し、失敗理由を報告する", "処理": ["1: 条件が偽なら例外を送出する"], "引数": {"condition": "期待条件", "message": "失敗理由"}, "戻り値": {}, "副作用": "なし", "エラー": "期待条件が偽ならruntime_error"} */
void require(const bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

/* {"責務": "same_move: 2つの指し手が同じかを判定する", "処理": ["1: 移動元・移動先・打つ駒・成りを比べる"], "引数": {"a": "比較する手", "b": "比較する手"}, "戻り値": {"same": "同じ手ならtrue"}, "副作用": "なし", "エラー": "なし"} */
bool same_move(const Move& a, const Move& b) {
    return a.from == b.from && a.to == b.to && a.drop_piece == b.drop_piece && a.promote == b.promote;
}

/* {"責務": "ConstantEvaluator: どの局面でも同じ値を返す試験用の評価関数", "フィールド": {"value_": "返す値（手番側の視点）"}} */
class ConstantEvaluator final : public Evaluator {
  public:
    /* {"責務": "ConstantEvaluator: 返す値を指定して作る", "引数": {"value": "返す値"}, "戻り値": {"evaluator": "作った評価関数"}, "副作用": "なし", "エラー": "なし"} */
    explicit ConstantEvaluator(int value) : value_(value) {}

    /* {"責務": "evaluate: 指定された定数を返す", "引数": {"position": "局面（使わない）"}, "戻り値": {"score": "指定された値"}, "副作用": "なし", "エラー": "なし"} */
    [[nodiscard]] int evaluate(const Position&) const override {
        return value_;
    }

  private:
    int value_;
};

const char kStartSfen[] = "lnsgkgsnl/1r5b1/ppppppppp/9/9/9/PPPPPPPPP/1B5R1/LNSGKGSNL b - 1";
const char kKingsSfen[] = "k8/9/9/9/9/9/9/9/K8 b - 1";
const char kMixedSfen[] = "k8/9/9/9/9/9/9/9/K3R4 b - 1";

/* {"責務": "test_shuffle_is_permutation_and_replayable: 同じseedで同じ順になり、順は合法手の並べ替えになる", "処理": ["1: 初期局面の合法手を2回、同じseedで並べる", "2: 順が一致することを確かめる", "3: 元の集合と一致することを確かめる"], "引数": {}, "戻り値": {}, "副作用": "なし", "エラー": "不一致ならruntime_error"} */
void test_shuffle_is_permutation_and_replayable() {
    const Position position = Position::from_sfen(kStartSfen);
    const auto legal = kadoka::shogi::generate_legal_moves(position);
    auto first = legal;
    auto second = legal;
    kadoka::not_minus::shuffled_order(first, 12345);
    kadoka::not_minus::shuffled_order(second, 12345);
    require(first.size() == legal.size(), "shuffle changed the number of moves");
    for (std::size_t i = 0; i < first.size(); ++i)
        require(same_move(first[i], second[i]), "same seed must give the same order");
    for (const auto& move : legal) {
        const auto found = std::find_if(first.begin(), first.end(), [&](const Move& m) { return same_move(m, move); });
        require(found != first.end(), "shuffled order lost a legal move");
    }
    auto other = legal;
    kadoka::not_minus::shuffled_order(other, 999);
    bool differs = false;
    for (std::size_t i = 0; i < other.size(); ++i)
        differs = differs || !same_move(other[i], first[i]);
    require(differs, "different seeds should usually give a different order");
}

/* {"責務": "test_zero_is_accepted: 評価値がちょうど0の手も即採用する（exact zero threshold）", "処理": ["1: 常に0を返す評価関数で探索する", "2: 最初の候補が採用され、評価は1つだけになることを確かめる"], "引数": {}, "戻り値": {}, "副作用": "なし", "エラー": "不一致ならruntime_error"} */
void test_zero_is_accepted() {
    const Position position = Position::from_sfen(kStartSfen);
    const ConstantEvaluator zero(0);
    const NotMinusSelector selector(zero);
    NotMinusOptions options;
    options.child_depth = 1;
    options.seed = 7;
    const NotMinusResult result = selector.select(position, options);
    require(result.reason == StopReason::Accepted, "a score of exactly 0 must be accepted");
    require(result.evaluated.size() == 1, "the first accepted move must stop the evaluation");
    require(result.accepted_index.has_value() && *result.accepted_index == 0, "accepted index must be 0");
    require(result.move && same_move(*result.move, result.order.front()),
            "the accepted move must be the first in order");
    require(result.satisfaction_margin == 0, "satisfaction margin of an exact zero must be 0");
}

/* {"責務": "test_all_negative_fallback: 全候補が負なら評価を全部行い、同点は順の先の手を選ぶ", "処理": ["1: 根の視点で常に-1になる評価関数を使う", "2: 全候補が評価されることを確かめる", "3: 順の先頭が選ばれることを確かめる"], "引数": {}, "戻り値": {}, "副作用": "なし", "エラー": "不一致ならruntime_error"} */
void test_all_negative_fallback() {
    const Position position = Position::from_sfen(kStartSfen);
    // 定数評価-1の時、子の探索値は+1になり、根の視点では-1になる（child_depth 1）。
    const ConstantEvaluator negative(-1);
    const NotMinusSelector selector(negative);
    NotMinusOptions options;
    options.child_depth = 1;
    options.seed = 3;
    const NotMinusResult result = selector.select(position, options);
    require(result.reason == StopReason::AllNegativeFallback, "all negative candidates must use the fallback");
    require(result.evaluated.size() == result.order.size(), "fallback must evaluate every candidate");
    require(result.move && same_move(*result.move, result.order.front()), "ties must pick the earlier move in order");
    require(result.satisfaction_margin == -1, "fallback margin must be the selected negative score");
    require(!result.accepted_index.has_value(), "fallback must not report an accepted index");
}

/* {"責務": "test_early_exit_and_replay: 初期局面で早期終了し、同じ設定なら同じ記録になる", "処理": ["1: 玉安全の評価で2回選ぶ", "2: 採用の記録が矛盾しないことを確かめる", "3: 2回の結果が一致することを確かめる"], "引数": {}, "戻り値": {}, "副作用": "なし", "エラー": "不一致ならruntime_error"} */
void test_early_exit_and_replay() {
    const Position position = Position::from_sfen(kStartSfen);
    const KingSafetyEvaluator evaluator;
    const NotMinusSelector selector(evaluator);
    NotMinusOptions options;
    options.child_depth = 2;
    options.seed = 2026;
    const NotMinusResult first = selector.select(position, options);
    const NotMinusResult second = selector.select(position, options);

    require(first.move.has_value(), "startpos must have a move");
    require(first.reason == StopReason::Accepted || first.reason == StopReason::AllNegativeFallback,
            "startpos must end with a known stop reason");
    require(first.evaluated.size() <= first.order.size(), "evaluated prefix must not exceed legal moves");
    if (first.reason == StopReason::Accepted) {
        require(first.accepted_index.has_value(), "accepted result must have an accepted index");
        require(first.evaluated.size() == *first.accepted_index + 1, "evaluation must stop at the accepted move");
        for (std::size_t i = 0; i + 1 < first.evaluated.size(); ++i)
            require(first.evaluated[i].complete && first.evaluated[i].score < 0,
                    "rejected candidates must be negative");
        require(first.evaluated.back().score >= 0, "accepted candidate must be non-negative");
        require(first.nodes > 0, "evaluation must count search nodes");
    }

    require(first.move && second.move && same_move(*first.move, *second.move), "replay must pick the same move");
    require(first.evaluated.size() == second.evaluated.size(), "replay must evaluate the same prefix length");
    require(first.nodes == second.nodes, "replay must visit the same number of nodes");
    for (std::size_t i = 0; i < first.order.size(); ++i)
        require(same_move(first.order[i], second.order[i]), "replay must keep the same order");
}

/* {"責務": "test_seed_has_no_additive_collision: 参加者と対局を入れ替えた組でも候補順の seed が一致しないことを確かめる", "処理": ["1: (参加者1,対局0) と (参加者0,対局1) の seed を比べる", "2: 手数や大域 seed を変えた組でも一致しないことを確かめる"], "引数": {}, "戻り値": {}, "副作用": "なし", "エラー": "不一致なら例外で失敗する"} */
void test_seed_has_no_additive_collision() {
    const auto a = kadoka::not_minus::derive_seed(7, 1, 0, 5);
    const auto b = kadoka::not_minus::derive_seed(7, 0, 1, 5);
    if (a == b)
        throw std::runtime_error("derive_seed の入れ替え組が一致しました");
    if (kadoka::not_minus::derive_seed(7, 2, 3, 4) == kadoka::not_minus::derive_seed(7, 3, 2, 4))
        throw std::runtime_error("derive_seed の入れ替え組が一致しました（2）");
}

/* {"責務": "test_no_legal_move: 合法手が無い局面では手を返さず、理由を NoLegalMove にする", "処理": ["1: 手番側が詰んでいる局面で選ぶ", "2: 手が無く理由が一致することを確かめる"], "引数": {}, "戻り値": {}, "副作用": "なし", "エラー": "不一致ならruntime_error"} */
void test_no_legal_move() {
    const Position mated = Position::from_sfen("8k/7G1/7L1/9/9/9/9/9/K8 w - 1");
    const KingSafetyEvaluator evaluator;
    const NotMinusSelector selector(evaluator);
    const NotMinusResult result = selector.select(mated, NotMinusOptions{});
    require(!result.move.has_value(), "a mated side must not get a move");
    require(result.reason == StopReason::NoLegalMove, "a mated side must report NoLegalMove");
    require(result.evaluated.empty(), "no candidate may be evaluated without legal moves");
}

/* {"責務": "test_invalid_options_throw: 深さ・ノード上限が1未満なら例外になる", "処理": ["1: 深さ0で選ぶ", "2: ノード上限0で選ぶ", "3: 両方が例外になることを確かめる"], "引数": {}, "戻り値": {}, "副作用": "なし", "エラー": "例外が出なければruntime_error"} */
void test_invalid_options_throw() {
    const Position position = Position::from_sfen(kStartSfen);
    const KingSafetyEvaluator evaluator;
    const NotMinusSelector selector(evaluator);
    NotMinusOptions depth_zero;
    depth_zero.child_depth = 0;
    NotMinusOptions node_zero;
    node_zero.node_limit = 0;
    bool depth_thrown = false;
    bool node_thrown = false;
    try {
        (void)selector.select(position, depth_zero);
    } catch (const std::invalid_argument&) {
        depth_thrown = true;
    }
    try {
        (void)selector.select(position, node_zero);
    } catch (const std::invalid_argument&) {
        node_thrown = true;
    }
    require(depth_thrown, "child_depth 0 must throw invalid_argument");
    require(node_thrown, "node_limit 0 must throw invalid_argument");
}

/* {"責務": "test_child_depth_upper_bound_throws: child_depth が上限 64 を超えると例外になる", "処理": ["1: child_depth 65 で選ぶ", "2: 例外が出ることを確かめる"], "引数": {}, "戻り値": {}, "副作用": "なし", "エラー": "例外が出なければruntime_error"} */
void test_child_depth_upper_bound_throws() {
    const Position position = Position::from_sfen(kStartSfen);
    const KingSafetyEvaluator evaluator;
    const NotMinusSelector selector(evaluator);
    NotMinusOptions too_deep;
    too_deep.child_depth = 65;
    bool thrown = false;
    try {
        (void)selector.select(position, too_deep);
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    require(thrown, "child_depth 65 must throw invalid_argument");
}

/* {"責務": "test_incomplete_positions_are_excluded_from_margin: 完了した評価が無い局面（IncompleteFallback）は平均の満足の余裕から除かれ、件数だけ残る", "処理": ["1: 初期局面はノード上限で未完了、玉2枚の局面は完了することを確かめる", "2: 2局面を集計し、未完了は件数1、平均が完了した局面の余裕と一致することを確かめる"], "引数": {}, "戻り値": {}, "副作用": "なし", "エラー": "不一致ならruntime_error"} */
void test_incomplete_positions_are_excluded_from_margin() {
    const Position start = Position::from_sfen(kStartSfen);
    const Position kings = Position::from_sfen(kKingsSfen);
    const ConstantEvaluator evaluator(1);
    const NotMinusSelector selector(evaluator);
    NotMinusOptions options;
    options.child_depth = 1;
    options.node_limit = 10;
    const NotMinusResult incomplete = selector.select(start, options);
    const NotMinusResult complete = selector.select(kings, options);
    require(incomplete.reason == StopReason::IncompleteFallback, "start must be incomplete under the node limit");
    require(complete.reason != StopReason::IncompleteFallback, "kings position must complete under the node limit");
    require(complete.satisfaction_margin != 0, "the complete position must have a nonzero margin");

    const std::vector<Position> positions{start, kings};
    const BenchmarkSummary summary = selector.benchmark(positions, options);
    require(summary.incomplete_count == 1, "the incomplete position must be counted once");
    require(summary.mean_satisfaction_margin == static_cast<double>(complete.satisfaction_margin),
            "the mean margin must use only the complete positions");
}

/* {"責務": "test_mixed_incomplete_fallback_margin_counts: 完了した評価と未完了の候補が混ざり IncompleteFallback になった局面の余裕は、平均に入る", "処理": ["1: 常に-1の評価関数で、ノード上限2の局面を選ぶ（3候補が完了、18候補が未完了）", "2: 理由が IncompleteFallback で、選んだ手の余裕が完了した評価の-1になることを確かめる", "3: 完了した評価が無い初期局面と並べて集計し、件数が1、平均が-1になることを確かめる"], "引数": {}, "戻り値": {}, "副作用": "なし", "エラー": "不一致ならruntime_error"} */
void test_mixed_incomplete_fallback_margin_counts() {
    const Position mixed = Position::from_sfen(kMixedSfen);
    const Position start = Position::from_sfen(kStartSfen);
    const ConstantEvaluator evaluator(-1);
    const NotMinusSelector selector(evaluator);
    NotMinusOptions options;
    options.child_depth = 1;
    options.node_limit = 2;
    const NotMinusResult selected = selector.select(mixed, options);
    require(selected.reason == StopReason::IncompleteFallback, "mixed position must fall back as incomplete");
    require(selected.satisfaction_margin == -1, "the best complete evaluation must be the margin");

    const std::vector<Position> positions{mixed, start};
    const BenchmarkSummary summary = selector.benchmark(positions, options);
    require(summary.incomplete_count == 1, "only the position without complete evaluations must be counted");
    require(summary.mean_satisfaction_margin == -1.0,
            "the mixed position's margin must be in the mean, with the denominator of complete positions");
}

/* {"責務": "test_statistics_helpers: PositiveMoveDensity・SearchSavings・seed導出・停止理由名を検証する", "処理": ["1: 密度が割合になることを確かめる", "2: 省略率が範囲内になることを確かめる", "3: seedと名前を確かめる"], "引数": {}, "戻り値": {}, "副作用": "なし", "エラー": "不一致ならruntime_error"} */
void test_statistics_helpers() {
    const std::vector<int> scores{-5, 0, 3, -1};
    require(kadoka::not_minus::positive_move_density(scores) == 0.5, "density must count 0 and above");
    require(kadoka::not_minus::positive_move_density(std::vector<int>{}) == 0.0, "empty density must be 0");
    require(kadoka::not_minus::search_savings(1, 4) == 0.75, "savings must be 1 minus the ratio");
    require(kadoka::not_minus::search_savings(4, 4) == 0.0, "full evaluation saves nothing");
    require(kadoka::not_minus::search_savings(0, 0) == 0.0, "no legal moves saves nothing");
    require(kadoka::not_minus::derive_seed(1, 2, 3, 4) == kadoka::not_minus::derive_seed(1, 2, 3, 4),
            "derive_seed must be deterministic");
    require(kadoka::not_minus::derive_seed(1, 2, 3, 4) != kadoka::not_minus::derive_seed(1, 3, 2, 4),
            "derive_seed must separate participant and game");
    require(kadoka::not_minus::stop_reason_name(StopReason::Accepted) == "accepted", "accepted name");
    require(kadoka::not_minus::stop_reason_name(StopReason::AllNegativeFallback) == "all_negative_fallback",
            "fallback name");
}

/* {"責務": "test_reanalysis_rank_is_consistent: 全候補の再評価で、選んだ手の順位・後悔・密度が記録と矛盾しないことを確かめる", "処理": ["1: 玉安全の評価で選ぶ", "2: 同じ局面を全候補で再評価する", "3: 順位が1+より大きい評価の数、後悔が最大との差になることを確かめる", "4: 採用の評価と再評価の評価が一致することを確かめる"], "引数": {}, "戻り値": {}, "副作用": "なし", "エラー": "不一致ならruntime_error"} */
void test_reanalysis_rank_is_consistent() {
    const Position position = Position::from_sfen(kStartSfen);
    const KingSafetyEvaluator evaluator;
    const NotMinusSelector selector(evaluator);
    NotMinusOptions options;
    options.child_depth = 1;
    options.seed = 11;
    const NotMinusResult selected = selector.select(position, options);
    const ReanalysisResult analysis = selector.reanalyze(position, options, selected.move);

    require(analysis.all.size() == selected.order.size(), "reanalysis must evaluate every legal move");
    require(analysis.complete, "depth 1 candidates must all be confirmed");
    require(analysis.selected_rank.has_value() && analysis.regret.has_value(), "selected rank must be defined");
    const int selected_score = [&]() {
        for (const CandidateTrace& trace : analysis.all)
            if (same_move(trace.move, *selected.move))
                return trace.score;
        throw std::runtime_error("selected move missing from reanalysis");
    }();
    const auto greater = std::count_if(analysis.all.begin(), analysis.all.end(),
                                       [&](const CandidateTrace& t) { return t.score > selected_score; });
    require(*analysis.selected_rank == static_cast<std::size_t>(1 + greater),
            "rank must be 1 plus the number of strictly better candidates");
    require(*analysis.regret == analysis.best_score - selected_score, "regret must be best minus selected");
    require(*analysis.regret >= 0, "regret must not be negative");
    require(analysis.positive_move_density >= 0.0 && analysis.positive_move_density <= 1.0, "density must be a ratio");
    if (selected.reason == StopReason::Accepted)
        require(selected_score == selected.satisfaction_margin, "reanalysis must agree with the accepted score");
}

/* {"責務": "test_stability_and_rejects_illegal_move: 0から離れた評価は深さを変えても安定し、合法でない手は例外になる", "処理": ["1: 常に0の評価関数で、深さ1と2の評価を比べる", "2: 両方が確定して安定し、0からの距離が0になることを確かめる", "3: 合法でない手で例外になることを確かめる"], "引数": {}, "戻り値": {}, "副作用": "なし", "エラー": "不一致ならruntime_error"} */
void test_stability_and_rejects_illegal_move() {
    const Position position = Position::from_sfen(kStartSfen);
    const ConstantEvaluator zero(0);
    const NotMinusSelector selector(zero);
    NotMinusOptions options;
    options.child_depth = 1;
    const Move legal = kadoka::shogi::generate_legal_moves(position).front();
    const StabilityResult stable = selector.stability(position, legal, options);
    require(stable.shallow_complete && stable.deep_complete, "both depths must be confirmed");
    require(stable.stable, "constant scores must keep the same side of 0");
    require(stable.zero_distance.has_value() && *stable.zero_distance == 0, "constant zero has zero distance");

    bool thrown = false;
    try {
        (void)selector.stability(position, Move{}, options);
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    require(thrown, "a move that is not legal must throw invalid_argument");
}

/* {"責務": "test_benchmark_summary_for_all_negative: 全候補が負の局面を集計すると、全負とfallbackの割合が1になる", "処理": ["1: 常に-1を返す評価関数（根の視点で全候補が-1になる）で、同じ局面を2つ集計する", "2: 全負率とfallback率が1、評価数が全合法手であることを確かめる", "3: 順位と後悔が定まることを確かめる"], "引数": {}, "戻り値": {}, "副作用": "なし", "エラー": "不一致ならruntime_error"} */
void test_benchmark_summary_for_all_negative() {
    const Position start = Position::from_sfen(kStartSfen);
    const std::vector<Position> positions{start, start};
    const ConstantEvaluator negative(-1);
    const NotMinusSelector selector(negative);
    NotMinusOptions options;
    options.child_depth = 1;
    const BenchmarkSummary summary = selector.benchmark(positions, options);
    const auto legal = static_cast<double>(kadoka::shogi::generate_legal_moves(start).size());

    require(summary.positions == 2, "summary must count positions");
    require(summary.all_negative_rate == 1.0, "every position is all negative");
    require(summary.fallback_rate == 1.0, "every position uses the fallback");
    require(summary.mean_evaluated == legal, "fallback evaluates every candidate");
    require(summary.mean_search_savings == 0.0, "full evaluation saves nothing");
    require(summary.mean_positive_density == 0.0, "no candidate is non-negative");
    require(summary.ranked_positions == 2, "the selected rank must be defined for both positions");
    require(summary.mean_selected_rank == 1.0, "all candidates tie, so the selected rank is 1");
    require(summary.mean_regret == 0.0, "all candidates tie, so the regret is 0");
}

/* {"責務": "test_trace_json_contains_contract_keys: 記録のJSONが可視化の契約キーを含み、採用の記録を表す", "処理": ["1: 常に0の評価関数で採用された記録を作る", "2: 停止理由・採用添字・評価の完了が含まれることを確かめる"], "引数": {}, "戻り値": {}, "副作用": "なし", "エラー": "不一致ならruntime_error"} */
void test_trace_json_contains_contract_keys() {
    const Position position = Position::from_sfen(kStartSfen);
    const ConstantEvaluator zero(0);
    const NotMinusSelector selector(zero);
    NotMinusOptions options;
    options.child_depth = 1;
    options.seed = 7;
    const NotMinusResult result = selector.select(position, options);
    const std::string json = kadoka::not_minus::trace_to_json(result);
    require(json.find("\"reason\":\"accepted\"") != std::string::npos, "json must name the accepted reason");
    require(json.find("\"accepted_index\":0") != std::string::npos, "json must carry the accepted index");
    require(json.find("\"complete\":true") != std::string::npos, "json must mark the evaluation as complete");
    require(json.find("\"order\":[") != std::string::npos, "json must carry the candidate order");
    require(json.front() == '{' && json.back() == '}', "json must be an object");
}

/* {"責務": "test_incomplete_reanalysis_is_excluded_from_density: 再評価が未確定の局面は、確定した候補だけの密度でも平均に入らない", "処理": ["1: 玉安全の評価でノード上限2の局面を再評価し、未確定かつ確定した候補の密度が0でないことを確かめる", "2: その局面だけを集計し、密度の平均が0（確定した局面が無い）になることを確かめる", "3: 上限を十分に大きくした同じ局面は確定し、平均が全候補の密度と一致することを確かめる"], "引数": {}, "戻り値": {}, "副作用": "なし", "エラー": "不一致ならruntime_error"} */
void test_incomplete_reanalysis_is_excluded_from_density() {
    const Position mixed = Position::from_sfen(kMixedSfen);
    const KingSafetyEvaluator evaluator;
    const NotMinusSelector selector(evaluator);
    NotMinusOptions options;
    options.child_depth = 1;
    options.node_limit = 2;
    const ReanalysisResult partial = selector.reanalyze(mixed, options, std::nullopt);
    require(!partial.complete, "the reanalysis must be incomplete under the node limit");
    require(partial.positive_move_density != 0.0, "the confirmed candidates must have a nonzero density");

    const std::vector<Position> positions{mixed};
    const BenchmarkSummary excluded = selector.benchmark(positions, options);
    require(excluded.mean_positive_density == 0.0, "an incomplete reanalysis must not enter the density mean");

    options.node_limit = 1000000;
    const ReanalysisResult full = selector.reanalyze(mixed, options, std::nullopt);
    require(full.complete, "the reanalysis must be complete under the default node limit");
    const BenchmarkSummary included = selector.benchmark(positions, options);
    require(included.mean_positive_density == full.positive_move_density,
            "a complete reanalysis must enter the density mean");
}

/* {"責務": "test_zero_boundary_classification: 区間の判定（Accept/Reject/Undecided）と、確定値の区間・安全版の余裕判定を検証する", "処理": ["1: 0を含む・含まない区間の判定を確かめる", "2: lower > upper が例外になることを確かめる", "3: 余裕0が公式の score >= 0 と一致し、余裕が正なら採用が狭まり、負の余裕は例外になることを確かめる"], "引数": {}, "戻り値": {}, "副作用": "なし", "エラー": "条件が偽なら runtime_error"} */
void test_zero_boundary_classification() {
    using kadoka::not_minus::accept_with_margin;
    using kadoka::not_minus::BoundVerdict;
    using kadoka::not_minus::classify_bound;
    using kadoka::not_minus::exact_bound;
    using kadoka::not_minus::ScoreBound;

    require(classify_bound(exact_bound(0)) == BoundVerdict::Accept, "exact zero must be accepted");
    require(classify_bound(exact_bound(5)) == BoundVerdict::Accept, "positive exact must be accepted");
    require(classify_bound(exact_bound(-1)) == BoundVerdict::Reject, "negative exact must be rejected");
    require(classify_bound(ScoreBound{0, 10}) == BoundVerdict::Accept, "lower 0 must be accepted");
    require(classify_bound(ScoreBound{-10, -1}) == BoundVerdict::Reject, "upper -1 must be rejected");
    require(classify_bound(ScoreBound{-1, 0}) == BoundVerdict::Undecided, "interval over zero is undecided");
    require(classify_bound(ScoreBound{-5, 5}) == BoundVerdict::Undecided, "wide interval is undecided");

    bool invalid_rejected = false;
    try {
        (void)classify_bound(ScoreBound{3, 2});
    } catch (const std::invalid_argument&) {
        invalid_rejected = true;
    }
    require(invalid_rejected, "lower greater than upper must throw");

    for (const int score : {-3, -1, 0, 1, 7}) {
        require(accept_with_margin(score, 0) == (score >= 0), "zero margin must equal score >= 0");
    }
    require(accept_with_margin(5, 5), "score equal to margin must be accepted");
    require(!accept_with_margin(4, 5), "score below margin must be rejected");
    require(accept_with_margin(0, 0), "exact zero with zero margin must be accepted");
    require(!accept_with_margin(INT32_MIN, 0), "INT32_MIN must not be accepted");
    require(!accept_with_margin(INT32_MIN, INT32_MAX), "large margin must not overflow");

    bool negative_margin_rejected = false;
    try {
        (void)accept_with_margin(1, -1);
    } catch (const std::invalid_argument&) {
        negative_margin_rejected = true;
    }
    require(negative_margin_rejected, "negative margin must throw");
}

/* {"責務": "test_external_evaluation: 外から与えた評価値で、全合法手の順・0境界の即採用・未完了の扱い・全負の最大手を検証する", "処理": ["1: 全候補を負にして、順が全合法手の並べ替えで最大の手を選ぶことを確かめる", "2: 3番目を0にして、そこで止まることを確かめる", "3: 先頭を未完了にして、確定値の最大を選び停止理由が未完了になることを確かめる", "4: 全て未完了なら順の先頭、空の評価入力は例外になることを確かめる"], "引数": {}, "戻り値": {}, "副作用": "なし", "エラー": "条件が偽なら runtime_error"} */
void test_external_evaluation() {
    using kadoka::not_minus::CandidateEvaluation;
    using kadoka::not_minus::select_with_evaluation;
    using kadoka::not_minus::StopReason;
    const auto position =
        kadoka::shogi::Position::from_sfen("lnsgkgsnl/1r5b1/ppppppppp/9/9/9/PPPPPPPPP/1B5R1/LNSGKGSNL b - 1");
    const std::size_t legal = kadoka::shogi::generate_legal_moves(position).size();

    std::size_t calls = 0;
    const auto negative = select_with_evaluation(
        position, 7, [&](const auto&) -> std::optional<int> { return ++calls == 5 ? -1 : -100; });
    require(calls == legal && negative.order.size() == legal, "all legal moves must be evaluated once");
    require(negative.reason == StopReason::AllNegativeFallback && negative.satisfaction_margin == -1,
            "all negative must fall back to the best score");
    require(kadoka::shogi::move_to_usi(*negative.move) == kadoka::shogi::move_to_usi(negative.order[4]),
            "the best candidate must be chosen");

    calls = 0;
    const auto accepted =
        select_with_evaluation(position, 7, [&](const auto&) -> std::optional<int> { return ++calls == 3 ? 0 : -1; });
    require(calls == 3 && accepted.accepted_index == std::size_t{2} && accepted.reason == StopReason::Accepted,
            "exact zero must stop the evaluation");

    calls = 0;
    const auto partial = select_with_evaluation(position, 7, [&](const auto&) -> std::optional<int> {
        if (++calls == 1)
            return std::nullopt;
        return -10;
    });
    require(partial.reason == StopReason::IncompleteFallback && !partial.evaluated.front().complete,
            "an incomplete candidate must not be treated as a confirmed zero");
    require(kadoka::shogi::move_to_usi(*partial.move) == kadoka::shogi::move_to_usi(partial.order[1]),
            "the first confirmed best must be chosen");

    const auto none =
        select_with_evaluation(position, 7, [](const auto&) -> std::optional<int> { return std::nullopt; });
    require(none.reason == StopReason::IncompleteFallback &&
                kadoka::shogi::move_to_usi(*none.move) == kadoka::shogi::move_to_usi(none.order.front()),
            "without any confirmed score the first move in order must be chosen");

    bool thrown = false;
    try {
        (void)select_with_evaluation(position, 7, CandidateEvaluation{});
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    require(thrown, "an empty evaluation must throw");
}

} // namespace

int main() {
    try {
        test_shuffle_is_permutation_and_replayable();
        test_zero_is_accepted();
        test_all_negative_fallback();
        test_early_exit_and_replay();
        test_no_legal_move();
        test_seed_has_no_additive_collision();
        test_invalid_options_throw();
        test_statistics_helpers();
        test_reanalysis_rank_is_consistent();
        test_stability_and_rejects_illegal_move();
        test_benchmark_summary_for_all_negative();
        test_trace_json_contains_contract_keys();
        test_child_depth_upper_bound_throws();
        test_incomplete_positions_are_excluded_from_margin();
        test_mixed_incomplete_fallback_margin_counts();
        test_incomplete_reanalysis_is_excluded_from_density();
        test_zero_boundary_classification();
        test_external_evaluation();
    } catch (const std::exception& error) {
        std::cerr << "not_minus_selector_test failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "not_minus_selector_test passed (18 cases)\n";
    return 0;
}
