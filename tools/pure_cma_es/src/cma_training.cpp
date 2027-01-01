#include "kadoka/pure_cma_es/cma_training.hpp"

#include "kadoka/alpha_beta/alpha_beta_search.hpp"
#include "kadoka/best/manifest.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/pure_cma_es/cma_engine.hpp"
#include "kadoka/pure_cma_es/cma_es.hpp"
#include "kadoka/runtime/headless_match.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <memory>
#include <random>
#include <sstream>
#include <stdexcept>
#include <utility>

namespace kadoka::pure_cma_es {
namespace {

// 開始局面ごとのseed領域
constexpr std::uint64_t kOpeningSeedDomain = 0x6f70656eULL;

// {
//   責務: [splitmix64: 64bit値を混ぜて別の64bit値にする],
//   処理: [1: SplitMix64 の定数で混ぜる],
//   引数: [value: 混ぜる値],
//   戻り値: [mixed: 混ぜた値],
//   副作用: [なし],
//   エラー: [なし]
// }
std::uint64_t splitmix64(std::uint64_t value) noexcept {
    value += 0x9E3779B97F4A7C15ULL;
    value = (value ^ (value >> 30)) * 0xBF58476D1CE4E5B9ULL;
    value = (value ^ (value >> 27)) * 0x94D049BB133111EBULL;
    return value ^ (value >> 31);
}

// {
//   責務: [validate_budget: 予算が使える値かを確かめる],
//   処理: [1: 深さ・ノード・時間・最大手数が1以上かを調べる],
//   引数: [budget: 検査する予算],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [std::invalid_argument: 0以下の値がある]
// }
void validate_budget(const MatchBudget& budget) {
    if (budget.depth == 0 || budget.node_limit == 0 || budget.max_plies == 0 ||
        (budget.time_limit_ms.has_value() && *budget.time_limit_ms == 0)) {
        throw std::invalid_argument("pure_cma_es match budget values must be 1 or more");
    }
}

// {
//   責務: [to_search_limits: 対局の予算を Engine の探索上限に写す],
//   処理: [1: 深さとノードを写す] [2: 時間があればミリ秒で写す],
//   引数: [budget: 予算],
//   戻り値: [limits: 探索上限],
//   副作用: [なし],
//   エラー: [なし]
// }
shogi::SearchLimits to_search_limits(const MatchBudget& budget) {
    shogi::SearchLimits limits;
    limits.depth_limit = budget.depth;
    limits.node_limit = budget.node_limit;
    if (budget.time_limit_ms.has_value()) {
        limits.time_limit = std::chrono::milliseconds(static_cast<std::int64_t>(*budget.time_limit_ms));
    }
    return limits;
}

// {
//   責務: [MaterialAlphaBetaEngine: 素材評価だけで固定のαβ探索をする学習の固定相手],
//   処理: ["合法手の先頭を fallback にする" "上限を探索の設定に写して探索する" "最善手が無ければ fallback を返す"],
//   フィールド: [evaluator_: 素材評価],
//   補足: [学習対象ではない。相手の協力を前提にしないための固定の基準]
// }
class MaterialAlphaBetaEngine final : public shogi::Engine {
  public:
    // {
    //   責務: [name: Engine の表示名を返す],
    //   戻り値: [name: alpha_beta_material],
    //   副作用: [なし],
    //   エラー: [なし]
    // }
    [[nodiscard]] std::string name() const override {
        return "alpha_beta_material";
    }

    // {
    //   責務: [search: 素材評価のαβ探索で手を選ぶ],
    //   処理: ["合法手の先頭を確保する" "探索して最善手を採る" "無ければ fallback"],
    //   引数: [position: 局面] [limits: 深さ・ノード・時間の上限],
    //   戻り値: [result: 最善手・評価値・ノード数・深さ],
    //   副作用: [なし],
    //   エラー: [std::invalid_argument: 上限が0以下]
    // }
    [[nodiscard]] shogi::SearchResult search(const shogi::Position& position,
                                             const shogi::SearchLimits& limits) override {
        const std::vector<shogi::Move> legal = shogi::generate_legal_moves(position);
        alpha_beta::SearchOptions options;
        options.max_depth = limits.depth_limit.has_value() ? static_cast<int>(*limits.depth_limit) : 2;
        options.node_limit = limits.node_limit.has_value() ? static_cast<std::int64_t>(*limits.node_limit) : 100000;
        if (limits.time_limit.has_value()) {
            options.time_limit_ms = limits.time_limit->count();
        }
        const alpha_beta::AlphaBetaSearch searcher(evaluator_);
        const alpha_beta::SearchResult found = searcher.search(position, options);
        shogi::SearchResult result;
        if (found.best_move.has_value()) {
            result.best_move = *found.best_move;
        } else if (!legal.empty()) {
            result.best_move = legal.front();
        }
        result.score_cp = found.score;
        result.nodes = found.nodes;
        result.depth = static_cast<unsigned>(std::max(found.depth_reached, 0));
        result.info = "alpha_beta_material";
        return result;
    }

  private:
    alpha_beta::MaterialEvaluator evaluator_{};
};

// {
//   責務: [MeasuredEngine: 内側の Engine の探索時間とノード数を手ごとに記録する包み],
//   処理: ["search の前後で時間を測る" "探索の結果のノード数を足す" "結果は変えずに返す"],
//   フィールド: [inner_: 内側の Engine（参照）] [times_ms_: 1手ごとの探索時間] [nodes_: ノード数の合計],
//   補足: [同一予算の baseline 比較で、p95時間と計算量を測るために使う]
// }
class MeasuredEngine final : public shogi::Engine {
  public:
    // {
    //   責務: [MeasuredEngine: 包む Engine を受け取る],
    //   引数: [inner: 内側の Engine（寿命は呼び出し側が保証する）],
    //   戻り値: [engine: 包み]
    // }
    explicit MeasuredEngine(shogi::Engine& inner) : inner_(inner) {}

    // {
    //   責務: [name: 内側の Engine の名前を返す],
    //   戻り値: [name: 名前],
    //   副作用: [なし],
    //   エラー: [なし]
    // }
    [[nodiscard]] std::string name() const override {
        return inner_.name();
    }

    // {
    //   責務: [search: 内側の探索を呼び、時間とノード数を記録する],
    //   処理: ["開始時刻を取る" "内側を呼ぶ" "経過ミリ秒とノード数を記録する"],
    //   引数: [position: 局面] [limits: 上限],
    //   戻り値: [result: 内側の結果],
    //   副作用: [times_ms_ と nodes_ が増える],
    //   エラー: [内側が投げた例外はそのまま伝える]
    // }
    [[nodiscard]] shogi::SearchResult search(const shogi::Position& position,
                                             const shogi::SearchLimits& limits) override {
        const auto started = std::chrono::steady_clock::now();
        shogi::SearchResult result = inner_.search(position, limits);
        const std::chrono::duration<double, std::milli> elapsed = std::chrono::steady_clock::now() - started;
        times_ms_.push_back(elapsed.count());
        nodes_ += result.nodes;
        return result;
    }

    // {
    //   責務: [times_ms: 記録した1手ごとの探索時間を返す],
    //   戻り値: [times: ミリ秒の列],
    //   副作用: [なし],
    //   エラー: [なし]
    // }
    [[nodiscard]] const std::vector<double>& times_ms() const noexcept {
        return times_ms_;
    }

    // {
    //   責務: [nodes: 記録したノード数の合計を返す],
    //   戻り値: [nodes: 合計],
    //   副作用: [なし],
    //   エラー: [なし]
    // }
    [[nodiscard]] std::uint64_t nodes() const noexcept {
        return nodes_;
    }

  private:
    shogi::Engine& inner_;
    std::vector<double> times_ms_{};
    std::uint64_t nodes_ = 0;
};

// {
//   責務: [is_bad_move: 固定の素材評価αβで見て、指した手が最善より大きく悪いかを判定する],
//   処理: [
//     "局面の最善の値を judge_depth の探索で求める",
//     "指した手の値を、指した後の局面の judge_depth - 1 の探索の符号反転で求める",
//     "最善との差が閾値以上なら悪手とする"
//   ],
//   引数: [position: 指す前の局面] [move: 指した手] [threshold_cp: 悪手の閾値] [judge_depth: 判定の深さ（2以上）],
//   戻り値: [bad: 悪手ならtrue],
//   副作用: [なし],
//   エラー: [なし]
// }
bool is_bad_move(const shogi::Position& position, const shogi::Move& move, int threshold_cp, unsigned judge_depth) {
    const alpha_beta::MaterialEvaluator judge;
    const alpha_beta::AlphaBetaSearch searcher(judge);
    alpha_beta::SearchOptions options;
    options.max_depth = static_cast<int>(judge_depth);
    const int best = searcher.search(position, options).score;
    options.max_depth = static_cast<int>(judge_depth) - 1;
    const int played = -searcher.search(position.after_move(move), options).score;
    return best - played >= threshold_cp;
}

// {
//   責務: [weights_text: 重みを17桁・カンマ区切りの文字列にする],
//   処理: [1: 各重みを %.17g で書いて連結する],
//   引数: [weights: 重み],
//   戻り値: [text: 文字列],
//   副作用: [なし],
//   エラー: [なし]
// }
std::string weights_text(const std::vector<double>& weights) {
    std::string text;
    for (std::size_t i = 0; i < weights.size(); ++i) {
        char buffer[64];
        std::snprintf(buffer, sizeof(buffer), "%.17g", weights[i]);
        text += (i == 0 ? "" : ",");
        text += buffer;
    }
    return text;
}

// {
//   責務: [time_text: 任意の時間上限を文字列にする],
//   処理: [1: 値があれば数字、無ければ none],
//   引数: [budget: 予算],
//   戻り値: [text: 文字列],
//   副作用: [なし],
//   エラー: [なし]
// }
std::string time_text(const MatchBudget& budget) {
    return budget.time_limit_ms.has_value() ? std::to_string(*budget.time_limit_ms) : "none";
}

// {
//   責務: [budget_config: 予算を設定hash用の文字列mapにする],
//   処理: [1: 深さ・ノード・時間・最大手数を文字列で入れる],
//   引数: [budget: 予算],
//   戻り値: [config: map],
//   副作用: [なし],
//   エラー: [なし]
// }
std::map<std::string, std::string> budget_config(const MatchBudget& budget) {
    return {{"depth", std::to_string(budget.depth)},
            {"node_limit", std::to_string(budget.node_limit)},
            {"time_limit_ms", time_text(budget)},
            {"max_plies", std::to_string(budget.max_plies)}};
}

// {
//   責務: [short_hash: 設定mapのhashの先頭12桁（sha256:接頭辞なし）を返す],
//   処理: [1: compute_config_hash の16進の先頭12桁を切り出す],
//   引数: [config: 設定map],
//   戻り値: [hash12: 12桁の16進],
//   副作用: [なし],
//   エラー: [なし]
// }
std::string short_hash(const std::map<std::string, std::string>& config) {
    return best::compute_config_hash(config).substr(7, 12);
}

// {
//   責務: [result_name: 対局結果を保存用の名前にする],
//   処理: [1: GameResult を固定名に対応付ける],
//   引数: [result: 結果],
//   戻り値: [name: 名前],
//   副作用: [なし],
//   エラー: [なし]
// }
const char* result_name(shogi::runtime::GameResult result) {
    switch (result) {
    case shogi::runtime::GameResult::BlackWin:
        return "black_win";
    case shogi::runtime::GameResult::WhiteWin:
        return "white_win";
    case shogi::runtime::GameResult::Draw:
        return "draw";
    case shogi::runtime::GameResult::ReplayRequired:
        return "replay_required";
    case shogi::runtime::GameResult::Unresolved:
        return "unresolved";
    }
    return "unknown";
}

// {
//   責務: [reason_name: 終局理由を保存用の名前にする],
//   処理: [1: GameEndReason を固定名に対応付ける],
//   引数: [reason: 理由],
//   戻り値: [name: 名前],
//   副作用: [なし],
//   エラー: [なし]
// }
const char* reason_name(shogi::runtime::GameEndReason reason) {
    switch (reason) {
    case shogi::runtime::GameEndReason::Checkmate:
        return "checkmate";
    case shogi::runtime::GameEndReason::Repetition:
        return "repetition";
    case shogi::runtime::GameEndReason::PerpetualCheckViolation:
        return "perpetual_check";
    case shogi::runtime::GameEndReason::Resignation:
        return "resignation";
    case shogi::runtime::GameEndReason::TimeForfeit:
        return "time_forfeit";
    case shogi::runtime::GameEndReason::Impasse:
        return "impasse";
    case shogi::runtime::GameEndReason::NoLegalMoves:
        return "no_legal_moves";
    case shogi::runtime::GameEndReason::EngineAttemptLimit:
        return "engine_attempt_limit";
    case shogi::runtime::GameEndReason::PlyLimit:
        return "ply_limit";
    }
    return "unknown";
}

// {
//   責務: [make_match_limits: 予算から headless 対局の上限を作る],
//   処理: [1: 先後の探索上限と最大手数を予算から写す],
//   引数: [budget: 予算],
//   戻り値: [limits: 対局の上限],
//   副作用: [なし],
//   エラー: [なし]
// }
shogi::runtime::MatchLimits make_match_limits(const MatchBudget& budget) {
    shogi::runtime::MatchLimits limits;
    limits.black_search = to_search_limits(budget);
    limits.white_search = to_search_limits(budget);
    limits.max_plies = budget.max_plies;
    return limits;
}

} // namespace

// {
//   責務: [PairedMatchStats::score: a側の対局スコアを返す],
//   処理: [1: (勝 + 0.5 * 分) / 対局数。対局が無ければ0.5],
//   引数: [],
//   戻り値: [score: 0以上1以下],
//   副作用: [なし],
//   エラー: [なし]
// }
double PairedMatchStats::score() const noexcept {
    if (games == 0) {
        return 0.5;
    }
    return (static_cast<double>(wins) + 0.5 * static_cast<double>(draws)) / static_cast<double>(games);
}

// {
//   責務: [derive_seed: 基準seed・領域・番号から別のseedを決定的に作る],
//   処理: [1: 領域と番号を SplitMix64 で順に混ぜる],
//   引数: [base: 基準seed] [domain: 領域] [index: 番号],
//   戻り値: [seed: 導出したseed],
//   副作用: [なし],
//   エラー: [なし]
// }
std::uint64_t derive_seed(std::uint64_t base, std::uint64_t domain, std::uint64_t index) noexcept {
    return splitmix64(splitmix64(splitmix64(base) ^ domain) ^ index);
}

// {
//   責務: [make_opening: seedから開始局面を作る],
//   処理: ["乱数を seed で初期化する" "plies 回、合法手から1つ選んで指す" "指した後に合法手が無くなる手は選ばず止める"],
//   引数: [seed: 乱数seed] [plies: 指す手数],
//   戻り値: [position: 開始局面],
//   副作用: [なし],
//   エラー: [なし]
// }
shogi::Position make_opening(std::uint64_t seed, unsigned plies) {
    std::mt19937_64 rng(seed);
    shogi::Position position = shogi::Position::startpos();
    for (unsigned i = 0; i < plies; ++i) {
        const std::vector<shogi::Move> moves = shogi::generate_legal_moves(position);
        if (moves.empty()) {
            break;
        }
        const shogi::Move& chosen = moves[static_cast<std::size_t>(rng() % moves.size())];
        shogi::Position next = position.after_move(chosen);
        if (shogi::generate_legal_moves(next).empty()) {
            break;
        }
        position = std::move(next);
    }
    return position;
}

// {
//   責務: [make_fixed_opponent: 学習の固定相手の Engine を作る],
//   処理: [1: 素材評価のαβ探索の Engine を作る],
//   引数: [],
//   戻り値: [engine: 固定相手],
//   副作用: [なし],
//   エラー: [なし]
// }
std::unique_ptr<shogi::Engine> make_fixed_opponent() {
    return std::make_unique<MaterialAlphaBetaEngine>();
}

// {
//   責務: [play_paired_matches: 同じ開始局面を先後入れ替えて a と b を対戦させ、a側の視点で集計する],
//   処理: [
//     "予算とペア数を検証する",
//     "ペア番号ごとに seed から開始局面を作る",
//     "a先手・a後手の2局を headless 対局で指し、勝敗・不正な手・手数を集計する",
//     "観察関数があれば各局の開始局面と指し手を渡す"
//   ],
//   引数: [a: 集計側] [b: 相手側] [budget: 同一の予算] [seed: 基準seed] [pairs: ペア数] [opening_plies: 無作為手数]
//   [on_game: 各局の観察関数],
//   戻り値: [stats: a側の集計],
//   副作用: [a・b の search が呼ばれる],
//   エラー: [std::invalid_argument: 予算が0以下、またはペア数が0]
// }
PairedMatchStats play_paired_matches(shogi::Engine& a, shogi::Engine& b, const MatchBudget& budget, std::uint64_t seed,
                                     unsigned pairs, unsigned opening_plies, const GameObserver& on_game) {
    validate_budget(budget);
    if (pairs == 0) {
        throw std::invalid_argument("pure_cma_es pair count must be 1 or more");
    }
    const shogi::runtime::MatchLimits limits = make_match_limits(budget);
    PairedMatchStats stats;
    for (unsigned pair = 0; pair < pairs; ++pair) {
        const shogi::Position opening = make_opening(derive_seed(seed, kOpeningSeedDomain, pair), opening_plies);
        for (unsigned side = 0; side < 2; ++side) {
            const bool a_is_black = side == 0;
            const shogi::runtime::MatchResult match = a_is_black
                                                          ? shogi::runtime::run_headless_match(a, b, opening, limits)
                                                          : shogi::runtime::run_headless_match(b, a, opening, limits);
            ++stats.games;
            stats.total_plies += match.accepted_moves.size();
            stats.a_illegal += a_is_black ? match.black_illegal_outputs : match.white_illegal_outputs;
            stats.b_illegal += a_is_black ? match.white_illegal_outputs : match.black_illegal_outputs;
            const auto& outcome = match.outcome;
            const bool decided =
                outcome.winner.has_value() && (outcome.result == shogi::runtime::GameResult::BlackWin ||
                                               outcome.result == shogi::runtime::GameResult::WhiteWin);
            if (!decided) {
                ++stats.draws;
                if (outcome.result != shogi::runtime::GameResult::Draw) {
                    ++stats.unresolved;
                }
            } else if ((*outcome.winner == shogi::Color::Black) == a_is_black) {
                ++stats.wins;
            } else {
                ++stats.losses;
            }
            if (on_game) {
                on_game(opening, match.accepted_moves, a_is_black);
            }
        }
    }
    return stats;
}

// {
//   責務: [evaluate_weights: 重みの探索器を固定相手と先後ペアで対戦させて評価する],
//   処理: ["重みから PureCmaEsEngine を作る" "固定相手と対戦させる"],
//   引数: [weights: 特徴重み] [budget: 予算] [seed: 評価ごとのseed] [pairs: ペア数] [opening_plies: 無作為手数],
//   戻り値: [stats: 候補側の集計],
//   副作用: [なし],
//   エラー: [std::invalid_argument: 重みが不正、または予算が0以下]
// }
PairedMatchStats evaluate_weights(const std::vector<double>& weights, const MatchBudget& budget, std::uint64_t seed,
                                  unsigned pairs, unsigned opening_plies) {
    PureCmaEsEngine candidate(weights);
    const std::unique_ptr<shogi::Engine> opponent = make_fixed_opponent();
    return play_paired_matches(candidate, *opponent, budget, seed, pairs, opening_plies);
}

// {
//   責務: [train: CMA-ESで対局スコアを最大にする特徴重みを学習する],
//   処理: [
//     "設定を検証し、最適化器を作る（再開用チェックポイントがあれば復元する）",
//     "世代ごとに候補を標本抽出し、同じ世代の全候補を同じseedの開始局面・固定相手で評価する",
//     "対局スコアを評価値として tell し、世代の経過を記録する",
//     "最終の平均を固定の重みとし、チェックポイントと記録を作る"
//   ],
//   引数: [config: 学習設定],
//   戻り値: [result: 最終重み・経過・チェックポイント・記録],
//   副作用: [なし],
//   エラー: [std::invalid_argument: 設定が不正]
// }
TrainingResult train(const TrainingConfig& config) {
    validate_budget(config.budget);
    if (config.pairs_per_candidate == 0) {
        throw std::invalid_argument("pure_cma_es pairs_per_candidate must be 1 or more");
    }
    std::vector<double> start = config.initial_weights.empty() ? reference_weights() : config.initial_weights;
    if (start.size() != kFeatureCount) {
        throw std::invalid_argument("pure_cma_es initial weights must match the feature count");
    }
    CmaEsConfig cma_config;
    cma_config.initial_mean = start;
    cma_config.sigma = config.sigma;
    cma_config.seed = config.seed;
    CmaEsOptimizer optimizer = config.resume_checkpoint.empty() ? CmaEsOptimizer(cma_config)
                                                                : CmaEsOptimizer::deserialize(config.resume_checkpoint);
    if (optimizer.dimension() != kFeatureCount) {
        throw std::invalid_argument("pure_cma_es checkpoint dimension must match the feature count");
    }

    TrainingResult result;
    for (unsigned step = 0; step < config.generations; ++step) {
        const std::uint64_t seed = derive_seed(config.seed, kTrainingSeedDomain, optimizer.generation());
        const std::vector<std::vector<double>> candidates = optimizer.ask();
        std::vector<double> fitness;
        fitness.reserve(candidates.size());
        GenerationRecord record;
        double total = 0.0;
        for (const std::vector<double>& candidate : candidates) {
            // 同じ世代の全候補が同じ seed（同じ開始局面）で評価される
            const PairedMatchStats stats =
                evaluate_weights(candidate, config.budget, seed, config.pairs_per_candidate, config.opening_plies);
            const double score = stats.score();
            fitness.push_back(score);
            total += score;
            record.best_score = std::max(record.best_score, score);
            record.total_plies += stats.total_plies;
            record.illegal_outputs += stats.a_illegal;
        }
        optimizer.tell(candidates, fitness);
        record.generation = optimizer.generation();
        record.mean_score = total / static_cast<double>(candidates.size());
        record.sigma = optimizer.sigma();
        record.mean = optimizer.mean();
        result.illegal_outputs += record.illegal_outputs;
        result.history.push_back(std::move(record));
    }

    result.weights = optimizer.mean();
    result.checkpoint = optimizer.serialize();
    result.record.feature_schema = std::string(kFeatureSchemaId);
    result.record.feature_names.assign(kFeatureNames.begin(), kFeatureNames.end());
    result.record.engine_config_version = kEngineConfigVersion;
    result.record.checkpoint_version = kCheckpointSchemaVersion;
    result.record.seed = config.seed;
    result.record.generations = optimizer.generation();
    result.record.lambda = optimizer.lambda();
    result.record.sigma0 = config.sigma;
    result.record.pairs_per_candidate = config.pairs_per_candidate;
    result.record.opening_plies = config.opening_plies;
    result.record.budget = config.budget;
    result.record.weights = result.weights;
    return result;
}

// {
//   責務: [decide_promotion: heldout の対局で候補が基準重みを上回るかで昇格を判定する],
//   処理: [
//     "学習の領域と別のseedを導出する",
//     "候補と基準重みを同じ開始局面で固定相手に対戦させる",
//     "候補の不正な手があれば昇格しない。無ければ 候補 > 基準 + margin のとき昇格する"
//   ],
//   引数: [candidate: 学習後の重み] [baseline: 基準重み] [config: heldout 設定],
//   戻り値: [decision: 昇格判定],
//   副作用: [なし],
//   エラー: [std::invalid_argument: 重み・設定が不正]
// }
PromotionDecision decide_promotion(const std::vector<double>& candidate, const std::vector<double>& baseline,
                                   const PromotionConfig& config) {
    if (!std::isfinite(config.margin)) {
        throw std::invalid_argument("pure_cma_es promotion margin must be finite");
    }
    const std::uint64_t seed = derive_seed(config.seed, kHeldoutSeedDomain, 0);
    const PairedMatchStats candidate_stats =
        evaluate_weights(candidate, config.budget, seed, config.pairs, config.opening_plies);
    const PairedMatchStats baseline_stats =
        evaluate_weights(baseline, config.budget, seed, config.pairs, config.opening_plies);
    PromotionDecision decision;
    decision.candidate_score = candidate_stats.score();
    decision.baseline_score = baseline_stats.score();
    decision.illegal_outputs = candidate_stats.a_illegal;
    if (decision.illegal_outputs > 0) {
        decision.reason = "illegal_output";
    } else if (decision.candidate_score > decision.baseline_score + config.margin) {
        decision.promoted = true;
        decision.reason = "promoted";
    } else {
        decision.reason = "not_better";
    }
    return decision;
}

// {
//   責務: [percentile95: 値の列のp95を返す],
//   処理: ["昇順に並べる" "順位 ceil(0.95*n) の値を返す"],
//   引数: [values: 値の列],
//   戻り値: [p95: p95。空なら0],
//   副作用: [なし],
//   エラー: [なし]
// }
double percentile95(std::vector<double> values) {
    if (values.empty()) {
        return 0.0;
    }
    std::sort(values.begin(), values.end());
    const std::size_t rank = static_cast<std::size_t>(std::ceil(0.95 * static_cast<double>(values.size())));
    return values[std::max<std::size_t>(rank, 1) - 1];
}

namespace {

// {
//   責務: [compare_engines: 2つの Engine を同じ予算で対戦させて指標を比べる共通処理],
//   処理: [
//     "設定を検証し、両 Engine を測定の包みで包む",
//     "先後ペアで直接対戦させ、各局の指し手を素材評価αβで悪手判定する",
//     "探索時間のp95と平均、ノード数の合計を求める"
//   ],
//   引数: [trained_engine: 比較の主側 Engine] [baseline_engine: 相手側 Engine] [config: 比較設定],
//   戻り値: [comparison: 両者の指標（trained が主側）],
//   副作用: [両 Engine の search が呼ばれる],
//   エラー: [std::invalid_argument: 設定が不正]
// }
BaselineComparison compare_engines(shogi::Engine& trained_engine, shogi::Engine& baseline_engine,
                                   const ComparisonConfig& config) {
    if (config.judge_depth < 2) {
        throw std::invalid_argument("pure_cma_es judge depth must be 2 or more");
    }
    MeasuredEngine trained_measured(trained_engine);
    MeasuredEngine baseline_measured(baseline_engine);

    std::uint64_t trained_moves = 0;
    std::uint64_t trained_bad = 0;
    std::uint64_t baseline_moves = 0;
    std::uint64_t baseline_bad = 0;
    const GameObserver observer = [&](const shogi::Position& opening, const std::vector<shogi::Move>& moves,
                                      bool trained_is_black) {
        shogi::Position position = opening;
        for (const shogi::Move& move : moves) {
            const bool trained_moves_now = (position.side_to_move() == shogi::Color::Black) == trained_is_black;
            const bool bad = is_bad_move(position, move, config.bad_move_threshold_cp, config.judge_depth);
            (trained_moves_now ? trained_moves : baseline_moves) += 1;
            (trained_moves_now ? trained_bad : baseline_bad) += bad ? 1 : 0;
            position = position.after_move(move);
        }
    };
    const PairedMatchStats stats = play_paired_matches(trained_measured, baseline_measured, config.budget, config.seed,
                                                       config.pairs, config.opening_plies, observer);

    const auto fill = [](SideMetrics& side, const MeasuredEngine& engine, std::uint64_t moves, std::uint64_t bad,
                         unsigned games, unsigned wins, unsigned draws, unsigned losses, double rate,
                         unsigned illegal) {
        side.games = games;
        side.wins = wins;
        side.draws = draws;
        side.losses = losses;
        side.win_rate = rate;
        side.moves = moves;
        side.bad_moves = bad;
        side.bad_move_rate = moves == 0 ? 0.0 : static_cast<double>(bad) / static_cast<double>(moves);
        double sum = 0.0;
        for (const double value : engine.times_ms()) {
            sum += value;
        }
        side.mean_ms = engine.times_ms().empty() ? 0.0 : sum / static_cast<double>(engine.times_ms().size());
        side.p95_ms = percentile95(engine.times_ms());
        side.nodes = engine.nodes();
        side.illegal_outputs = illegal;
    };
    BaselineComparison comparison;
    comparison.config = config;
    fill(comparison.trained, trained_measured, trained_moves, trained_bad, stats.games, stats.wins, stats.draws,
         stats.losses, stats.score(), stats.a_illegal);
    fill(comparison.baseline, baseline_measured, baseline_moves, baseline_bad, stats.games, stats.losses, stats.draws,
         stats.wins, 1.0 - stats.score(), stats.b_illegal);
    return comparison;
}

} // namespace

// {
//   責務: [compare_with_baseline: 学習後と基準重みの探索器を同一予算で対戦させて指標を比べる],
//   処理: ["両重みの Engine を作る" "共通処理で対戦・指標化する"],
//   引数: [trained: 学習後の重み] [baseline: 基準重み] [config: 比較設定],
//   戻り値: [comparison: 両者の指標],
//   副作用: [なし],
//   エラー: [std::invalid_argument: 重み・設定が不正]
// }
BaselineComparison compare_with_baseline(const std::vector<double>& trained, const std::vector<double>& baseline,
                                         const ComparisonConfig& config) {
    PureCmaEsEngine trained_engine(trained);
    PureCmaEsEngine baseline_engine(baseline);
    return compare_engines(trained_engine, baseline_engine, config);
}

// {
//   責務: [compare_with_alpha_beta_equal_time: 学習後の探索器を、同じ時間予算の素材評価αβと対戦させて指標を比べる],
//   処理: ["時間予算が指定されているか確かめる" "固定相手を作る" "共通処理で対戦・指標化する"],
//   引数: [trained: 学習後の重み] [config: 比較設定（budget.time_limit_ms 必須。双方の1手に同じ時間を与える）],
//   戻り値: [comparison: 両者の指標（baseline 側が素材αβ）],
//   副作用: [なし],
//   エラー: [std::invalid_argument: 重み・設定が不正、または時間予算が無い],
//   補足: [時間で止まる分、勝敗とノード数は実行ごとに変わりうる。再現性を見るときは同一ノード比較を使う]
// }
BaselineComparison compare_with_alpha_beta_equal_time(const std::vector<double>& trained,
                                                      const ComparisonConfig& config) {
    if (!config.budget.time_limit_ms.has_value()) {
        throw std::invalid_argument("pure_cma_es equal-time comparison requires budget.time_limit_ms");
    }
    PureCmaEsEngine trained_engine(trained);
    const std::unique_ptr<shogi::Engine> opponent = make_fixed_opponent();
    return compare_engines(trained_engine, *opponent, config);
}

// {
//   責務: [serialize_training_record: 学習記録を保存用テキストにする],
//   処理: ["ヘッダ行を書く" "key=value の行を固定の順に書く"],
//   引数: [record: 学習記録],
//   戻り値: [text: 本文],
//   副作用: [なし],
//   エラー: [なし]
// }
std::string serialize_training_record(const TrainingRecord& record) {
    std::ostringstream out;
    out << "kadoka.pure_cma_es.record.v1\n";
    out << "feature_schema=" << record.feature_schema << '\n';
    out << "feature_names=";
    for (std::size_t i = 0; i < record.feature_names.size(); ++i) {
        out << (i == 0 ? "" : ",") << record.feature_names[i];
    }
    out << '\n';
    out << "engine_config_version=" << record.engine_config_version << '\n';
    out << "checkpoint_version=" << record.checkpoint_version << '\n';
    out << "seed=" << record.seed << '\n';
    out << "generations=" << record.generations << '\n';
    out << "lambda=" << record.lambda << '\n';
    char sigma[64];
    std::snprintf(sigma, sizeof(sigma), "%.17g", record.sigma0);
    out << "sigma0=" << sigma << '\n';
    out << "pairs_per_candidate=" << record.pairs_per_candidate << '\n';
    out << "opening_plies=" << record.opening_plies << '\n';
    out << "budget.depth=" << record.budget.depth << '\n';
    out << "budget.node_limit=" << record.budget.node_limit << '\n';
    out << "budget.time_limit_ms=" << time_text(record.budget) << '\n';
    out << "budget.max_plies=" << record.budget.max_plies << '\n';
    out << "weights=" << weights_text(record.weights) << '\n';
    return out.str();
}

// {
//   責務: [make_trained_participant: 学習後の探索器を Registry へ登録する競技個体にする],
//   処理: [
//     "記録の schema・重みの個数を検証する",
//     "探索設定・学習記録・時間設定のhashを作る",
//     "family pure_cma_es・種別 experimental・層 full の個体を作り、IDを生成する"
//   ],
//   引数: [record: 学習記録],
//   戻り値: [participant: 競技個体],
//   副作用: [なし],
//   エラー: [std::invalid_argument: schema または重みの個数が不正]
// }
best::Participant make_trained_participant(const TrainingRecord& record) {
    if (record.feature_schema != kFeatureSchemaId || record.weights.size() != kFeatureCount) {
        throw std::invalid_argument("pure_cma_es training record does not match the feature schema");
    }
    best::Participant participant;
    participant.kind = best::ParticipantKind::experimental;
    participant.family = std::string(kPureCmaEsRegistryId);
    participant.layer = best::LayerType::full;
    participant.model_id = "pure_cma_es.trained";
    participant.model_version = "f1-c" + std::to_string(record.engine_config_version) + "-w" +
                                short_hash({{"weights", weights_text(record.weights)}});
    std::map<std::string, std::string> search = budget_config(record.budget);
    search["feature_schema"] = record.feature_schema;
    search["engine_config_version"] = std::to_string(record.engine_config_version);
    search["weights"] = weights_text(record.weights);
    participant.search_config_hash = best::compute_config_hash(search);
    participant.orchestrator_config_hash =
        best::compute_config_hash({{"mode", "headless_match"}, {"training_record", serialize_training_record(record)}});
    participant.time_control_config_hash = best::compute_config_hash(
        {{"time_limit_ms", time_text(record.budget)}, {"max_plies", std::to_string(record.budget.max_plies)}});
    participant.id = best::participant_id(participant);
    return participant;
}

// {
//   責務: [make_reference_participant: 基準重みの探索器を競技個体にする],
//   処理: [1: 基準重みと予算から設定hashを作り、IDを生成する],
//   引数: [budget: 予算],
//   戻り値: [participant: 競技個体],
//   副作用: [なし],
//   エラー: [なし]
// }
best::Participant make_reference_participant(const MatchBudget& budget) {
    const std::string weights = weights_text(reference_weights());
    best::Participant participant;
    participant.kind = best::ParticipantKind::experimental;
    participant.family = std::string(kPureCmaEsRegistryId);
    participant.layer = best::LayerType::full;
    participant.model_id = "pure_cma_es.reference";
    participant.model_version =
        "f1-c" + std::to_string(kEngineConfigVersion) + "-w" + short_hash({{"weights", weights}});
    std::map<std::string, std::string> search = budget_config(budget);
    search["feature_schema"] = std::string(kFeatureSchemaId);
    search["engine_config_version"] = std::to_string(kEngineConfigVersion);
    search["weights"] = weights;
    participant.search_config_hash = best::compute_config_hash(search);
    participant.orchestrator_config_hash =
        best::compute_config_hash({{"mode", "headless_match"}, {"role", "baseline"}});
    participant.time_control_config_hash = best::compute_config_hash(
        {{"time_limit_ms", time_text(budget)}, {"max_plies", std::to_string(budget.max_plies)}});
    participant.id = best::participant_id(participant);
    return participant;
}

// {
//   責務: [make_fixed_opponent_participant: 固定相手（素材評価αβ）を競技個体にする],
//   処理: [1: 予算から設定hashを作り、種別 classical の個体のIDを生成する],
//   引数: [budget: 予算],
//   戻り値: [participant: 競技個体],
//   副作用: [なし],
//   エラー: [なし]
// }
best::Participant make_fixed_opponent_participant(const MatchBudget& budget) {
    best::Participant participant;
    participant.kind = best::ParticipantKind::classical;
    participant.family = "alpha-beta";
    participant.layer = best::LayerType::full;
    participant.model_id = kFixedOpponentModelId;
    participant.model_version = "c1";
    std::map<std::string, std::string> search = budget_config(budget);
    search["evaluator"] = "material";
    participant.search_config_hash = best::compute_config_hash(search);
    participant.orchestrator_config_hash =
        best::compute_config_hash({{"mode", "headless_match"}, {"role", "fixed_opponent"}});
    participant.time_control_config_hash = best::compute_config_hash(
        {{"time_limit_ms", time_text(budget)}, {"max_plies", std::to_string(budget.max_plies)}});
    participant.id = best::participant_id(participant);
    return participant;
}

// {
//   責務: [run_league: 個体を ParticipantRegistry へ登録し、対局計画どおりに対局して対局ログを作る],
//   処理: [
//     "個体数と Engine を検証し、Registry へ登録する",
//     "create_schedule で先後バランス済みの総当たりを作る",
//     "各局を match の seed から作った開始局面で headless 対局する",
//     "Registry とログを保存形式にする"
//   ],
//   引数: [entrants: 個体と Engine] [options: 対局計画の方式とseed] [budget: 共通の予算] [opening_plies: 無作為手数],
//   戻り値: [run: Registry の保存形式と対局ログ],
//   副作用: [Engine の search が呼ばれる],
//   エラー: [std::invalid_argument: 個体が2未満・Engine が空・個体が不正]
// }
LeagueRun run_league(const std::vector<LeagueEntrant>& entrants, const league::SchedulerOptions& options,
                     const MatchBudget& budget, unsigned opening_plies) {
    validate_budget(budget);
    if (entrants.size() < 2) {
        throw std::invalid_argument("pure_cma_es league needs at least two entrants");
    }
    best::ParticipantRegistry registry;
    std::map<std::string, shogi::Engine*> engines;
    for (const LeagueEntrant& entrant : entrants) {
        if (entrant.engine == nullptr) {
            throw std::invalid_argument("pure_cma_es league entrant must have an engine");
        }
        registry.register_participant(entrant.participant);
        engines[entrant.participant.id.value] = entrant.engine;
    }
    const std::vector<league::MatchConfig> schedule = league::create_schedule(registry, options);
    const shogi::runtime::MatchLimits limits = make_match_limits(budget);

    LeagueRun run;
    run.registry_text = best::serialize_registry(registry);
    std::ostringstream log;
    log << "kadoka.pure_cma_es.game_log.v1\n";
    for (const league::MatchConfig& match : schedule) {
        const shogi::Position opening = make_opening(derive_seed(match.seed, kLeagueSeedDomain, 0), opening_plies);
        const shogi::runtime::MatchResult played = shogi::runtime::run_headless_match(
            *engines.at(match.black.value), *engines.at(match.white.value), opening, limits);
        LeagueGameLog entry;
        entry.match_id = match.match_id;
        entry.black_id = match.black.value;
        entry.white_id = match.white.value;
        entry.seed = match.seed;
        entry.result = result_name(played.outcome.result);
        entry.reason = reason_name(played.outcome.reason);
        entry.plies = played.accepted_moves.size();
        entry.black_illegal = played.black_illegal_outputs;
        entry.white_illegal = played.white_illegal_outputs;
        log << entry.match_id << '\t' << entry.black_id << '\t' << entry.white_id << '\t' << entry.seed << '\t'
            << entry.result << '\t' << entry.reason << '\t' << entry.plies << '\t' << entry.black_illegal << '\t'
            << entry.white_illegal << '\n';
        run.games.push_back(std::move(entry));
    }
    run.log_text = log.str();
    return run;
}

} // namespace kadoka::pure_cma_es
