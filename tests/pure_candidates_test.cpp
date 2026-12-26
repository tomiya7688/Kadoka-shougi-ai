#undef NDEBUG
#include "kadoka/movegen.hpp"
#include "kadoka/pure_candidates/pure_candidates.hpp"
#include "kadoka/terminal.hpp"

#include <algorithm>
#include <cassert>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>

using namespace kadoka::shogi;
using namespace kadoka::shogi::pure_candidates;

namespace {

int failures = 0;

/*
{
  "責務": { "check": "条件が偽なら失敗として表示し、失敗数を増やす" },
  "引数": {
    "condition": "確かめる条件",
    "message": "失敗時に表示する説明"
  },
  "副作用": { "failures": "失敗数を増やす" }
}
*/
void check(bool condition, const std::string& message) {
    if (!condition) {
        ++failures;
        std::printf("FAILED: %s\n", message.c_str());
    }
}

/*
{
  "責務": { "same_move": "2 つの手が種類・移動元・移動先・成りで一致するかを判定する" },
  "引数": {
    "lhs": "比較する一方の手",
    "rhs": "比較するもう一方の手"
  },
  "戻り値": { "same": "一致すれば true" }
}
*/
bool same_move(const Move& lhs, const Move& rhs) {
    return lhs.from == rhs.from && lhs.to == rhs.to && lhs.drop_piece == rhs.drop_piece && lhs.promote == rhs.promote;
}

/*
{
  "責務": { "is_legal": "手が局面の合法手に含まれるかを判定する" },
  "引数": {
    "position": "局面",
    "move": "判定する手"
  },
  "戻り値": { "legal": "合法手なら true" }
}
*/
bool is_legal(const Position& position, const Move& move) {
    for (const Move& legal : generate_legal_moves(position)) {
        if (same_move(legal, move)) {
            return true;
        }
    }
    return false;
}

/*
{
  "責務": { "fixture_capture": "黒の金が白の飛車を取れる既知の局面（小木の正解の fixture、#493）を返す" },
  "処理": ["黒の金は 5f、白の飛車は 5e、黒玉 5i、白玉 5a。正解は 5f から 5e への取る手"],
  "戻り値": { "position": "fixture の局面（黒番）" }
}
*/
Position fixture_capture() {
    return Position::from_sfen("4k4/9/9/9/4r4/4G4/9/9/4K4 b - 1");
}

/*
{
  "責務": { "test_rng": "乱数の決定性と範囲を確かめる" }
}
*/
void test_rng() {
    Rng first(42);
    Rng second(42);
    bool same = true;
    for (int i = 0; i < 100; ++i) {
        same = same && first.next_u64() == second.next_u64();
    }
    check(same, "same seed must give the same sequence");
    Rng range(7);
    for (int i = 0; i < 1000; ++i) {
        check(range.uniform_index(5) < 5, "uniform_index must stay below n");
        const double unit = range.next_unit();
        check(unit >= 0.0 && unit < 1.0, "next_unit must be in [0,1)");
    }
    check(range.uniform_index(0) == 0, "uniform_index(0) returns 0");
}

/*
{
  "責務": { "test_minimax_fixture": "fixture で minimax（深さ 1）が正解の取る手を選ぶことを確かめる" }
}
*/
void test_minimax_fixture() {
    const Position position = fixture_capture();
    MinimaxEngine engine(1);
    const SearchResult result = engine.search(position, SearchLimits{});
    const Move expected{Square{5, 6}, Square{5, 5}, PieceType::None, false};
    check(same_move(result.best_move, expected), "minimax must capture the rook from 5f to 5e");
    check(is_legal(position, result.best_move), "minimax result must be legal");
    check(engine.name() == "pure_minimax", "minimax name must match the identifier");
}

/*
{
  "責務": { "test_alpha_beta_matches_minimax": "αβ 枝刈りが minimax と同じ手・評価値を返し、節点数が増えないことを確かめる" }
}
*/
void test_alpha_beta_matches_minimax() {
    const std::vector<Position> positions{Position::startpos(), fixture_capture()};
    for (const Position& position : positions) {
        for (unsigned depth = 1; depth <= 2; ++depth) {
            MinimaxEngine minimax(depth);
            AlphaBetaEngine alpha_beta(depth);
            const SearchResult plain = minimax.search(position, SearchLimits{});
            const SearchResult pruned = alpha_beta.search(position, SearchLimits{});
            check(same_move(plain.best_move, pruned.best_move), "alpha-beta must choose the same move as minimax");
            check(plain.score_cp == pruned.score_cp, "alpha-beta must return the same score as minimax");
            check(pruned.nodes <= plain.nodes, "alpha-beta must not visit more nodes than minimax");
        }
    }
}

/*
{
  "責務": { "test_evaluation_matches_depth_one": "評価の 1 手探索と depth 1 の minimax が同じ手・評価値になることを確かめる" }
}
*/
void test_evaluation_matches_depth_one() {
    const Position position = Position::startpos();
    EvaluationEngine evaluation;
    MinimaxEngine minimax(1);
    const SearchResult a = evaluation.search(position, SearchLimits{});
    const SearchResult b = minimax.search(position, SearchLimits{});
    check(same_move(a.best_move, b.best_move), "evaluation must match minimax depth 1");
    check(a.score_cp == b.score_cp, "evaluation score must match minimax depth 1");
    check(evaluation.name() == "pure_evaluation", "evaluation name must match the identifier");
}

/*
{
  "責務": { "test_uniform_chi_square": "一様選択が合法手に一様に分布することを、χ²検定（自由度 29、臨界値 58.3、有意水準 0.1%）で確かめる" }
}
*/
void test_uniform_chi_square() {
    const Position position = Position::startpos();
    const std::size_t move_count = generate_legal_moves(position).size();
    assert(move_count == 30);
    const std::uint64_t draws = 3000;
    std::vector<std::uint64_t> counts(move_count, 0);
    const std::vector<Move> legal = generate_legal_moves(position);
    for (std::uint64_t seed = 1; seed <= draws; ++seed) {
        UniformRandomEngine engine(seed);
        const SearchResult result = engine.search(position, SearchLimits{});
        check(is_legal(position, result.best_move), "uniform random must return a legal move");
        for (std::size_t index = 0; index < move_count; ++index) {
            if (same_move(legal[index], result.best_move)) {
                ++counts[index];
            }
        }
    }
    const double expected = static_cast<double>(draws) / static_cast<double>(move_count);
    double chi_square = 0.0;
    for (std::uint64_t count : counts) {
        const double diff = static_cast<double>(count) - expected;
        chi_square += diff * diff / expected;
    }
    check(chi_square < 58.3, "uniform random chi-square must be below the critical value");
    UniformRandomEngine repeat(5);
    UniformRandomEngine again(5);
    check(
        same_move(repeat.search(position, SearchLimits{}).best_move, again.search(position, SearchLimits{}).best_move),
        "same seed must give the same move");
}

/*
{
  "責務": { "test_epsilon_limits": "ε=0 は評価の argmax、ε=1 は一様になることを確かめる" }
}
*/
void test_epsilon_limits() {
    const Position position = fixture_capture();
    EvaluationEngine evaluation;
    const Move best = evaluation.search(position, SearchLimits{}).best_move;
    for (std::uint64_t seed = 1; seed <= 20; ++seed) {
        EpsilonGreedyEngine greedy(0.0, seed);
        check(same_move(greedy.search(position, SearchLimits{}).best_move, best),
              "epsilon 0 must always choose the argmax");
    }
    std::set<std::string> seen;
    for (std::uint64_t seed = 1; seed <= 200; ++seed) {
        EpsilonGreedyEngine uniform(1.0, seed);
        const Move chosen = uniform.search(position, SearchLimits{}).best_move;
        check(is_legal(position, chosen), "epsilon 1 must return a legal move");
        // 手の識別子（移動元・移動先・成り）を文字列にして集計する
        const std::string key = (chosen.from ? std::to_string(chosen.from->file) + std::to_string(chosen.from->rank)
                                             : std::string("drop")) +
                                ">" + std::to_string(chosen.to.file) + std::to_string(chosen.to.rank) +
                                (chosen.promote ? "+" : "");
        seen.insert(key);
    }
    check(seen.size() > 1, "epsilon 1 must spread over several moves");
    bool rejected = false;
    try {
        (void)EpsilonGreedyEngine(1.5, 1);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    check(rejected, "epsilon outside [0,1] must be rejected");
}

/*
{
  "責務": { "test_softmax_and_topk": "softmax の極限が argmax に近づき、top-k の K=1 が argmax と一致することを確かめる" }
}
*/
void test_softmax_and_topk() {
    const Position position = fixture_capture();
    EvaluationEngine evaluation;
    const Move best = evaluation.search(position, SearchLimits{}).best_move;
    for (std::uint64_t seed = 1; seed <= 20; ++seed) {
        SoftmaxSamplingEngine sharp(1e-6, seed);
        check(same_move(sharp.search(position, SearchLimits{}).best_move, best),
              "softmax with a tiny temperature must choose the argmax");
        TopKRandomEngine top1(1, seed);
        check(same_move(top1.search(position, SearchLimits{}).best_move, best), "top-1 must choose the argmax");
    }
    bool rejected = false;
    try {
        (void)SoftmaxSamplingEngine(0.0, 1);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    check(rejected, "softmax temperature 0 must be rejected");
    std::set<std::size_t> covered;
    const std::vector<Move> legal = generate_legal_moves(Position::startpos());
    for (std::uint64_t seed = 1; seed <= 500; ++seed) {
        TopKRandomEngine all(1000, seed);
        const Move chosen = all.search(Position::startpos(), SearchLimits{}).best_move;
        for (std::size_t index = 0; index < legal.size(); ++index) {
            if (same_move(legal[index], chosen)) {
                covered.insert(index);
            }
        }
    }
    check(covered.size() == legal.size(), "top-k with K above the move count must cover all moves");
}

/*
{
  "責務": { "test_median_rules": "中央値の窓と中央値の評価値の規約が、同点の startpos で規定どおりになることを確かめる" }
}
*/
void test_median_rules() {
    const Position position = Position::startpos();
    const std::vector<ScoredMove> scored = scored_root_moves(position);
    check(scored.size() == 30, "startpos must have 30 legal moves");
    // 全手が同点なら順位は列挙順。中央値の位置は (30-1)/2 = 14
    MedianRankRandomEngine rank(1, 3);
    check(same_move(rank.search(position, SearchLimits{}).best_move, scored[14].move),
          "median rank with K=1 must choose the median position (lower median)");
    MedianScoreRandomEngine score(1, 3);
    check(same_move(score.search(position, SearchLimits{}).best_move, scored[0].move),
          "median score with equal scores must take the first move by index");
    std::set<std::size_t> covered;
    for (std::uint64_t seed = 1; seed <= 300; ++seed) {
        MedianRankRandomEngine wide(1000, seed);
        const Move chosen = wide.search(position, SearchLimits{}).best_move;
        for (std::size_t index = 0; index < scored.size(); ++index) {
            if (same_move(scored[index].move, chosen)) {
                covered.insert(index);
            }
        }
    }
    check(covered.size() == scored.size(), "median rank with K above the move count must cover all moves");
}

/*
{
  "責務": { "test_weighted_choice": "重み付き選択の規約（全 0 は一様、0 の重みは選ばれない、負は拒否）を確かめる" }
}
*/
void test_weighted_choice() {
    Rng rng(9);
    std::set<std::size_t> seen;
    for (int i = 0; i < 200; ++i) {
        seen.insert(choose_weighted({0.0, 0.0, 0.0}, rng));
    }
    check(seen.size() == 3, "all-zero weights must choose uniformly");
    for (int i = 0; i < 200; ++i) {
        check(choose_weighted({0.0, 1.0, 0.0}, rng) == 1, "zero weight must never be chosen");
    }
    bool rejected = false;
    try {
        (void)choose_weighted({1.0, -1.0}, rng);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    check(rejected, "negative weight must be rejected");
}

/*
{
  "責務": { "test_uct": "UCT が合法手を返し、同じ seed と予算で同じ結果になり、予算 0 でも落ちないことを確かめる" }
}
*/
void test_uct() {
    const Position position = Position::startpos();
    UctEngine first(1.4, 200, 50, 11);
    UctEngine second(1.4, 200, 50, 11);
    const SearchResult a = first.search(position, SearchLimits{});
    const SearchResult b = second.search(position, SearchLimits{});
    check(is_legal(position, a.best_move), "uct must return a legal move");
    check(same_move(a.best_move, b.best_move) && a.score_cp == b.score_cp,
          "uct with the same seed and budget must be reproducible");
    check(a.nodes == 200, "uct must spend the iteration budget");
    SearchLimits none;
    none.node_limit = 0;
    const SearchResult zero = UctEngine(1.4, 200, 50, 11).search(position, none);
    check(zero.nodes == 0, "uct with a zero node limit must not run iterations");
    check(UctEngine().name() == "pure_mcts_uct", "uct name must match the identifier");
    bool rejected = false;
    try {
        (void)UctEngine(-1.0, 10, 10, 1);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    check(rejected, "negative exploration must be rejected");
}

/*
{
  "責務": { "test_names_and_history": "各 Engine の識別子が仕様どおりで、履歴を使わないことを確かめる" }
}
*/
void test_names_and_history() {
    check(AlphaBetaEngine().name() == "pure_alpha_beta", "alpha-beta name");
    check(EvaluationEngine().name() == "pure_evaluation", "evaluation name");
    check(UniformRandomEngine().name() == "pure_uniform_random", "uniform name");
    check(EpsilonGreedyEngine().name() == "pure_epsilon_greedy", "epsilon name");
    check(SoftmaxSamplingEngine().name() == "pure_softmax_move_sampling", "softmax name");
    check(TopKRandomEngine().name() == "pure_topk_random", "topk name");
    check(RankSamplingEngine().name() == "pure_rank_sampling", "rank name");
    check(MedianRankRandomEngine().name() == "pure_median_rank_random", "median rank name");
    check(MedianScoreRandomEngine().name() == "pure_median_score_random", "median score name");
    check(!MinimaxEngine().history_aware(), "minimax must not be history aware");
    check(!UctEngine().history_aware(), "uct must not be history aware");
    check(ProofNumberEngine().name() == "pure_proof_number_search", "proof number name");
    check(!ProofNumberEngine().history_aware(), "proof number must not be history aware");
}

/*
{
  "責務": { "test_proof_number_search": "証明数探索が 1 手詰めを証明して詰ませる手を返し、証明できない局面では評価へ fallback し、深さ 0 と予算 0 でも落ちないことを確かめる" },
  "処理": [
    "fixture は後手玉 5a、先手の飛 1c・香 6b・玉 5c。飛 1c-1a で詰む（香 6b は 6a を押さえ、5a は押さえない）",
    "証明された手を指した後の局面が、後手の負けの終局であることを Core の終端判定で確かめる",
    "startpos は予算 0 と深さ 0 で fallback になり、理由に停止理由が入ることを確かめる"
  ]
}
*/
void test_proof_number_search() {
    const Position mate = Position::from_sfen("4k4/3L5/4K3R/9/9/9/9/9/9 b - 1");
    ProofNumberEngine engine(1000, 8);
    const SearchResult proof = engine.search(mate, SearchLimits{});
    check(is_legal(mate, proof.best_move), "proof number search must return a legal move");
    check(proof.info.find("proven proof_check=ok") != std::string::npos,
          "proof number search must prove the one-move mate and pass the checker");
    const TerminalPositionResult after = adjudicate_terminal_position(mate.after_move(proof.best_move));
    check(after.status == TerminalPositionStatus::Checkmate && after.loser == Color::White,
          "the proven move must give checkmate to white");
    const SearchResult again = ProofNumberEngine(1000, 8).search(mate, SearchLimits{});
    check(same_move(proof.best_move, again.best_move) && proof.nodes == again.nodes,
          "proof number search must be deterministic");

    const SearchResult budget_zero = ProofNumberEngine(0, 8).search(mate, SearchLimits{});
    check(is_legal(mate, budget_zero.best_move), "zero budget must fall back to a legal move");
    check(budget_zero.info.find("fallback=evaluation") != std::string::npos &&
              budget_zero.info.find("unproven") != std::string::npos,
          "zero budget must report the unproven fallback");

    const Position start = Position::startpos();
    const SearchResult depth_zero = ProofNumberEngine(1000, 0).search(start, SearchLimits{});
    check(is_legal(start, depth_zero.best_move), "depth zero must fall back to a legal move");
    check(depth_zero.info.find("stop=frontier") != std::string::npos, "depth zero must stop at the frontier");
}

/*
{
  "責務": { "test_random_branch_point": "道筋の抽出が合法で、seed で再現し、branch_ply が範囲外なら抽出が無いことを確かめる" },
  "副作用": { "failures": "失敗時に増える" }
}
*/
void test_random_branch_point() {
    const Position start = Position::startpos();
    const SearchResult first = RandomBranchPointEngine(0, 4, 7).search(start, SearchLimits{});
    const SearchResult again = RandomBranchPointEngine(0, 4, 7).search(start, SearchLimits{});
    check(is_legal(start, first.best_move), "random branch root must be legal");
    check(same_move(first.best_move, again.best_move) && first.info == again.info,
          "same seed must reproduce the same branch");

    std::set<std::string> roots;
    for (std::uint64_t seed = 1; seed <= 8; ++seed) {
        const SearchResult chosen = RandomBranchPointEngine(0, 1, seed).search(start, SearchLimits{});
        roots.insert(std::to_string(chosen.best_move.to.file) + std::to_string(chosen.best_move.to.rank) +
                     (chosen.best_move.from.has_value() ? "m" : "d"));
    }
    check(roots.size() >= 2, "branch_ply 0 must draw different root moves over seeds");

    const SearchResult none = RandomBranchPointEngine(5, 2, 1).search(start, SearchLimits{});
    check(none.info.find("branch=none") != std::string::npos, "branch beyond the line must not draw");
    check(is_legal(start, none.best_move), "greedy line must return a legal move");

    bool threw = false;
    try {
        RandomBranchPointEngine(0, 0, 1);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    check(threw, "zero plies must be rejected");
}

/*
{
  "責務": { "test_cfr_regret": "regret matching の平均戦略が、固定の利得の最大の手を選ぶことを確かめる" }
}
*/
void test_cfr_regret() {
    const Position start = Position::startpos();
    const std::vector<ScoredMove> scored = scored_root_moves(start);
    std::int32_t best_score = scored.front().score_cp;
    for (const ScoredMove& entry : scored) {
        best_score = std::max(best_score, entry.score_cp);
    }
    const SearchResult result = CfrEngine(1000).search(start, SearchLimits{});
    check(is_legal(start, result.best_move), "cfr must return a legal move");
    check(result.score_cp == best_score, "cfr must choose a move with the maximum fixed payoff");
    bool threw = false;
    try {
        CfrEngine(0);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    check(threw, "zero iterations must be rejected");
}

/*
{
  "責務": { "test_gp_evaluator": "既定の Champion が EvaluationEngine と同じ手を選び、保護除算が有限値を返し、進化が再現して非増加になることを確かめる" }
}
*/
void test_gp_evaluator() {
    const Position start = Position::startpos();
    const SearchResult gp = GpEvaluatorEngine().search(start, SearchLimits{});
    const SearchResult evaluation = EvaluationEngine().search(start, SearchLimits{});
    check(same_move(gp.best_move, evaluation.best_move), "default champion must match the evaluation move");

    GpExpr division;
    division.op = GpOp::ProtectedDiv;
    GpExpr numerator;
    numerator.op = GpOp::Constant;
    numerator.constant = 5.0;
    GpExpr zero;
    zero.op = GpOp::Constant;
    zero.constant = 0.0;
    division.children = {numerator, zero};
    check(gp_evaluate(division, start) == 1.0, "protected division by zero must return the protected value");

    std::vector<Position> samples;
    Position walker = start;
    for (std::size_t step = 0; step < 6; ++step) {
        const std::vector<Move> moves = generate_legal_moves(walker);
        walker = walker.after_move(moves[step % moves.size()]);
        samples.push_back(walker);
    }
    const auto fitness = [&samples](const GpExpr& expr) {
        double error = 0.0;
        for (const Position& sample : samples) {
            const double diff = gp_evaluate(expr, sample) - static_cast<double>(static_evaluate(sample));
            error += diff * diff;
        }
        return error;
    };
    const GpEvolutionResult first = gp_evolve(3, fitness, 8, 5, 4);
    const GpEvolutionResult again = gp_evolve(3, fitness, 8, 5, 4);
    check(first.history.size() == 6, "history must hold one entry per generation including the start");
    bool non_increasing = true;
    for (std::size_t index = 1; index < first.history.size(); ++index) {
        non_increasing = non_increasing && first.history[index] <= first.history[index - 1];
    }
    check(non_increasing, "elitism must keep the best fitness non-increasing");
    check(first.best_fitness == first.history.back(), "best fitness must match the last history entry");
    check(first.history == again.history, "same seed must reproduce the same evolution");
    check(gp_depth(first.best) <= 4, "evolved tree must respect the depth limit");

    bool threw = false;
    try {
        static_cast<void>(gp_evolve(3, fitness, 0, 5, 4));
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    check(threw, "zero population must be rejected");
}

/*
{
  "責務": { "test_td_lambda": "TD(λ) の 2 局面の対局で、trace の符号交替と値の更新量が手計算と一致することを確かめる" },
  "処理": ["γ=0.9、λ=0.8、α=0.5、結果 +1。V(後) は 0.5、V(前) は −0.36 になる"]
}
*/
void test_td_lambda() {
    const Position start = Position::startpos();
    const Position after = start.after_move(generate_legal_moves(start).front());
    TdLambdaEngine td(0.5, 0.9, 0.8);
    td.learn_episode({start, after}, 1.0);
    check(std::fabs(td.value(after) - 0.5) < 1e-9, "last state must move toward the outcome");
    check(std::fabs(td.value(start) + 0.36) < 1e-9, "earlier state must take the sign-flipped trace");
    td.learn_episode({}, 1.0);
    check(is_legal(start, td.search(start, SearchLimits{}).best_move), "td search must return a legal move");
}

/*
{
  "責務": { "test_q_and_sarsa": "Q-learning の max と SARSA の実際の次の手が、手計算と一致し、SARSA の方策が写しで固定されることを確かめる" },
  "処理": ["γ=0.9、α=0.5。Q(後,x)=0.5 の後で、前の手 b の目標は −γ·0.5 で、Q(前,b) は −0.225 になる"]
}
*/
void test_q_and_sarsa() {
    const Position root = Position::startpos();
    const Move b = generate_legal_moves(root).front();
    const Position after = root.after_move(b);
    const Move x = generate_legal_moves(after).front();

    QLearningEngine q(0.5, 0.9);
    q.update(after, x, 1.0, nullptr);
    check(std::fabs(q.q_value(after, x) - 0.5) < 1e-9, "terminal update must move Q toward the reward");
    q.update(root, b, 0.0, &after);
    check(std::fabs(q.q_value(root, b) + 0.225) < 1e-9, "Q-learning must use the negated max over legal moves");
    check(!same_move(q.search(root, SearchLimits{}).best_move, b), "greedy Q must avoid the negative move");

    SarsaEngine sarsa(0.5, 0.9);
    sarsa.update(after, x, 1.0, nullptr, nullptr);
    sarsa.update(root, b, 0.0, &after, &x);
    check(std::fabs(sarsa.q_value(root, b) + 0.225) < 1e-9, "SARSA must use the actual next move");
    bool threw = false;
    try {
        sarsa.update(root, b, 0.0, &after, nullptr);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    check(threw, "SARSA must reject next without next_move");
    check(same_move(sarsa.search(root, SearchLimits{}).best_move, b),
          "before begin_episode the policy is empty, so the first legal move is chosen");
    sarsa.begin_episode();
    check(!same_move(sarsa.search(root, SearchLimits{}).best_move, b), "episode policy must use the snapshot");
}

} // namespace

int main() {
    test_rng();
    test_minimax_fixture();
    test_alpha_beta_matches_minimax();
    test_evaluation_matches_depth_one();
    test_uniform_chi_square();
    test_epsilon_limits();
    test_softmax_and_topk();
    test_median_rules();
    test_weighted_choice();
    test_uct();
    test_proof_number_search();
    test_random_branch_point();
    test_cfr_regret();
    test_gp_evaluator();
    test_td_lambda();
    test_q_and_sarsa();
    test_names_and_history();
    if (failures != 0) {
        std::printf("%d failure(s)\n", failures);
        return 1;
    }
    std::printf("pure_candidates_test: all checks passed\n");
    return 0;
}
