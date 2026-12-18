#include "kadoka/katai/katai_selector.hpp"

#include "kadoka/alpha_beta/alpha_beta_search.hpp"
#include "kadoka/move_selector/move_selector.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/risk_search/risk_search_strategy.hpp"
#include "kadoka/score_fusion/score_fusion.hpp"

#include <algorithm>
#include <cmath>
#include <memory>
#include <stdexcept>
#include <vector>

namespace kadoka::katai {

namespace {

// 詰みとみなす探索点の下限の余裕（詰み点 -kMateScore + 手数 が、この手数以内なら証明勝ちとする）。
constexpr int kProofMateMarginPlies = 100;

// {
//   責務: [make_risk_strategy: 設定から危険度の集約方式を作る],
//   処理: [1: CVaR の割合があれば CVaR を作る] [2: 無ければ最悪ケースを作る],
//   引数: [config: 検証済みの設定],
//   戻り値: [strategy: 危険度の集約方式],
//   副作用: [なし],
//   エラー: [割合が範囲外なら std::invalid_argument]
// }
std::unique_ptr<risk_search::RiskSearchStrategy> make_risk_strategy(const KataiConfig& config) {
    if (config.cvar_alpha.has_value())
        return std::make_unique<risk_search::CvarStrategy>(*config.cvar_alpha);
    return std::make_unique<risk_search::WorstCaseStrategy>();
}

// {
//   責務: [evaluate_candidate: 合法手1つの危険度・通常値・証明勝ちを求める],
//   処理: [1: 手を指した後の局面の相手の応手を求める] [2: 応手が無ければ証明勝ちとする]
//         [3: 応手ごとの評価（根の手番側の視点）から危険度を集約する] [4: 深さ2以上なら相手番の探索で通常値を求める]
//         [5: 相手番の探索が詰みを示せば証明勝ちとする],
//   引数: [root: 根の局面] [move: 判定する合法手] [evaluator: 評価関数] [strategy: 危険度の集約方式] [config: 設定],
//   戻り値: [report: 合法手の判定結果（unsafe と fused は含まない）],
//   副作用: [なし],
//   エラー: [危険度が求まらなければ std::runtime_error]
// }
CandidateReport evaluate_candidate(const shogi::Position& root, const shogi::Move& move,
                                   const alpha_beta::Evaluator& evaluator,
                                   const risk_search::RiskSearchStrategy& strategy, const KataiConfig& config) {
    CandidateReport report;
    report.move = move;
    const shogi::Position child = root.after_move(move);
    const std::vector<shogi::Move> replies = shogi::generate_legal_moves(child);
    if (replies.empty()) {
        // 相手に応手が無い（詰み）。証明勝ち。
        report.proof_win = true;
        report.risk = static_cast<double>(alpha_beta::kMateScore);
        report.normal = static_cast<double>(alpha_beta::kMateScore);
        return report;
    }

    // 応手ごとの評価。応手の後は根の手番側なので、評価値は根の手番側の視点になる。
    std::vector<double> reply_values;
    reply_values.reserve(replies.size());
    for (const shogi::Move& reply : replies)
        reply_values.push_back(static_cast<double>(evaluator.evaluate(child.after_move(reply))));
    const std::optional<double> risk = strategy.aggregate(reply_values);
    if (!risk.has_value())
        throw std::runtime_error("risk aggregation must produce a value for a non-empty reply list");
    report.risk = *risk;

    if (config.depth >= 2) {
        // 相手番の探索の値（相手の視点）を根の視点へ直す。
        alpha_beta::SearchOptions options;
        options.max_depth = config.depth - 1;
        options.node_limit = config.node_limit;
        const alpha_beta::AlphaBetaSearch search(evaluator);
        const alpha_beta::SearchResult result = search.search(child, options);
        report.normal = -static_cast<double>(result.score);
        if (result.score <= -alpha_beta::kMateScore + kProofMateMarginPlies)
            report.proof_win = true;
    } else {
        report.normal = -static_cast<double>(evaluator.evaluate(child));
    }
    return report;
}

// {
//   責務: [fuse_candidate: 危険度と通常値を、設定の重みで統合する],
//   処理: [1: 危険度を重み1で、通常値を normal_weight で統合する] [2: 尺度で割って加重平均を取る],
//   引数: [risk: 危険度] [normal: 通常値] [config: 設定],
//   戻り値: [score: 統合後のスコア],
//   副作用: [なし],
//   エラー: [統合できなければ std::runtime_error]
// }
double fuse_candidate(const double risk, const double normal, const KataiConfig& config) {
    const score_fusion::WeightedFusion fusion;
    const std::vector<score_fusion::FusionInput> inputs = {
        score_fusion::FusionInput{risk, config.score_scale, 1.0, 1.0},
        score_fusion::FusionInput{normal, config.score_scale, config.normal_weight, 1.0},
    };
    const std::optional<double> fused = fusion.fuse(inputs);
    if (!fused.has_value())
        throw std::runtime_error("score fusion must produce a value when the risk weight is 1");
    return *fused;
}

// {
//   責務: [pick_best: スコア付き候補の中から、通常値の大きい順（同点は先）で argmax の手を選ぶ],
//   処理: [1: 通常値の大きい順に安定ソートする（同点の順序を保つ）] [2: ArgmaxSelector で選ぶ],
//   引数: [candidates: 報告の列（選ぶ対象）] [indices: 対象の添字の列],
//   戻り値: [move: 選んだ手。対象が無ければ nullopt],
//   副作用: [なし],
//   エラー: [なし]
// }
std::optional<shogi::Move> pick_best(const std::vector<CandidateReport>& candidates, std::vector<std::size_t> indices) {
    std::stable_sort(indices.begin(), indices.end(), [&candidates](std::size_t a, std::size_t b) {
        return candidates[a].normal > candidates[b].normal;
    });
    std::vector<move_selector::ScoredMove> scored;
    scored.reserve(indices.size());
    for (const std::size_t index : indices)
        scored.push_back(move_selector::ScoredMove{candidates[index].move, candidates[index].fused});
    move_selector::ArgmaxSelector selector;
    return selector.select(scored);
}

} // namespace

// {
//   責務: [validate_config: 設定値が範囲内か確かめる],
//   処理: [1: 深さ・ノード上限・尺度が正か確かめる] [2: CVaR の割合が0より大きく1以下か確かめる] [3: 重みと閾値が0以上の有限値か確かめる],
//   引数: [config: 確かめる設定],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [範囲外・非有限なら std::invalid_argument]
// }
void validate_config(const KataiConfig& config) {
    if (config.depth < 1)
        throw std::invalid_argument("katai depth must be 1 or more");
    if (config.node_limit < 1)
        throw std::invalid_argument("katai node_limit must be 1 or more");
    if (!std::isfinite(config.score_scale) || config.score_scale <= 0.0)
        throw std::invalid_argument("katai score_scale must be a positive finite value");
    if (config.cvar_alpha.has_value()) {
        const double alpha = *config.cvar_alpha;
        if (!std::isfinite(alpha) || alpha <= 0.0 || alpha > 1.0)
            throw std::invalid_argument("katai cvar_alpha must be in (0, 1]");
    }
    if (!std::isfinite(config.normal_weight) || config.normal_weight < 0.0)
        throw std::invalid_argument("katai normal_weight must be a non-negative finite value");
    if (!std::isfinite(config.unsafe_loss) || config.unsafe_loss < 0.0)
        throw std::invalid_argument("katai unsafe_loss must be a non-negative finite value");
}

// {
//   責務: [choose_move: 局面で、かたいやつの手を選ぶ],
//   処理: [1: 設定を検証する] [2: 合法手が無ければ no_legal_move を返す] [3: 合法手が1つなら only_move を返す]
//         [4: 各合法手の危険度と通常値を求める] [5: 証明勝ちの手があれば proof_win を返す]
//         [6: 危険度と通常値を統合する] [7: 根の評価から unsafe_loss を超えて悪化する手を危険手とする]
//         [8: 安全な手が無ければ least_bad を返す] [9: 安全な手の中から選ぶ],
//   引数: [position: 局面（変更しない）] [evaluator: 評価関数] [config: 選択の設定],
//   戻り値: [decision: 選んだ手・理由・候補の報告],
//   副作用: [なし],
//   エラー: [設定が不正なら std::invalid_argument]
// }
KataiDecision choose_move(const shogi::Position& position, const alpha_beta::Evaluator& evaluator,
                          const KataiConfig& config) {
    validate_config(config);
    KataiDecision decision;
    const std::vector<shogi::Move> legal = shogi::generate_legal_moves(position);
    if (legal.empty()) {
        decision.reason = "no_legal_move";
        return decision;
    }
    if (legal.size() == 1) {
        // 合法手が1つしか無いので、評価せずにその手を返す。
        decision.move = legal.front();
        decision.reason = "only_move";
        return decision;
    }

    const std::unique_ptr<risk_search::RiskSearchStrategy> strategy = make_risk_strategy(config);
    const double root_value = static_cast<double>(evaluator.evaluate(position));
    decision.candidates.reserve(legal.size());
    for (const shogi::Move& move : legal) {
        CandidateReport report = evaluate_candidate(position, move, evaluator, *strategy, config);
        report.fused = fuse_candidate(report.risk, report.normal, config);
        report.unsafe = !report.proof_win && report.risk < root_value - config.unsafe_loss;
        decision.candidates.push_back(report);
    }

    std::vector<std::size_t> proof_indices;
    std::vector<std::size_t> safe_indices;
    std::vector<std::size_t> all_indices;
    for (std::size_t i = 0; i < decision.candidates.size(); ++i) {
        const CandidateReport& report = decision.candidates[i];
        all_indices.push_back(i);
        if (report.proof_win)
            proof_indices.push_back(i);
        if (!report.unsafe)
            safe_indices.push_back(i);
    }
    decision.safe_count = safe_indices.size();

    if (!proof_indices.empty()) {
        decision.move = pick_best(decision.candidates, proof_indices);
        decision.reason = "proof_win";
        return decision;
    }
    if (!safe_indices.empty()) {
        decision.move = pick_best(decision.candidates, safe_indices);
        decision.reason = "safe";
        return decision;
    }
    // 全手が危険でも投了せず、危険度が最も良い手を返す（least-bad）。
    decision.move = pick_best(decision.candidates, all_indices);
    decision.reason = "least_bad";
    return decision;
}

} // namespace kadoka::katai
