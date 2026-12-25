#include "kadoka/exp3/exp3_engine.hpp"

#include "kadoka/exp3/exp3_rollout.hpp"
#include "kadoka/movegen.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

namespace kadoka::shogi::exp3 {

namespace {

// 平均報酬 0.5 を評価値 0 として扱うための基準値
constexpr double kNeutralMean = 0.5;

/*
{
  "責務": { "elapsed_over": "開始から時間上限を超えたかを判定する" },
  "引数": {
    "start": "探索を始めた時刻",
    "limit": "時間上限。空なら上限なし"
  },
  "戻り値": { "over": "上限があり、経過が上限以上なら true" }
}
*/
bool elapsed_over(std::chrono::steady_clock::time_point start, const std::optional<std::chrono::milliseconds>& limit) {
    if (!limit) {
        return false;
    }
    return std::chrono::steady_clock::now() - start >= *limit;
}

/*
{
  "責務": { "validate_config": "設定の値が仕様の範囲にあるかを確かめる" },
  "引数": { "config": "確かめる設定" },
  "エラー": { "std::invalid_argument": "γ が (0,1] の外・非有限のとき" }
}
*/
void validate_config(const Exp3EngineConfig& config) {
    if (!std::isfinite(config.gamma) || config.gamma <= 0.0 || config.gamma > 1.0) {
        throw std::invalid_argument("exp3 gamma must be finite and within (0,1]");
    }
}

} // namespace

/*
{
  "責務": { "Exp3Engine": "設定を受けて Engine を作る" },
  "引数": { "config": "予算・乱数・混合率の設定" },
  "エラー": { "std::invalid_argument": "γ が (0,1] の外・非有限のとき" }
}
*/
Exp3Engine::Exp3Engine(Exp3EngineConfig config) : config_(config) {
    validate_config(config_);
}

/*
{
  "責務": { "name": "Registry ID と同じ個体名を返す" },
  "戻り値": { "name": "pure_exp3" }
}
*/
std::string Exp3Engine::name() const {
    return "pure_exp3";
}

/*
{
  "責務": { "search": "履歴なしの探索。局面だけを履歴とみなして探索本体へ渡す" },
  "引数": {
    "position": "探索対象の局面",
    "limits": "探索の上限"
  },
  "戻り値": { "result": "探索結果。info に停止理由を書く" }
}
*/
SearchResult Exp3Engine::search(const Position& position, const SearchLimits& limits) {
    const Position single[1] = {position};
    return search_with_history(position, limits, std::span<const Position>(single, 1));
}

/*
{
  "責務": { "history_aware": "履歴つき探索を実装しているため true を返す" },
  "戻り値": { "aware": "true" }
}
*/
bool Exp3Engine::history_aware() const {
    return true;
}

/*
{
  "責務": { "search": "履歴つきの探索要求を処理し、rollout の千日手判定へ実対局の履歴を渡す" },
  "処理": [
    "履歴が空、または末尾が探索対象と一致しなければ std::invalid_argument を投げる",
    "探索本体へ履歴を渡す"
  ],
  "引数": { "request": "局面・上限・履歴をまとめた要求" },
  "戻り値": { "result": "探索結果" },
  "エラー": { "std::invalid_argument": "履歴が空、または末尾が探索対象と一致しない" }
}
*/
SearchResult Exp3Engine::search(const SearchRequest& request) {
    if (request.history.positions.empty() ||
        !detail::same_position(request.history.positions.back(), request.position)) {
        throw std::invalid_argument("search request history must end at the searched position");
    }
    return search_with_history(request.position, request.limits, request.history.positions);
}

/*
{
  "責務": { "request_cancel": "実行中または次の探索へ中断を要求する" },
  "副作用": { "cancel_": "true になる。clear_cancel を呼ぶまで探索は打ち切られる" }
}
*/
void Exp3Engine::request_cancel() noexcept {
    cancel_.store(true, std::memory_order_relaxed);
}

/*
{
  "責務": { "clear_cancel": "中断要求を取り消す" },
  "副作用": { "cancel_": "false になる" }
}
*/
void Exp3Engine::clear_cancel() noexcept {
    cancel_.store(false, std::memory_order_relaxed);
}

/*
{
  "責務": { "cancel_requested": "中断要求が立っているかを返す" },
  "戻り値": { "requested": "旗が立っていれば true" }
}
*/
bool Exp3Engine::cancel_requested() const noexcept {
    return cancel_.load(std::memory_order_relaxed);
}

/*
{
  "責務": { "search_with_history": "EXP3 で候補手を評価し、平均報酬が最大の合法手を返す探索本体" },
  "処理": [
    "根の終端判定が終端なら指さずに返す",
    "合法手を列挙し、先頭を fallback として確保する",
    "試行ごとに中断・時間上限を確かめ、候補を選び、履歴つき rollout の報酬で更新する",
    "rollout の各手の前にも中断・時間上限を確かめ、打ち切られた試行は更新に使わない",
    "試行済みの候補のうち平均報酬が最大の手を返す"
  ],
  "引数": {
    "position": "探索対象の局面",
    "limits": "探索の上限。depth_limit は使わない",
    "history": "実対局の局面履歴。末尾は position と一致する"
  },
  "戻り値": { "result": "探索結果。info に停止理由と最大混合確率を書く" },
  "補足": [
    "時間上限で試行が 1 つも終わらなければ、確保した先頭の合法手を返す（#489）",
    "同じ seed と node_limit なら試行列が同じになり、結果も同じになる"
  ]
}
*/
SearchResult Exp3Engine::search_with_history(const Position& position, const SearchLimits& limits,
                                             std::span<const Position> history) {
    SearchResult result;
    const auto started = std::chrono::steady_clock::now();

    // 根が終端なら指す手が無いため、理由だけ返す
    const TerminalPositionResult root_terminal = adjudicate_terminal_position(position);
    if (root_terminal.status != TerminalPositionStatus::Ongoing) {
        result.info = "pure_exp3 stop=terminal";
        return result;
    }

    // 合法手は Core の列挙だけを使い、先頭を fallback として最初に確保する
    const std::vector<Move> moves = generate_legal_moves(position);
    if (moves.empty()) {
        result.info = "pure_exp3 stop=no_legal_moves";
        return result;
    }
    result.best_move = moves.front();
    result.depth = 1;

    // node_limit が無ければ既定の rollout 数を上限にし、探索を必ず終わらせる
    const std::uint64_t node_budget = limits.node_limit.value_or(config_.default_node_limit);
    const Color root = position.side_to_move();
    Exp3Selector selector(moves.size(), config_.seed, config_.gamma);

    // 打ち切り判定は中断旗と時間上限の両方を見る。rollout の各手の前にも使う
    const RolloutStop should_stop = [this, started, &limits] {
        return cancel_requested() || elapsed_over(started, limits.time_limit);
    };

    std::uint64_t trials = 0;
    std::string stop = "node_limit";
    while (trials < node_budget) {
        if (cancel_requested()) {
            stop = "cancel";
            break;
        }
        if (elapsed_over(started, limits.time_limit)) {
            stop = "time_limit";
            break;
        }
        const std::size_t arm = selector.select_arm();
        std::vector<Position> rollout_history(history.begin(), history.end());
        rollout_history.reserve(history.size() + config_.max_rollout_plies + 1);
        rollout_history.push_back(position.after_move(moves[arm]));
        const std::optional<double> reward =
            run_uniform_rollout(rollout_history, root, selector.rng(), config_.max_rollout_plies, should_stop);
        if (!reward) {
            // 打ち切られた試行は結果を捨てる。停止理由は中断旗の有無で決める
            stop = cancel_requested() ? "cancel" : "time_limit";
            break;
        }
        selector.update(arm, *reward);
        ++trials;
    }

    // 試行済みの候補のうち平均報酬が最大の手を選ぶ。試行が無ければ fallback のまま
    const std::optional<std::size_t> best = selector.best_mean_arm();
    if (best) {
        const double mean = selector.mean_reward(*best);
        result.best_move = moves[*best];
        result.score_cp = static_cast<std::int32_t>(
            std::lround((mean - kNeutralMean) * 2.0 * static_cast<double>(config_.score_scale_cp)));
    }
    const std::vector<double> probs = selector.probabilities();
    const double top_prob = *std::max_element(probs.begin(), probs.end());
    result.nodes = trials;
    result.info =
        "pure_exp3 stop=" + stop + " trials=" + std::to_string(trials) + " top_prob=" + std::to_string(top_prob);
    return result;
}

} // namespace kadoka::shogi::exp3
