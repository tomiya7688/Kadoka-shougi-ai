#include "kadoka/world_model_planning/world_model_planner.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <set>
#include <stdexcept>
#include <utility>

namespace kadoka::world_model_planning {

namespace {

// {
//   責務: [Abort: 予算切れまたは取消で探索を打ち切ることを、内部で例外として運ぶ],
//   フィールド: [reason: 打ち切りの理由（budget_exhausted または canceled）]
// }
struct Abort {
    StopReason reason;
};

// {
//   責務: [checked_finite: 値が有限であることを確かめて返す],
//   処理: [1: 有限性を判定する] [2: 有限でなければ例外にする],
//   引数: [value: 検査する値],
//   戻り値: [value: 同じ値],
//   エラー: [非有限ならstd::invalid_argument]
// }
double checked_finite(const double value) {
    if (!std::isfinite(value))
        throw std::invalid_argument("world_model_planning: 非有限の報酬または評価");
    return value;
}

// {
//   責務: [mix64: seedと着手から同点決定用の擬似乱数キーを作る（splitmix64）],
//   処理: [1: 入力に定数を足す] [2: 乗算とxorシフトで撹拌する],
//   引数: [x: 入力],
//   戻り値: [key: 撹拌後の値],
//   副作用: [なし],
//   エラー: [なし]
// }
std::uint64_t mix64(std::uint64_t x) {
    x += 0x9e3779b97f4a7c15ULL;
    x = (x ^ (x >> 30U)) * 0xbf58476d1ce4e5b9ULL;
    x = (x ^ (x >> 27U)) * 0x94d049bb133111ebULL;
    return x ^ (x >> 31U);
}

// {
//   責務: [Searcher: 1回の計画で節点を数え、負のミニマックスで想像値を求める],
//   処理: [1: 節点ごとに取消と予算を確かめる] [2: 終局・深さ0・着手なしは評価を返す] [3: 着手ごとに報酬から次の値を引いて最大を取る],
//   フィールド: [model_: 世界モデル] [request_: 計画の入力] [nodes_: 評価した節点数]
// }
class Searcher {
  public:
    // {
    //   責務: [Searcher: 世界モデルと入力を結びつけて作る],
    //   引数: [model: 世界モデル] [request: 計画の入力],
    //   戻り値: [searcher: 作った探索器],
    //   副作用: [なし],
    //   エラー: [なし]
    // }
    Searcher(const PlanningModel& model, const PlanRequest& request) : model_(model), request_(request) {}

    // {
    //   責務: [nodes: 評価した節点数を返す],
    //   戻り値: [nodes: 節点数]
    // }
    [[nodiscard]] std::size_t nodes() const {
        return nodes_;
    }

    // {
    //   責務: [root_search: 根手ごとに深さ depth の想像値を求める],
    //   処理: [1: 根手ごとに遷移を作る] [2: 次状態を depth-1 で評価し、報酬から引く],
    //   引数: [depth: 探索する深さ（1以上）],
    //   戻り値: [scores: 根手ごとの値（根手の順）],
    //   副作用: [節点数を増やす],
    //   エラー: [予算切れ・取消はAbort、非有限や終局判定の不一致はinvalid_argument]
    // }
    std::vector<RootScore> root_search(const std::size_t depth) {
        std::vector<RootScore> scores;
        scores.reserve(request_.root_moves.size());
        for (const int move : request_.root_moves) {
            const Transition transition = checked_transition(request_.root_state, move);
            const double value = transition.reward - value_of(transition.next_state, depth - 1);
            scores.push_back(RootScore{move, value});
        }
        return scores;
    }

  private:
    // {
    //   責務: [enter: 節点を1つ数える前に取消と予算を確かめる],
    //   処理: [1: 取消判定が真なら canceled で打ち切る] [2: 節点数が上限に達していれば budget_exhausted で打ち切る] [3: 節点数を1増やす],
    //   副作用: [節点数を増やす],
    //   エラー: [打ち切りはAbort]
    // }
    void enter() {
        if (request_.is_canceled && request_.is_canceled())
            throw Abort{StopReason::canceled};
        if (nodes_ >= request_.budget.max_nodes)
            throw Abort{StopReason::budget_exhausted};
        ++nodes_;
    }

    // {
    //   責務: [checked_transition: 遷移を作り、報酬と終局判定を検査する],
    //   処理: [1: 遷移を得る] [2: 報酬の有限性を見る] [3: 終局判定がモデルと一致するかを見る],
    //   引数: [state: 状態ID] [move: 着手ID],
    //   戻り値: [transition: 検査済みの遷移],
    //   エラー: [非有限の報酬・終局判定の不一致はstd::invalid_argument]
    // }
    Transition checked_transition(const int state, const int move) const {
        const Transition transition = model_.step(state, move);
        checked_finite(transition.reward);
        if (transition.terminal != model_.is_terminal(transition.next_state))
            throw std::invalid_argument("world_model_planning: 終局判定がモデルと一致しない");
        return transition;
    }

    // {
    //   責務: [value_of: 状態を手番側から見た深さ depth の想像値を負のミニマックスで求める],
    //   処理: [1: 節点を数える] [2: 終局なら終局値を返す] [3: 深さ0・着手なしなら評価を返す] [4: 着手ごとに報酬から次の値を引いて最大を返す],
    //   引数: [state: 状態ID] [depth: 残りの深さ]（0以上）,
    //   戻り値: [value: 手番側から見た値],
    //   副作用: [節点数を増やす],
    //   エラー: [予算切れ・取消はAbort、非有限はinvalid_argument]
    // }
    double value_of(const int state, const std::size_t depth) {
        enter();
        if (model_.is_terminal(state))
            return checked_finite(model_.terminal_value(state));
        if (depth == 0)
            return checked_finite(model_.leaf_value(state));
        const std::vector<int> moves = model_.moves(state);
        if (moves.empty())
            return checked_finite(model_.leaf_value(state));
        double best = -std::numeric_limits<double>::infinity();
        for (const int move : moves) {
            const Transition transition = checked_transition(state, move);
            best = std::max(best, transition.reward - value_of(transition.next_state, depth - 1));
        }
        return best;
    }

    const PlanningModel& model_;
    const PlanRequest& request_;
    std::size_t nodes_ = 0;
};

// {
//   責務: [validate_request: 予算と根手の重複を検査する],
//   処理: [1: 深さと節点数が1以上か見る] [2: 根手の重複を見る],
//   引数: [request: 計画の入力],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [不正ならstd::invalid_argument]
// }
void validate_request(const PlanRequest& request) {
    if (request.budget.max_horizon == 0 || request.budget.max_nodes == 0)
        throw std::invalid_argument("world_model_planning: 予算は1以上が必要");
    const std::set<int> unique(request.root_moves.begin(), request.root_moves.end());
    if (unique.size() != request.root_moves.size())
        throw std::invalid_argument("world_model_planning: 根手が重複している");
}

// {
//   責務: [choose_best: 最善値の根手を選び、同点は seed で決まる順で決める],
//   処理: [1: 最大値を求める] [2: 最大値の根手のうち seed のキーが最小のものを選ぶ] [3: キーも同じなら根手IDの小さい方を選ぶ],
//   引数: [scores: 完了した深さの根手ごとの値（空でないこと）] [seed: 同点決定のseed],
//   戻り値: [best: 選んだ根手と値],
//   副作用: [なし],
//   エラー: [なし]
// }
RootScore choose_best(const std::vector<RootScore>& scores, const std::uint64_t seed) {
    double best_value = -std::numeric_limits<double>::infinity();
    for (const RootScore& score : scores)
        best_value = std::max(best_value, score.value);
    std::optional<RootScore> chosen;
    std::uint64_t chosen_key = 0;
    for (const RootScore& score : scores) {
        if (score.value != best_value)
            continue;
        const std::uint64_t key = mix64(seed ^ static_cast<std::uint64_t>(static_cast<std::uint32_t>(score.move)));
        if (!chosen || key < chosen_key || (key == chosen_key && score.move < chosen->move)) {
            chosen = score;
            chosen_key = key;
        }
    }
    return *chosen;
}

} // namespace

// {
//   責務: [plan: 反復深化の負のミニマックス探索で根手を選ぶ（Orchestrator段階1）],
//   処理: [1: 入力を検証する] [2: 根手が無ければ停止する] [3: 根が終局なら停止する] [4: 深さ1から予算内で反復深化し、打ち切りは直前の完了結果を使う] [5: 最善値の根手を選ぶ],
//   引数: [model: 世界モデル] [request: 計画の入力],
//   戻り値: [result: 選んだ根手・値・停止理由・trace],
//   副作用: [なし],
//   エラー: [不正入力はstd::invalid_argument]
// }
PlanResult plan(const PlanningModel& model, const PlanRequest& request) {
    validate_request(request);
    PlanTrace trace{0, 0, request.seed, request.version, {}};
    if (request.root_moves.empty())
        return PlanResult{std::nullopt, std::nullopt, StopReason::no_candidates, trace};
    if (model.is_terminal(request.root_state))
        return PlanResult{std::nullopt, std::nullopt, StopReason::terminal_root, trace};

    Searcher searcher(model, request);
    StopReason stop = StopReason::completed_horizon;
    std::vector<RootScore> completed;
    for (std::size_t depth = 1; depth <= request.budget.max_horizon; ++depth) {
        try {
            completed = searcher.root_search(depth);
            trace.completed_depth = static_cast<std::uint32_t>(depth);
        } catch (const Abort& abort) {
            stop = abort.reason;
            break;
        }
    }
    trace.nodes = searcher.nodes();
    trace.root_scores = completed;
    if (completed.empty())
        return PlanResult{std::nullopt, std::nullopt, stop, trace};
    const RootScore best = choose_best(completed, request.seed);
    return PlanResult{best.move, best.value, stop, trace};
}

// {
//   責務: [standard_settings: Standard構成の初期設定を返す],
//   処理: [1: unroll長5と節点数4096を設定する],
//   戻り値: [settings: 初期設定],
//   副作用: [なし],
//   エラー: [なし]
// }
PlanningSettings standard_settings() {
    return PlanningSettings{5, 4096};
}

// {
//   責務: [standard_bounds: Standard構成の調整範囲を返す],
//   処理: [1: unroll長を1から8、節点数を256から65536に設定する],
//   戻り値: [bounds: 調整範囲],
//   副作用: [なし],
//   エラー: [なし]
// }
TuningBounds standard_bounds() {
    return TuningBounds{1, 8, 256, 65536};
}

// {
//   責務: [standard_policy: Standard構成の採用条件を返す],
//   処理: [1: 最小対局数200と不感帯0.02を設定する],
//   戻り値: [policy: 採用条件],
//   副作用: [なし],
//   エラー: [なし]
// }
AdoptionPolicy standard_policy() {
    return AdoptionPolicy{200, 0.02};
}

namespace {

// {
//   責務: [validate_bounds: 調整範囲の順序と設定の範囲内を検査する],
//   処理: [1: 範囲の最小と最大の順序を見る] [2: 1以上かを見る] [3: 設定が範囲内かを見る],
//   引数: [current: 現行設定] [bounds: 調整範囲],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [不正ならstd::invalid_argument]
// }
void validate_bounds(const PlanningSettings& current, const TuningBounds& bounds) {
    if (bounds.min_horizon < 1 || bounds.min_horizon > bounds.max_horizon || bounds.min_nodes < 1 ||
        bounds.min_nodes > bounds.max_nodes)
        throw std::invalid_argument("world_model_planning: 調整範囲が不正");
    if (current.max_horizon < bounds.min_horizon || current.max_horizon > bounds.max_horizon ||
        current.max_nodes < bounds.min_nodes || current.max_nodes > bounds.max_nodes)
        throw std::invalid_argument("world_model_planning: 現行設定が範囲外");
}

} // namespace

// {
//   責務: [propose_trial: 現行設定から seed で決まる方向に1段動かした試行設定を作る],
//   処理: [1: 範囲を検証する] [2: seedの下位ビットでunroll長の±1と節点数の×2・÷2を決める] [3: 範囲内に丸める],
//   引数: [current: 現行設定] [bounds: 調整範囲] [seed: 試行の方向を決める乱数seed],
//   戻り値: [trial: 試行設定],
//   副作用: [なし],
//   エラー: [不正な範囲・現行設定はstd::invalid_argument]
// }
PlanningSettings propose_trial(const PlanningSettings& current, const TuningBounds& bounds, const std::uint64_t seed) {
    validate_bounds(current, bounds);
    const std::uint64_t bits = mix64(seed);
    std::size_t horizon = current.max_horizon;
    if ((bits & 1U) != 0) {
        horizon = std::min(horizon + 1, bounds.max_horizon);
    } else {
        horizon = std::max(horizon - 1, bounds.min_horizon);
    }
    std::size_t nodes = current.max_nodes;
    if ((bits & 2U) != 0) {
        nodes = std::min(nodes * 2, bounds.max_nodes);
    } else {
        nodes = std::max(nodes / 2, bounds.min_nodes);
    }
    return PlanningSettings{horizon, nodes};
}

// {
//   責務: [decide_adoption: 試行と現行の勝率差から採用するかを判定する],
//   処理: [1: 不感帯を検査する] [2: 勝率差を検査する] [3: 対局数が最小未満なら保持する] [4: 差が不感帯以内なら保持する] [5: 差が負なら保持する] [6: 正の差なら採用する],
//   引数: [signal: リーグ対局の結果] [policy: 採用条件],
//   戻り値: [decision: 採用の可否と理由],
//   副作用: [なし],
//   エラー: [範囲外・非有限はstd::invalid_argument]
// }
AdoptionDecision decide_adoption(const LeagueSignal& signal, const AdoptionPolicy& policy) {
    if (!std::isfinite(policy.dead_zone) || policy.dead_zone < 0.0 || policy.dead_zone >= 1.0)
        throw std::invalid_argument("world_model_planning: 不感帯は0以上1未満");
    if (!std::isfinite(signal.win_rate_delta) || signal.win_rate_delta < -1.0 || signal.win_rate_delta > 1.0)
        throw std::invalid_argument("world_model_planning: 勝率差は-1以上1以下");
    if (signal.games < policy.min_games)
        return AdoptionDecision{false, AdoptionReason::insufficient_games};
    if (std::abs(signal.win_rate_delta) <= policy.dead_zone)
        return AdoptionDecision{false, AdoptionReason::within_dead_zone};
    if (signal.win_rate_delta < 0.0)
        return AdoptionDecision{false, AdoptionReason::regressed};
    return AdoptionDecision{true, AdoptionReason::adopted};
}

// {
//   責務: [update_settings: 判定結果に従って次の設定（採用なら試行、それ以外は現行）を返す],
//   処理: [1: 判定する] [2: 採用なら試行、それ以外は現行を返す],
//   引数: [current: 現行設定] [trial: 試行設定] [signal: リーグ対局の結果] [policy: 採用条件],
//   戻り値: [next: 次の設定],
//   副作用: [なし],
//   エラー: [decide_adoptionと同じ]
// }
PlanningSettings update_settings(const PlanningSettings& current, const PlanningSettings& trial,
                                 const LeagueSignal& signal, const AdoptionPolicy& policy) {
    const AdoptionDecision decision = decide_adoption(signal, policy);
    return decision.adopt ? trial : current;
}

} // namespace kadoka::world_model_planning
