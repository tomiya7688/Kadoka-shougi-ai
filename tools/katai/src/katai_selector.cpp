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

// {
//   責務: [has_mate_in_one: 手番側が1手で相手を詰ませる手を持つかを判定する],
//   処理: [1: 合法手を順に指す] [2: 指した後に相手の合法手が無ければ真を返す],
//   引数: [position: 判定する局面（変更しない）],
//   戻り値: [found: 詰ませる手があれば true],
//   副作用: [なし],
//   エラー: [なし]
// }
bool has_mate_in_one(const shogi::Position& position) {
    for (const shogi::Move& move : shogi::generate_legal_moves(position)) {
        if (shogi::generate_legal_moves(position.after_move(move)).empty())
            return true;
    }
    return false;
}

// {
//   責務: [WinSearch: 勝ち変換の探索の結果（見つかった・見つからなかった・予算を超えた）を表す],
//   値: [found: 手番側が指定の手数以内に詰ませられる] [not_found: 指定の手数以内では見つからない] [budget_exceeded: 探索の予算を超え、未検出]
// }
enum class WinSearch { found, not_found, budget_exceeded };

// {
//   責務: [forced_win_within: 手番側が plies 手以内（自分の手の数）に相手を詰ませられるかを、ノード予算の内で調べる],
//   処理: [1: 予算を1つ減らし、尽きたら budget_exceeded] [2: 合法手を順に指し、相手の応手が無ければ found]
//         [3: plies が1ならその手は駄目] [4: 相手の全応手の後で plies-1 手以内に詰むなら found],
//   引数: [position: 手番側の局面（変更しない）] [plies: 手番側が指せる手の数（1以上）] [budget: 残りのノード予算（呼び出しで減る）],
//   戻り値: [result: 探索の結果],
//   副作用: [budget を減らす],
//   エラー: [なし]
// }
WinSearch forced_win_within(const shogi::Position& position, const int plies, std::int64_t& budget) {
    if (plies <= 0)
        return WinSearch::not_found;
    for (const shogi::Move& move : shogi::generate_legal_moves(position)) {
        if (--budget < 0)
            return WinSearch::budget_exceeded;
        const shogi::Position child = position.after_move(move);
        const std::vector<shogi::Move> replies = shogi::generate_legal_moves(child);
        if (replies.empty())
            return WinSearch::found;
        if (plies == 1)
            continue;
        bool all_lose = true;
        for (const shogi::Move& reply : replies) {
            const WinSearch next = forced_win_within(child.after_move(reply), plies - 1, budget);
            if (next == WinSearch::budget_exceeded)
                return WinSearch::budget_exceeded;
            if (next != WinSearch::found) {
                all_lose = false;
                break;
            }
        }
        if (all_lose)
            return WinSearch::found;
    }
    return WinSearch::not_found;
}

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
//   責務: [evaluate_candidate: 合法手1つの危険度・通常値・判断圧力・証明勝ちを求める],
//   処理: [1: 手を指した後の相手の応手を求める] [2: 応手が無ければ証明勝ちとする]
//         [3: 応手ごとの評価（根の手番側の視点）から危険度を集約する] [4: 相手の最善より lex_epsilon 以上悪い応手の数を判断圧力とする]
//         [5: 深さ2以上なら相手番の探索で通常値を求める] [6: 相手番の探索が詰みを示せば証明勝ちとする],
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
        report.forced_win = true;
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

    // 相手の最善応手（根から見て最も悪い値）より lex_epsilon 以上悪い応手は、相手の失着になる。その数を判断圧力とする。
    const double best_for_opponent = *std::min_element(reply_values.begin(), reply_values.end());
    report.pressure =
        static_cast<std::size_t>(std::count_if(reply_values.begin(), reply_values.end(), [&](double value) {
            return value > best_for_opponent + config.lex_epsilon;
        }));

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

    // 勝ち変換: 相手の全応手の後に、手番側が win_search_depth 手以内に詰ませられるかを予算内で調べる。
    report.forced_win = report.proof_win;
    if (!report.forced_win && config.detect_forced_win) {
        std::int64_t budget = config.win_search_budget;
        bool all_lose = true;
        for (const shogi::Move& reply : replies) {
            const WinSearch found = forced_win_within(child.after_move(reply), config.win_search_depth - 1, budget);
            if (found == WinSearch::budget_exceeded) {
                report.win_budget_exceeded = true;
                all_lose = false;
                break;
            }
            if (found != WinSearch::found) {
                all_lose = false;
                break;
            }
        }
        report.forced_win = all_lose;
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
//   責務: [select_lexicographic: 安全な候補を、負けにくさ → 勝ち変換 → 判断圧力の順に同程度の幅で絞る（#379）],
//   処理: [1: 安全な候補の最良の危険度から lex_epsilon 以内を残す] [2: 残りの中で最良の通常値から lex_epsilon 以内を残す]
//         [3: 残りの中で判断圧力が最大の候補を残す],
//   引数: [candidates: 報告の列] [safe: 安全な候補の添字] [lex_epsilon: 同程度とみなす幅],
//   戻り値: [indices: 最後まで残った候補の添字（空でない）],
//   副作用: [なし],
//   エラー: [なし]
// }
std::vector<std::size_t> select_lexicographic(const std::vector<CandidateReport>& candidates,
                                              const std::vector<std::size_t>& safe, const double lex_epsilon) {
    double best_risk = candidates[safe.front()].risk;
    for (const std::size_t index : safe)
        best_risk = std::max(best_risk, candidates[index].risk);
    std::vector<std::size_t> stage1;
    for (const std::size_t index : safe) {
        if (candidates[index].risk >= best_risk - lex_epsilon)
            stage1.push_back(index);
    }

    double best_normal = candidates[stage1.front()].normal;
    for (const std::size_t index : stage1)
        best_normal = std::max(best_normal, candidates[index].normal);
    // 勝ち変換（#379 の第2段）: 強制勝ちの手があれば、それだけを残す。無ければ通常値で絞る。
    std::vector<std::size_t> stage2;
    for (const std::size_t index : stage1) {
        if (candidates[index].forced_win)
            stage2.push_back(index);
    }
    if (stage2.empty()) {
        for (const std::size_t index : stage1) {
            if (candidates[index].normal >= best_normal - lex_epsilon)
                stage2.push_back(index);
        }
    }

    std::size_t best_pressure = candidates[stage2.front()].pressure;
    for (const std::size_t index : stage2)
        best_pressure = std::max(best_pressure, candidates[index].pressure);
    std::vector<std::size_t> stage3;
    for (const std::size_t index : stage2) {
        if (candidates[index].pressure == best_pressure)
            stage3.push_back(index);
    }
    return stage3;
}

// {
//   責務: [order_by_normal: 添字の列を通常値の大きい順に安定ソートする（同点は元の順）],
//   処理: [1: 通常値の大きい順に安定ソートする],
//   引数: [candidates: 報告の列] [indices: 並べる添字の列],
//   戻り値: [sorted: 並べ替えた添字の列],
//   副作用: [なし],
//   エラー: [なし]
// }
std::vector<std::size_t> order_by_normal(const std::vector<CandidateReport>& candidates,
                                         std::vector<std::size_t> indices) {
    std::stable_sort(indices.begin(), indices.end(), [&candidates](std::size_t a, std::size_t b) {
        return candidates[a].normal > candidates[b].normal;
    });
    return indices;
}

// {
//   責務: [pick_final: 残った候補から1手を選ぶ。抽選が有効なら seed で決まる抽選、無ければ統合スコアの argmax],
//   処理: [1: 通常値の順に並べる] [2: 抽選が有効なら NearBestRandomizer で選ぶ] [3: 無効なら ArgmaxSelector で選ぶ],
//   引数: [candidates: 報告の列] [indices: 残った候補の添字] [config: 設定],
//   戻り値: [move: 選んだ手。候補が無ければ nullopt],
//   副作用: [なし（抽選器は呼び出しごとに seed から作り直す）],
//   エラー: [抽選の設定が不正なら std::invalid_argument]
// }
std::optional<shogi::Move> pick_final(const std::vector<CandidateReport>& candidates,
                                      const std::vector<std::size_t>& indices, const KataiConfig& config) {
    const std::vector<std::size_t> ordered = order_by_normal(candidates, indices);
    std::vector<move_selector::ScoredMove> scored;
    scored.reserve(ordered.size());
    for (const std::size_t index : ordered)
        scored.push_back(move_selector::ScoredMove{candidates[index].move, candidates[index].fused});
    if (config.random_seed.has_value()) {
        move_selector::NearBestRandomizer randomizer(config.random_threshold, config.random_rate, *config.random_seed);
        return randomizer.select(scored);
    }
    move_selector::ArgmaxSelector selector;
    return selector.select(scored);
}

} // namespace

// {
//   責務: [validate_config: 設定値が範囲内か確かめる],
//   処理: [1: 深さ・ノード上限・尺度が正か確かめる] [2: CVaR の割合が0より大きく1以下か確かめる] [3: 重み・閾値・幅・確率が範囲内か確かめる],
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
    if (config.win_search_depth < 1)
        throw std::invalid_argument("katai win_search_depth must be 1 or more");
    if (config.win_search_budget < 1)
        throw std::invalid_argument("katai win_search_budget must be 1 or more");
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
    if (!std::isfinite(config.lex_epsilon) || config.lex_epsilon < 0.0)
        throw std::invalid_argument("katai lex_epsilon must be a non-negative finite value");
    if (!std::isfinite(config.random_threshold) || config.random_threshold < 0.0)
        throw std::invalid_argument("katai random_threshold must be a non-negative finite value");
    if (!std::isfinite(config.random_rate) || config.random_rate < 0.0 || config.random_rate > 1.0)
        throw std::invalid_argument("katai random_rate must be in [0, 1]");
}

// {
//   責務: [choose_move: 局面で、かたいやつの手を選ぶ],
//   処理: [1: 設定を検証する] [2: 合法手が無ければ no_legal_move を返す] [3: 合法手が1つなら only_move を返す]
//         [4: 各合法手の危険度・通常値・判断圧力を求める] [5: 証明勝ちの手があれば proof_win を返す]
//         [6: 危険度と通常値を統合し、危険手を判定する] [7: 安全な手が無ければ least_bad を返す]
//         [8: 安全な手を selection_mode に従って絞り、抽選が有効なら1手にする],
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
        // 合法手が1つしか無いので、評価せずにその手を返す（候補の報告は空）。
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
        decision.move = pick_final(decision.candidates, proof_indices, config);
        decision.reason = "proof_win";
        return decision;
    }
    if (safe_indices.empty()) {
        // 全手が危険でも投了せず、危険度が最も良い手を返す（least-bad）。
        decision.move = pick_final(decision.candidates, all_indices, config);
        decision.reason = "least_bad";
        return decision;
    }

    const std::vector<std::size_t> final_indices =
        config.selection_mode == SelectionMode::lexicographic
            ? select_lexicographic(decision.candidates, safe_indices, config.lex_epsilon)
            : safe_indices;
    decision.move = pick_final(decision.candidates, final_indices, config);
    decision.reason = "safe";
    return decision;
}

} // namespace kadoka::katai
