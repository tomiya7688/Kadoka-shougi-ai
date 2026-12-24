#include "kadoka/latent_jepa/jepa_root_choice.hpp"

#include <cmath>
#include <stdexcept>

namespace kadoka::latent_jepa {

/* {
  "責務": {"choose_root_move": "完了した評価の平均が最大の根手を返す。評価が1つも完了しなければ合法手の先頭を返す（合法fallback）"},
  "処理": ["入力を検査する", "完了件数 1 以上の手のうち平均が最大のものを、同点は先頭側を優先して選ぶ", "無ければ 0 を返す"],
  "引数": {"tallies": "合法手の列に対応する根手ごとの集計"},
  "戻り値": {"index": "選んだ根手の添字"},
  "副作用": {"なし": "純粋関数"},
  "エラー": {"invalid_argument": "tallies が空、または reward_sum が有限でない"}
} */
std::size_t choose_root_move(const std::vector<RootMoveTally>& tallies) {
    // 合法手が無い状態は呼び出し側の誤りとして扱う
    if (tallies.empty()) {
        throw std::invalid_argument("choose_root_move: 根手の集計が空です");
    }
    for (const RootMoveTally& tally : tallies) {
        if (!std::isfinite(tally.reward_sum)) {
            throw std::invalid_argument("choose_root_move: reward_sum が有限ではありません");
        }
    }
    bool found = false;
    std::size_t best = 0;
    double best_mean = 0.0;
    for (std::size_t i = 0; i < tallies.size(); ++i) {
        const RootMoveTally& tally = tallies[i];
        if (tally.completed == 0) {
            continue;
        }
        // 同点は先に見つけた（添字の小さい）手を残すため、厳密な大小で更新する
        const double mean = tally.reward_sum / static_cast<double>(tally.completed);
        if (!found || mean > best_mean) {
            found = true;
            best = i;
            best_mean = mean;
        }
    }
    // 完了した評価が1つも無ければ合法手の先頭（添字 0）を返す
    return found ? best : 0;
}

/* {
  "責務": {"decide_stop": "ノード数・時間・取消の状態から、探索を止めるべきかと理由を判定する"},
  "処理": ["node_budget の検査", "取消、ノード数、時間の順に判定する", "いずれも満たさなければ none"],
  "引数": {
    "nodes_done": "これまでに展開したノード数",
    "node_budget": "ノード数の上限（1 以上）",
    "elapsed_ms": "経過時間（ミリ秒）",
    "time_limit_ms": "時間の上限。nullopt なら時間では止めない",
    "cancel_requested": "取消が要求されているか"
  },
  "戻り値": {"reason": "止める理由"},
  "副作用": {"なし": "純粋関数"},
  "エラー": {"invalid_argument": "node_budget が 0"}
} */
StopReason decide_stop(std::uint64_t nodes_done, std::uint64_t node_budget, std::uint64_t elapsed_ms,
                       std::optional<std::uint64_t> time_limit_ms, bool cancel_requested) {
    if (node_budget == 0) {
        throw std::invalid_argument("decide_stop: node_budget は 1 以上である必要があります");
    }
    // 取消は他の条件より優先する
    if (cancel_requested) {
        return StopReason::cancel;
    }
    if (nodes_done >= node_budget) {
        return StopReason::node_budget;
    }
    if (time_limit_ms.has_value() && elapsed_ms >= *time_limit_ms) {
        return StopReason::time_limit;
    }
    return StopReason::none;
}

} // namespace kadoka::latent_jepa
