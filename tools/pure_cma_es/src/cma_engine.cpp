#include "kadoka/pure_cma_es/cma_engine.hpp"

#include "kadoka/movegen.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace kadoka::pure_cma_es {
namespace {

// {
//   責務: [to_search_options: Engine の上限を αβ 探索の設定に写す],
//   処理: [
//     "深さ・ノード数は指定があれば使い、なければ既定値にする",
//     "時間は指定があればミリ秒にして使い、なければ時間制限なしにする"
//   ],
//   引数: [limits: Engine の上限],
//   戻り値: [options: αβ探索の設定],
//   副作用: [なし],
//   エラー: [なし（値の検証は αβ 探索が行う）]
// }
alpha_beta::SearchOptions to_search_options(const shogi::SearchLimits& limits) {
    alpha_beta::SearchOptions options;
    options.max_depth = limits.depth_limit.has_value()
                            ? static_cast<int>(std::min<unsigned>(*limits.depth_limit, 1000u))
                            : static_cast<int>(kDefaultDepth);
    options.node_limit = limits.node_limit.has_value()
                             ? static_cast<std::int64_t>(std::min<std::uint64_t>(*limits.node_limit, 1ULL << 62))
                             : kDefaultNodeLimit;
    if (limits.time_limit.has_value()) {
        options.time_limit_ms = limits.time_limit->count();
    }
    return options;
}

// {
//   責務: [SearchCancelled: 探索の中断要求を評価関数から探索の外へ伝える内部の例外],
//   処理: [評価関数が中断旗を見つけたときに投げ、PureCmaEsEngine::search だけが捕まえる],
//   フィールド: [なし]
// }
struct SearchCancelled {};

// {
//   責務: [SearchTimeUp: 時間上限に達したことを評価関数から探索の外へ伝える内部の例外],
//   処理: [評価関数が期限を過ぎた時刻を見つけたときに投げ、PureCmaEsEngine::search だけが捕まえる],
//   フィールド: [なし],
//   補足: [alpha_beta 探索の時刻確認は一定ノードごとのため、評価ごとの確認で超過を小さく保つ]
// }
struct SearchTimeUp {};

// {
//   責務: [CancelAwareEvaluator: 評価の前に中断旗と期限を確認し、超えていれば探索を中断する評価関数],
//   処理: [
//     "評価の前に中断旗を読む。立っていれば SearchCancelled を投げる",
//     "期限があれば現在時刻と比べる。過ぎていれば SearchTimeUp を投げる",
//     "内側の評価関数に委ねる"
//   ],
//   フィールド: [
//     "inner_: 内側の評価関数（参照）",
//     "cancel_: 中断旗（参照）",
//     "deadline_: 時間上限の期限（空なら時間制限なし）"
//   ],
//   補足: [αβ探索本体を変えずに中断口を作るための包み。探索は評価関数の中身を知らない]
// }
class CancelAwareEvaluator final : public alpha_beta::Evaluator {
  public:
    // {
    //   責務: [CancelAwareEvaluator: 内側の評価関数・中断旗・期限を受け取る],
    //   引数: [
    //     "inner: 内側の評価関数（寿命は呼び出し側が保証する）",
    //     "cancel: 中断旗（同上）",
    //     "deadline: 時間上限の期限（空なら時間制限なし）"
    //   ],
    //   戻り値: [evaluator: 包んだ評価関数]
    // }
    CancelAwareEvaluator(const alpha_beta::Evaluator& inner, const std::atomic<bool>& cancel,
                         std::optional<std::chrono::steady_clock::time_point> deadline)
        : inner_(inner), cancel_(cancel), deadline_(deadline) {}

    // {
    //   責務: [evaluate: 中断旗と期限を確認してから評価する],
    //   処理: [
    //     "旗が立っていれば SearchCancelled を投げる",
    //     "期限を過ぎていれば SearchTimeUp を投げる",
    //     "内側の評価関数を呼ぶ"
    //   ],
    //   引数: [position: 評価する局面],
    //   戻り値: [score: 手番側の視点の評価値],
    //   エラー: [SearchCancelled: 中断要求がある] [SearchTimeUp: 期限を過ぎた]
    // }
    [[nodiscard]] int evaluate(const shogi::Position& position) const override {
        if (cancel_.load(std::memory_order_relaxed)) {
            throw SearchCancelled{};
        }
        if (deadline_.has_value() && std::chrono::steady_clock::now() >= *deadline_) {
            throw SearchTimeUp{};
        }
        return inner_.evaluate(position);
    }

  private:
    const alpha_beta::Evaluator& inner_;
    const std::atomic<bool>& cancel_;
    std::optional<std::chrono::steady_clock::time_point> deadline_;
};

} // namespace

// {
//   責務: [reference_weights: 特徴重みの基準値（暫定preset #486）を返す],
//   処理: ["全要素が1の重みを返す（KingSafetyEvaluator と同じ向き）"],
//   引数: [],
//   戻り値: [weights: kFeatureCount 個の基準重み],
//   副作用: [なし],
//   エラー: [なし]
// }
std::vector<double> reference_weights() {
    return std::vector<double>(kFeatureCount, 1.0);
}

// {
//   責務: [feature_values: 局面の特徴量を手番側の視点で返す],
//   処理: [
//     "MaterialEvaluator で素材差を求める",
//     "KingSafetyEvaluator から素材差を引いて玉安全差を求める"
//   ],
//   引数: [position: 評価する局面（変更しない）],
//   戻り値: [features: 素材差と玉安全差（手番側の視点）],
//   副作用: [なし],
//   エラー: [なし]
// }
std::array<double, kFeatureCount> feature_values(const shogi::Position& position) {
    const alpha_beta::MaterialEvaluator material;
    const alpha_beta::KingSafetyEvaluator king_safety;
    const double material_score = static_cast<double>(material.evaluate(position));
    const double king_safety_score = static_cast<double>(king_safety.evaluate(position));
    return {material_score, king_safety_score - material_score};
}

// {
//   責務: [LinearFeatureEvaluator: 重みを受け取って評価関数を作る],
//   処理: ["重みの個数が kFeatureCount と一致するか確かめる" "各重みが有限か確かめる" "重みを保存する"],
//   引数: [weights: 特徴重み],
//   戻り値: [evaluator: 作った評価関数],
//   副作用: [なし],
//   エラー: [std::invalid_argument: 個数が違う、または重みが有限でない]
// }
LinearFeatureEvaluator::LinearFeatureEvaluator(std::vector<double> weights) : weights_(std::move(weights)) {
    if (weights_.size() != kFeatureCount) {
        throw std::invalid_argument("pure_cma_es weight count must equal the feature count");
    }
    for (const double weight : weights_) {
        if (!std::isfinite(weight)) {
            throw std::invalid_argument("pure_cma_es weights must be finite");
        }
    }
}

// {
//   責務: [evaluate: 局面を手番側の視点の整数評価値にする],
//   処理: [
//     "特徴量を求める",
//     "重みとの内積を求め、四捨五入して整数にする",
//     "±kEvaluationLimit に収めて返す"
//   ],
//   引数: [position: 評価する局面（変更しない）],
//   戻り値: [score: 手番側の視点の評価値],
//   副作用: [なし],
//   エラー: [なし]
// }
int LinearFeatureEvaluator::evaluate(const shogi::Position& position) const {
    const std::array<double, kFeatureCount> features = feature_values(position);
    double total = 0.0;
    for (std::size_t i = 0; i < kFeatureCount; ++i) {
        total += weights_[i] * features[i];
    }
    const double rounded =
        std::clamp(std::round(total), -static_cast<double>(kEvaluationLimit), static_cast<double>(kEvaluationLimit));
    return static_cast<int>(rounded);
}

// {
//   責務: [PureCmaEsEngine: 固定の特徴重みを受け取ってEngineを作る],
//   処理: ["重みを評価関数に渡す（個数・有限性は評価関数が検証する）"],
//   引数: [weights: 特徴重み（kFeatureCount 個）],
//   戻り値: [engine: 作ったEngine],
//   副作用: [なし],
//   エラー: [std::invalid_argument: 重みの個数が違う、または有限でない]
// }
PureCmaEsEngine::PureCmaEsEngine(std::vector<double> weights) : evaluator_(std::move(weights)) {}

// {
//   責務: [name: Engine の表示名を返す],
//   処理: ["Registry ID と同じ名前を返す"],
//   引数: [],
//   戻り値: [name: pure_cma_es],
//   副作用: [なし],
//   エラー: [なし]
// }
std::string PureCmaEsEngine::name() const {
    return std::string(kPureCmaEsRegistryId);
}

// {
//   責務: [search: 上限内で αβ 探索の最善手を返す],
//   処理: [
//     "上限を検証し、合法手の先頭を fallback として確保する",
//     "中断要求が既にあれば fallback で返す",
//     "深さ1から順に αβ 探索を呼び、完了した深さの最善手を採る（ノード・時間は残りを渡して合計で数える）",
//     "中断・ノード・時間・深さのいずれかで止め、停止理由を info に書く",
//     "最善手が無ければ fallback を返す"
//   ],
//   引数: [position: 探索する局面（変更しない）] [limits: 深さ・ノード・時間の上限],
//   戻り値: [result: 最善手・評価値・ノード数・完了した深さ・情報],
//   副作用: [なし],
//   エラー: [std::invalid_argument: 上限が0以下]
// }
shogi::SearchResult PureCmaEsEngine::search(const shogi::Position& position, const shogi::SearchLimits& limits) {
    const alpha_beta::SearchOptions options = to_search_options(limits);
    if (options.max_depth <= 0 || options.node_limit <= 0 || (options.time_limit_ms && *options.time_limit_ms <= 0)) {
        throw std::invalid_argument("pure_cma_es limits must be 1 or more");
    }
    const auto started = std::chrono::steady_clock::now();

    // 探索の前に合法手の先頭を確保し、最善手が無いときの合法な戻り値にする
    const std::vector<shogi::Move> legal = shogi::generate_legal_moves(position);
    const std::optional<shogi::Move> fallback =
        legal.empty() ? std::nullopt : std::optional<shogi::Move>(legal.front());

    shogi::SearchResult result;
    if (fallback.has_value()) {
        result.best_move = *fallback;
    }
    std::string stop = "depth";
    std::uint64_t total_nodes = 0;
    // 時間上限の期限は探索の開始時刻から数える（評価ごとの確認に使う）
    std::optional<std::chrono::steady_clock::time_point> deadline;
    if (options.time_limit_ms.has_value()) {
        deadline = started + std::chrono::milliseconds(*options.time_limit_ms);
    }
    const CancelAwareEvaluator guarded(evaluator_, cancel_, deadline);
    const alpha_beta::AlphaBetaSearch searcher(guarded);

    for (int depth = 1; depth <= options.max_depth; ++depth) {
        // 各反復の前に中断・ノード・時間を確かめる
        if (cancel_.load(std::memory_order_relaxed)) {
            stop = "cancel";
            break;
        }
        const std::int64_t used_nodes = static_cast<std::int64_t>(std::min<std::uint64_t>(total_nodes, 1ULL << 62));
        if (used_nodes >= options.node_limit) {
            stop = "nodes";
            break;
        }
        alpha_beta::SearchOptions step = options;
        step.max_depth = depth;
        step.node_limit = options.node_limit - used_nodes;
        if (options.time_limit_ms.has_value()) {
            const std::int64_t elapsed =
                std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - started)
                    .count();
            if (elapsed >= *options.time_limit_ms) {
                stop = "time";
                break;
            }
            step.time_limit_ms = *options.time_limit_ms - elapsed;
        }
        alpha_beta::SearchResult found;
        try {
            found = searcher.search(position, step);
        } catch (const SearchCancelled&) {
            stop = "cancel";
            break;
        } catch (const SearchTimeUp&) {
            // 評価の途中で期限を過ぎた。この深さの結果は捨て、完了済みの深さの手を返す
            stop = "time";
            break;
        }
        total_nodes += found.nodes;
        if (found.depth_reached < depth || !found.best_move.has_value()) {
            // 合法手が無い、またはこの深さを完了できなかった（ノード・時間の上限）
            if (legal.empty()) {
                stop = "no_legal_moves";
                result.score_cp = found.score;
            } else if (options.time_limit_ms.has_value() &&
                       std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - started)
                               .count() >= *options.time_limit_ms) {
                stop = "time";
            } else {
                stop = "nodes";
            }
            break;
        }
        result.best_move = *found.best_move;
        result.score_cp = found.score;
        result.depth = static_cast<unsigned>(depth);
    }
    result.nodes = total_nodes;
    result.info = std::string(kPureCmaEsRegistryId) + " stop=" + stop;
    return result;
}

// {
//   責務: [request_cancel: 中断要求の旗を立てる],
//   処理: ["旗を true にする（別スレッドから呼んでよい）"],
//   引数: [],
//   戻り値: [],
//   副作用: [cancel_ が true になる],
//   エラー: [なし]
// }
void PureCmaEsEngine::request_cancel() noexcept {
    cancel_.store(true, std::memory_order_relaxed);
}

// {
//   責務: [clear_cancel: 中断要求の旗を下ろす],
//   処理: ["旗を false にする"],
//   引数: [],
//   戻り値: [],
//   副作用: [cancel_ が false になる],
//   エラー: [なし]
// }
void PureCmaEsEngine::clear_cancel() noexcept {
    cancel_.store(false, std::memory_order_relaxed);
}

// {
//   責務: [cancel_requested: 中断要求の旗が立っているかを返す],
//   処理: ["旗を読む"],
//   引数: [],
//   戻り値: [requested: 立っていれば true],
//   副作用: [なし],
//   エラー: [なし]
// }
bool PureCmaEsEngine::cancel_requested() const noexcept {
    return cancel_.load(std::memory_order_relaxed);
}

} // namespace kadoka::pure_cma_es
