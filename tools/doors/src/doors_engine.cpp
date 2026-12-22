#include "kadoka/doors/doors_engine.hpp"

#include "kadoka/movegen.hpp"
#include "kadoka/terminal.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <numeric>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace kadoka::shogi::doors {

namespace {

/*
{
  "責務": { "softmax_over_legal": "合法手の方策 logit から、合法手だけの事前確率（和が 1）を作る" },
  "処理": [
    "各 logit から最大値を引いてから exp を取り、溢れを防ぐ",
    "合計で割って正規化する"
  ],
  "引数": { "logits": "合法手の順に並んだ方策 logit" },
  "戻り値": { "priors": "合法手ごとの事前確率" }
}
*/
std::vector<double> softmax_over_legal(const std::vector<float>& logits) {
    const float max_logit = *std::max_element(logits.begin(), logits.end());
    std::vector<double> priors(logits.size(), 0.0);
    double total = 0.0;
    for (std::size_t i = 0; i < logits.size(); ++i) {
        priors[i] = std::exp(static_cast<double>(logits[i] - max_logit));
        total += priors[i];
    }
    for (double& p : priors) {
        p /= total;
    }
    return priors;
}

/*
{
  "責務": { "clamp_cp": "価値 [-1,1] を cp に写し、倍率の範囲に丸める" },
  "引数": { "value": "価値 [-1,1]", "scale_cp": "倍率（正の値）" },
  "戻り値": { "cp": "丸めた cp" }
}
*/
std::int32_t clamp_cp(double value, std::int32_t scale_cp) {
    const double cp = std::round(value * static_cast<double>(scale_cp));
    const double limit = static_cast<double>(scale_cp);
    return static_cast<std::int32_t>(std::clamp(cp, -limit, limit));
}

} // namespace

/*
{
  "責務": { "make_preset_config": "公式の名前付き preset の設定を返す" },
  "処理": [
    "pure_end_to_end_policy_value_v1 は DirectPolicy、隠れ層 32、seed 1",
    "pure_giant_neural_evaluator_v1 は FixedBudgetSearch、隠れ層 32、予算 32（#320 の本文に具体値が無いため暫定）",
    "それ以外の名前は未知として拒否する"
  ],
  "引数": { "preset": "preset 名" },
  "戻り値": { "config": "preset の設定" },
  "エラー": { "std::invalid_argument": "未知の preset 名" }
}
*/
DoorsConfig make_preset_config(std::string_view preset) {
    DoorsConfig config;
    config.preset_name = std::string(preset);
    if (preset == "pure_end_to_end_policy_value_v1") {
        config.mode = DoorsMode::DirectPolicy;
        return config;
    }
    if (preset == "pure_giant_neural_evaluator_v1") {
        // 予算 32 と隠れ層 32 は #320 の本文に具体値が無いための暫定値
        config.mode = DoorsMode::FixedBudgetSearch;
        config.node_budget = 32;
        return config;
    }
    throw std::invalid_argument("unknown doors preset: " + std::string(preset));
}

/*
{
  "責務": { "build_network": "設定から網を作る。重みファイルがあればそれを読み、無ければ seed で初期化する" },
  "処理": [
    "weights_path が空なら DoorsNetwork::seeded(hidden_sizes, seed) を使う",
    "空でなければ DoorsNetwork::load(weights_path) を使う"
  ],
  "引数": { "config": "Doors の設定" },
  "戻り値": { "network": "作った網" },
  "エラー": { "std::invalid_argument": "hidden_sizes が不正", "std::runtime_error": "重みファイルが読めない・形状が違う" }
}
*/
DoorsNetwork build_network(const DoorsConfig& config) {
    if (config.weights_path.empty()) {
        return DoorsNetwork::seeded(config.hidden_sizes, config.seed);
    }
    return DoorsNetwork::load(config.weights_path);
}

/*
{
  "責務": { "DoorsEngine": "設定を受けて網を作り、Engine を用意する" },
  "引数": { "config": "Doors の設定" },
  "副作用": { "network_": "設定に従って作られる" },
  "エラー": { "std::invalid_argument": "node_budget が 0" }
}
*/
DoorsEngine::DoorsEngine(DoorsConfig config) : config_(std::move(config)), network_(build_network(config_)) {
    if (config_.node_budget == 0U) {
        throw std::invalid_argument("doors node_budget must be positive");
    }
    if (config_.score_scale_cp < 1) {
        throw std::invalid_argument("doors score_scale_cp must be positive");
    }
}

/*
{
  "責務": { "name": "個体の識別子（preset 名）を返す" },
  "戻り値": { "name": "preset 名" }
}
*/
std::string DoorsEngine::name() const {
    return config_.preset_name;
}

/*
{
  "責務": { "search": "局面から 1 手を選ぶ。方式は設定に従う" },
  "処理": [
    "合法手が無ければ、指さずに終える（info に no_legal_moves）",
    "網の順伝播で方策と価値を求め、合法手の事前確率を作る",
    "DirectPolicy は先頭の手を返す",
    "FixedBudgetSearch は予算（limits.node_limit、無ければ node_budget）と時間上限の内で子局面を評価する"
  ],
  "引数": {
    "position": "探索対象の局面",
    "limits": "node_limit は評価数の上限、time_limit は時間上限（最低 1 手は評価する）。depth_limit は使わない"
  },
  "戻り値": { "result": "選んだ手、スコア（cp）、評価数、深さ、info" },
  "副作用": { "なし": "局面と網の状態は変更しない" },
  "エラー": { "std::invalid_argument": "node_limit が 0" }
}
*/
SearchResult DoorsEngine::search(const Position& position, const SearchLimits& limits) {
    const auto started = std::chrono::steady_clock::now();
    SearchResult result;
    const std::vector<Move> legal = generate_legal_moves(position);
    if (legal.empty()) {
        result.info = "doors stop=no_legal_moves";
        return result;
    }
    const std::uint64_t budget = limits.node_limit.value_or(config_.node_budget);
    if (budget == 0U) {
        throw std::invalid_argument("doors node_limit must be positive");
    }

    const Color root = position.side_to_move();
    const NetworkOutput root_output = network_.forward(encode_position(position));
    std::vector<float> logits;
    logits.reserve(legal.size());
    for (const Move& move : legal) {
        logits.push_back(root_output.policy_logits[move_index(move)]);
    }
    const std::vector<double> priors = softmax_over_legal(logits);
    // 事前確率の高い順に並べる。同点は合法手の列挙順を保つ
    std::vector<std::size_t> order(legal.size());
    std::iota(order.begin(), order.end(), std::size_t{0});
    std::stable_sort(order.begin(), order.end(),
                     [&priors](std::size_t lhs, std::size_t rhs) { return priors[lhs] > priors[rhs]; });

    std::size_t best = order.front();
    double best_value = static_cast<double>(root_output.value);
    std::uint64_t evaluated = 0;
    if (config_.mode == DoorsMode::FixedBudgetSearch) {
        best_value = -std::numeric_limits<double>::infinity();
        for (std::size_t k = 0; k < order.size() && evaluated < budget; ++k) {
            // 最低 1 手は評価し、その後は時間上限を確かめる
            if (evaluated > 0U && limits.time_limit &&
                std::chrono::steady_clock::now() - started >= *limits.time_limit) {
                break;
            }
            const std::size_t candidate = order[k];
            const Position child = position.after_move(legal[candidate]);
            const TerminalPositionResult terminal = adjudicate_terminal_position(child);
            double root_reward = 0.0;
            if (terminal.status != TerminalPositionStatus::Ongoing) {
                // 終局は Core の判定を使う。子局面で詰まされた側（相手）が負け
                if (terminal.winner.has_value()) {
                    root_reward = (*terminal.winner == root) ? 1.0 : -1.0;
                }
            } else {
                // 子局面の価値は子の手番側の視点なので、根の視点では符号を反転する
                root_reward = -static_cast<double>(network_.forward(encode_position(child)).value);
            }
            if (root_reward > best_value) {
                best_value = root_reward;
                best = candidate;
            }
            ++evaluated;
        }
    }

    result.best_move = legal[best];
    result.score_cp = clamp_cp(best_value, config_.score_scale_cp);
    result.nodes = evaluated;
    result.depth = config_.mode == DoorsMode::FixedBudgetSearch ? 1U : 0U;
    result.info = std::string("doors mode=") +
                  (config_.mode == DoorsMode::FixedBudgetSearch ? "fixed_budget_search" : "direct_policy") +
                  " preset=" + config_.preset_name + " nodes=" + std::to_string(evaluated) +
                  " params=" + std::to_string(network_.parameter_count()) +
                  " flops=" + std::to_string(network_.flops_per_forward());
    return result;
}

/*
{
  "責務": { "config": "設定を読み取り専用で返す（報告と試験に使う）" },
  "戻り値": { "config": "Doors の設定" }
}
*/
const DoorsConfig& DoorsEngine::config() const noexcept {
    return config_;
}

/*
{
  "責務": { "network": "網を読み取り専用で返す（計測に使う）" },
  "戻り値": { "network": "Policy / Value 網" }
}
*/
const DoorsNetwork& DoorsEngine::network() const noexcept {
    return network_;
}

} // namespace kadoka::shogi::doors
