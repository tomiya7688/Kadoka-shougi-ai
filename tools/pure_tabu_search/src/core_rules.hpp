#pragma once

// {
//   責務: [根手tabuと戦略tabuが共通で使う、Coreの終局判定と探索予算をまとめる],
//   依存: [kadoka_shogi_core] [kadoka_shogi_alpha_beta]
// }

#include "kadoka/alpha_beta/alpha_beta_search.hpp"
#include "kadoka/engine.hpp"
#include "kadoka/repetition.hpp"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <optional>
#include <span>
#include <stdexcept>

namespace kadoka::tabu::detail {

// 時間上限の最大（時刻の加算の桁あふれを防ぐ）
inline constexpr std::chrono::milliseconds kMaxTimeLimit{std::chrono::hours(24)};

// {
//   責務: [SearchBudget: 1回の探索のノード数と時間の上限を保持する],
//   フィールド: [node_limit: ノード上限] [nodes: 使ったノード数] [deadline: 期限（空なら無し）] [out_of_nodes: ノード切れ] [out_of_time: 時間切れ]
// }
struct SearchBudget {
    std::uint64_t node_limit = 0;
    std::uint64_t nodes = 0;
    std::optional<std::chrono::steady_clock::time_point> deadline{};
    bool out_of_nodes = false;
    bool out_of_time = false;

    // {
    //   責務: [timed_out: 期限を過ぎたかを調べて記録する],
    //   戻り値: [過ぎていればtrue],
    //   処理: [1: 時刻を毎回確認する]
    // }
    bool timed_out() {
        if (!out_of_time && deadline && std::chrono::steady_clock::now() >= *deadline) {
            out_of_time = true;
        }
        return out_of_time;
    }

    // {
    //   責務: [take: ノードを1つ使う],
    //   戻り値: [使えればtrue。上限か期限ならfalse],
    //   処理: [1: 期限と上限を確認する] [2: 数える]
    // }
    bool take() {
        if (timed_out()) {
            return false;
        }
        if (nodes >= node_limit) {
            out_of_nodes = true;
            return false;
        }
        ++nodes;
        return true;
    }

    // {
    //   責務: [exhausted: どちらかの上限に達したかを返す],
    //   戻り値: [達していればtrue]
    // }
    [[nodiscard]] bool exhausted() const {
        return out_of_nodes || out_of_time;
    }
};

// {
//   責務: [make_budget: 探索の制限から予算を作る],
//   引数: [limits: 制限] [default_nodes: node_limit が無い時の上限],
//   戻り値: [予算],
//   処理: [1: ノード上限を決める] [2: 時間上限は0以上24時間以下に丸めて期限にする]
// }
inline SearchBudget make_budget(const shogi::SearchLimits& limits, std::uint64_t default_nodes) {
    SearchBudget budget;
    budget.node_limit = limits.node_limit.value_or(default_nodes);
    if (limits.time_limit) {
        budget.deadline = std::chrono::steady_clock::now() +
                          std::clamp(*limits.time_limit, std::chrono::milliseconds::zero(), kMaxTimeLimit);
    }
    return budget;
}

// {
//   責務: [check_history: 履歴が空でなく末尾が探索局面と一致することを確かめる],
//   引数: [request: 探索要求],
//   戻り値: [なし],
//   エラー: [条件を満たさなければinvalid_argument]
// }
inline void check_history(const shogi::SearchRequest& request) {
    const auto history = request.history.positions;
    if (history.empty() || !shogi::detail::same_position(history.back(), request.position)) {
        throw std::invalid_argument("search request history must end at the searched position");
    }
}

// {
//   責務: [repetition_value: 経路末尾の千日手判定を、末尾の手番側の評価値にする],
//   引数: [path: 初期局面から末尾までの局面列] [ply: 探索の根からの手数],
//   戻り値: [千日手なら評価値（引分0、連続王手をした側の負け）。それ以外は空],
//   処理: [1: Core の adjudicate_repetition を呼ぶ] [2: 手番側の視点へ変換する]
// }
inline std::optional<int> repetition_value(std::span<const shogi::Position> path, int ply) {
    const auto status = shogi::adjudicate_repetition(path).status;
    if (status == shogi::RepetitionStatus::None) {
        return std::nullopt;
    }
    if (status == shogi::RepetitionStatus::Draw) {
        return 0;
    }
    const shogi::Color loser =
        status == shogi::RepetitionStatus::BlackLosesPerpetualCheck ? shogi::Color::Black : shogi::Color::White;
    const int mate = alpha_beta::kMateScore - ply;
    return path.back().side_to_move() == loser ? -mate : mate;
}

} // namespace kadoka::tabu::detail
