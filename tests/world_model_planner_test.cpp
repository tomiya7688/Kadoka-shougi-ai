#include "kadoka/world_model_planning/world_model_planner.hpp"

#include <cmath>
#include <cstdint>
#include <functional>
#include <iostream>
#include <limits>
#include <map>
#include <set>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {

using kadoka::world_model_planning::AdoptionPolicy;
using kadoka::world_model_planning::AdoptionReason;
using kadoka::world_model_planning::decide_adoption;
using kadoka::world_model_planning::LeagueSignal;
using kadoka::world_model_planning::plan;
using kadoka::world_model_planning::PlanningBudget;
using kadoka::world_model_planning::PlanningModel;
using kadoka::world_model_planning::PlanningSettings;
using kadoka::world_model_planning::PlanRequest;
using kadoka::world_model_planning::PlanResult;
using kadoka::world_model_planning::propose_trial;
using kadoka::world_model_planning::StopReason;
using kadoka::world_model_planning::Transition;
using kadoka::world_model_planning::TuningBounds;
using kadoka::world_model_planning::update_settings;

// {
//   責務: [require: Releaseでも回帰条件を評価し、失敗理由を報告する],
//   処理: [1: 条件が偽なら例外を送出する],
//   引数: [condition: 期待条件] [message: 失敗理由],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [期待条件が偽ならruntime_error]
// }
void require(const bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

// {
//   責務: [near: 2つの浮動小数が許容誤差内で等しいかを判定する],
//   処理: [1: 差の絶対値を許容誤差と比べる],
//   引数: [lhs: 比較値] [rhs: 比較値],
//   戻り値: [same: 許容誤差内ならtrue],
//   副作用: [なし],
//   エラー: [なし]
// }
bool near(const double lhs, const double rhs) {
    return std::abs(lhs - rhs) < 1e-12;
}

// {
//   責務: [expect_invalid: 関数が std::invalid_argument を送出することを確かめる],
//   処理: [1: 関数を呼ぶ] [2: invalid_argument が出なければ失敗にする],
//   引数: [action: 呼び出す処理] [message: 失敗理由],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [送出されなければruntime_error]
// }
void expect_invalid(const std::function<void()>& action, const std::string& message) {
    try {
        action();
    } catch (const std::invalid_argument&) {
        return;
    }
    throw std::runtime_error(message);
}

// {
//   責務: [TableModel: 表で与えた状態・着手・評価を持つfixture。段階1の世界モデルの代わり],
//   フィールド: [moves_: 状態の着手] [steps_: (状態,着手)の遷移] [leaves_: 葉の評価] [terminals_: 終局の値（手番側視点）] [nan_reward_: 報酬をNaNにする]
// }
class TableModel final : public PlanningModel {
  public:
    // {
    //   責務: [add_moves: 状態の着手候補を登録する],
    //   引数: [state: 状態ID] [moves: 着手の列],
    //   戻り値: [なし],
    //   副作用: [moves_ を変更する],
    //   エラー: [なし]
    // }
    void add_moves(const int state, const std::vector<int>& moves) {
        moves_[state] = moves;
    }

    // {
    //   責務: [add_step: 遷移を登録する],
    //   引数: [state: 状態ID] [move: 着手ID] [next: 次状態] [reward: 報酬] [terminal: 次が終局か],
    //   戻り値: [なし],
    //   副作用: [steps_ を変更する],
    //   エラー: [なし]
    // }
    void add_step(const int state, const int move, const int next, const double reward, const bool terminal) {
        steps_[{state, move}] = Transition{next, reward, terminal};
    }

    // {
    //   責務: [set_leaf: 葉の評価を登録する],
    //   引数: [state: 状態ID] [value: 手番側から見た評価],
    //   戻り値: [なし],
    //   副作用: [leaves_ を変更する],
    //   エラー: [なし]
    // }
    void set_leaf(const int state, const double value) {
        leaves_[state] = value;
    }

    // {
    //   責務: [set_terminal: 終局状態の値を登録する],
    //   引数: [state: 終局の状態ID] [value: 手番側から見た値],
    //   戻り値: [なし],
    //   副作用: [terminals_ を変更する],
    //   エラー: [なし]
    // }
    void set_terminal(const int state, const double value) {
        terminals_[state] = value;
    }

    // {
    //   責務: [moves: 状態の着手候補を返す（未登録は空）],
    //   引数: [state: 状態ID],
    //   戻り値: [moves: 着手の列],
    //   副作用: [なし],
    //   エラー: [なし]
    // }
    [[nodiscard]] std::vector<int> moves(const int state) const override {
        const auto found = moves_.find(state);
        return found == moves_.end() ? std::vector<int>{} : found->second;
    }

    // {
    //   責務: [step: 登録済みの遷移を返す（未登録は例外）],
    //   引数: [state: 状態ID] [move: 着手ID],
    //   戻り値: [transition: 遷移],
    //   副作用: [なし],
    //   エラー: [未登録ならruntime_error]
    // }
    [[nodiscard]] Transition step(const int state, const int move) const override {
        const auto found = steps_.find({state, move});
        require(found != steps_.end(), "遷移が未登録");
        Transition transition = found->second;
        if (nan_reward_)
            transition.reward = std::numeric_limits<double>::quiet_NaN();
        return transition;
    }

    // {
    //   責務: [is_terminal: 終局として登録された状態かを返す],
    //   引数: [state: 状態ID],
    //   戻り値: [terminal: 終局ならtrue],
    //   副作用: [なし],
    //   エラー: [なし]
    // }
    [[nodiscard]] bool is_terminal(const int state) const override {
        return terminals_.count(state) != 0;
    }

    // {
    //   責務: [terminal_value: 終局の値を返す],
    //   引数: [state: 終局の状態ID],
    //   戻り値: [value: 手番側から見た値],
    //   副作用: [なし],
    //   エラー: [なし]
    // }
    [[nodiscard]] double terminal_value(const int state) const override {
        return terminals_.at(state);
    }

    // {
    //   責務: [leaf_value: 葉の評価を返す（未登録は0）],
    //   引数: [state: 状態ID],
    //   戻り値: [value: 手番側から見た評価],
    //   副作用: [なし],
    //   エラー: [なし]
    // }
    [[nodiscard]] double leaf_value(const int state) const override {
        const auto found = leaves_.find(state);
        return found == leaves_.end() ? 0.0 : found->second;
    }

    // {
    //   責務: [break_reward: 報酬をNaNにして非有限の検査を試す],
    //   処理: [1: フラグを立てる],
    //   引数: [なし],
    //   戻り値: [なし],
    //   副作用: [nan_reward_ を変更する],
    //   エラー: [なし]
    // }
    void break_reward() {
        nan_reward_ = true;
    }

  private:
    std::map<int, std::vector<int>> moves_;
    std::map<std::pair<int, int>, Transition> steps_;
    std::map<int, double> leaves_;
    std::map<int, double> terminals_;
    bool nan_reward_ = false;
};

// {
//   責務: [make_two_ply_model: 根0から2手（自分・相手）先までの固定の木を作る。先後反転の確認に使う],
//   処理: [1: 根0の着手1は相手の局面10へ、着手2は局面11へ進める] [2: 局面10では相手が20か21へ進め、葉の評価を与える] [3: 局面11では相手が22へ進め、葉の評価を与える],
//   引数: [なし],
//   戻り値: [model: 作った固定木],
//   副作用: [なし],
//   エラー: [なし]
// }
TableModel make_two_ply_model() {
    TableModel model;
    model.add_moves(0, {1, 2});
    model.add_step(0, 1, 10, 0.0, false);
    model.add_step(0, 2, 11, 0.0, false);
    model.set_leaf(10, -0.2);
    model.set_leaf(11, 0.1);
    model.add_moves(10, {3, 4});
    model.add_step(10, 3, 20, 0.0, false);
    model.add_step(10, 4, 21, 0.0, false);
    model.set_leaf(20, 0.8);
    model.set_leaf(21, -0.3);
    model.add_moves(11, {5});
    model.add_step(11, 5, 22, 0.0, false);
    model.set_leaf(22, 0.5);
    return model;
}

// {
//   責務: [make_request: 固定木の根0向けの計画入力を作る],
//   処理: [1: 根手1と2を与える] [2: 予算とseedと版を設定する],
//   引数: [horizon: 深さ上限] [nodes: 節点上限] [seed: seed],
//   戻り値: [request: 計画の入力],
//   副作用: [なし],
//   エラー: [なし]
// }
PlanRequest make_request(const std::size_t horizon, const std::size_t nodes, const std::uint64_t seed) {
    PlanRequest request{0, {1, 2}, PlanningBudget{horizon, nodes}, seed, "fixture-v1", {}};
    return request;
}

// {
//   責務: [test_negamax_flips_opponent_turn: 相手の手番で最大化すると符号が反転することを確かめる],
//   処理: [1: 深さ2で計画する] [2: 根手1は相手の最善（0.3）で-0.3、根手2は0.5になる] [3: 根手2を選ぶ],
//   引数: [なし],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [不一致はruntime_error]
// }
void test_negamax_flips_opponent_turn() {
    const TableModel model = make_two_ply_model();
    const PlanResult result = plan(model, make_request(2, 1000, 7));
    require(result.move == 2, "深さ2で根手2を選ぶこと");
    require(result.value && near(*result.value, 0.5), "根手2の値は0.5");
    require(result.stop_reason == StopReason::completed_horizon, "上限まで完了すること");
    require(result.trace.completed_depth == 2, "完了深さは2");
    require(result.trace.root_scores.size() == 2, "根手ごとの値が2件");
    require(near(result.trace.root_scores[0].value, -0.3), "根手1の値は-0.3（相手の最善を引く）");
    require(near(result.trace.root_scores[1].value, 0.5), "根手2の値は0.5");
}

// {
//   責務: [test_horizon_one_picks_best_leaf: 深さ1で報酬から葉の評価を引いた最大を選ぶことを確かめる],
//   処理: [1: 深さ1で計画する] [2: 根手1の値は0.2、根手2は-0.1で根手1を選ぶ],
//   引数: [なし],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [不一致はruntime_error]
// }
void test_horizon_one_picks_best_leaf() {
    const TableModel model = make_two_ply_model();
    const PlanResult result = plan(model, make_request(1, 1000, 7));
    require(result.move == 1, "深さ1で根手1を選ぶこと");
    require(result.value && near(*result.value, 0.2), "根手1の値は0.2");
    require(result.trace.completed_depth == 1, "完了深さは1");
    require(result.trace.nodes == 2, "深さ1の節点は2");
}

// {
//   責務: [test_mate_is_preferred: 終局で手番側が勝つ手を、評価の高い非終局より優先することを確かめる],
//   処理: [1: 根手1は終局で相手の負け（値-1）、根手2は相手に0.9の評価] [2: 根手1を選び、値は1になる],
//   引数: [なし],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [不一致はruntime_error]
// }
void test_mate_is_preferred() {
    TableModel model;
    model.add_moves(0, {1, 2});
    model.add_step(0, 1, 30, 0.0, true);
    model.set_terminal(30, -1.0);
    model.add_step(0, 2, 31, 0.0, false);
    model.set_leaf(31, 0.9);
    const PlanResult result = plan(model, make_request(1, 100, 3));
    require(result.move == 1, "終局で勝つ根手1を選ぶこと");
    require(result.value && near(*result.value, 1.0), "終局の値は1");
}

// {
//   責務: [test_cancel_keeps_last_completed_depth: 深さ1の完了後の取消で、その結果を返すことを確かめる],
//   処理: [1: 取消判定を3回目から真にする] [2: 深さ1の結果（根手1）を返す] [3: 停止理由はcanceled],
//   引数: [なし],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [不一致はruntime_error]
// }
void test_cancel_keeps_last_completed_depth() {
    const TableModel model = make_two_ply_model();
    int calls = 0;
    PlanRequest request = make_request(3, 1000, 7);
    request.is_canceled = [&calls]() { return ++calls >= 3; };
    const PlanResult result = plan(model, request);
    require(result.stop_reason == StopReason::canceled, "取消の停止理由");
    require(result.trace.completed_depth == 1, "取消前に完了した深さは1");
    require(result.move == 1, "深さ1の結果（根手1）を返すこと");
}

// {
//   責務: [test_cancel_before_start_returns_nothing: 開始前に取消されたら根手を返さないことを確かめる],
//   処理: [1: 常に取消と判定する] [2: 根手なし・停止理由canceled・節点0],
//   引数: [なし],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [不一致はruntime_error]
// }
void test_cancel_before_start_returns_nothing() {
    const TableModel model = make_two_ply_model();
    PlanRequest request = make_request(2, 1000, 7);
    request.is_canceled = []() { return true; };
    const PlanResult result = plan(model, request);
    require(!result.move && !result.value, "根手と値は無いこと");
    require(result.stop_reason == StopReason::canceled, "停止理由はcanceled");
    require(result.trace.nodes == 0, "節点は0");
}

// {
//   責務: [test_budget_keeps_last_completed_depth: 深さ2の途中で予算切れなら深さ1の結果を返すことを確かめる],
//   処理: [1: 節点上限2で計画する] [2: 深さ1は2節点で完了し、深さ2で予算切れになる] [3: 根手1を返す],
//   引数: [なし],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [不一致はruntime_error]
// }
void test_budget_keeps_last_completed_depth() {
    const TableModel model = make_two_ply_model();
    const PlanResult result = plan(model, make_request(2, 2, 7));
    require(result.stop_reason == StopReason::budget_exhausted, "予算切れの停止理由");
    require(result.trace.completed_depth == 1, "完了深さは1");
    require(result.move == 1, "深さ1の結果（根手1）");
    require(result.trace.nodes == 2, "節点は上限の2");
}

// {
//   責務: [test_budget_before_first_depth_returns_nothing: 深さ1が完了する前の予算切れでは根手を返さないことを確かめる],
//   処理: [1: 節点上限1で計画する] [2: 根手なし・予算切れ・完了深さ0],
//   引数: [なし],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [不一致はruntime_error]
// }
void test_budget_before_first_depth_returns_nothing() {
    const TableModel model = make_two_ply_model();
    const PlanResult result = plan(model, make_request(2, 1, 7));
    require(!result.move && !result.value, "根手は無いこと");
    require(result.stop_reason == StopReason::budget_exhausted, "停止理由は予算切れ");
    require(result.trace.completed_depth == 0, "完了深さは0");
}

// {
//   責務: [test_empty_candidates: 合法根手が無いと no_candidates で根手を返さないことを確かめる],
//   処理: [1: 根手を空にして計画する] [2: 根手なし・停止理由 no_candidates],
//   引数: [なし],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [不一致はruntime_error]
// }
void test_empty_candidates() {
    const TableModel model = make_two_ply_model();
    PlanRequest request = make_request(2, 1000, 7);
    request.root_moves.clear();
    const PlanResult result = plan(model, request);
    require(!result.move, "根手は無いこと");
    require(result.stop_reason == StopReason::no_candidates, "停止理由は no_candidates");
    require(result.trace.nodes == 0, "節点は0");
}

// {
//   責務: [test_terminal_root: 根が終局なら terminal_root で止まることを確かめる],
//   処理: [1: 根を終局にする] [2: 根手なし・停止理由 terminal_root],
//   引数: [なし],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [不一致はruntime_error]
// }
void test_terminal_root() {
    TableModel model = make_two_ply_model();
    model.set_terminal(0, 0.0);
    const PlanResult result = plan(model, make_request(2, 1000, 7));
    require(!result.move, "根手は無いこと");
    require(result.stop_reason == StopReason::terminal_root, "停止理由は terminal_root");
}

// {
//   責務: [test_ties_are_seeded: 同点の根手が seed で決まり、同じ seed では同じ結果になることを確かめる],
//   処理: [1: 3つの根手を同値にする] [2: 同じseedは同じ結果] [3: 複数のseedで異なる根手が選ばれる],
//   引数: [なし],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [不一致はruntime_error]
// }
void test_ties_are_seeded() {
    TableModel model;
    model.add_moves(0, {1, 2, 3});
    for (int move = 1; move <= 3; ++move) {
        model.add_step(0, move, 10 + move, 0.0, false);
        model.set_leaf(10 + move, 0.0);
    }
    PlanRequest request{0, {1, 2, 3}, PlanningBudget{1, 100}, 0, "fixture-v1", {}};
    std::set<int> chosen;
    for (std::uint64_t seed = 0; seed < 64; ++seed) {
        request.seed = seed;
        const PlanResult first = plan(model, request);
        const PlanResult second = plan(model, request);
        require(first.move == second.move, "同じseedは同じ根手");
        require(first.move && (*first.move >= 1 && *first.move <= 3), "同点の中から選ぶこと");
        require(first.value && near(*first.value, 0.0), "同点の値は0");
        chosen.insert(*first.move);
    }
    require(chosen.size() >= 2, "seedを変えると同点の根手が変わること");
}

// {
//   責務: [test_invalid_inputs: 予算0・根手の重複・非有限の報酬・終局判定の不一致を拒否することを確かめる],
//   処理: [1: 予算0を拒否する] [2: 根手の重複を拒否する] [3: 非有限の報酬を拒否する] [4: 終局判定の不一致を拒否する],
//   引数: [なし],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [不一致はruntime_error]
// }
void test_invalid_inputs() {
    const TableModel model = make_two_ply_model();
    expect_invalid([&]() { plan(model, make_request(0, 10, 1)); }, "深さ0は拒否すること");
    expect_invalid([&]() { plan(model, make_request(1, 0, 1)); }, "節点0は拒否すること");
    PlanRequest duplicate = make_request(1, 10, 1);
    duplicate.root_moves = {1, 1};
    expect_invalid([&]() { plan(model, duplicate); }, "根手の重複は拒否すること");

    TableModel nan_model = make_two_ply_model();
    nan_model.break_reward();
    expect_invalid([&]() { plan(nan_model, make_request(1, 100, 1)); }, "非有限の報酬は拒否すること");

    TableModel mismatch;
    mismatch.add_moves(0, {1});
    mismatch.add_step(0, 1, 40, 0.0, true);
    expect_invalid([&]() { plan(mismatch, make_request(1, 100, 1)); }, "終局判定の不一致は拒否すること");
}

// {
//   責務: [test_standard_settings_and_adoption: 初期設定・範囲・採用判定と設定更新を確かめる],
//   処理: [1: 試行の範囲内と決定性を確かめる] [2: 対局数不足・不感帯・負の差は保持する] [3: 正の差なら試行を採用する],
//   引数: [なし],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [不一致はruntime_error]
// }
void test_standard_settings_and_adoption() {
    const PlanningSettings current = kadoka::world_model_planning::standard_settings();
    const TuningBounds bounds = kadoka::world_model_planning::standard_bounds();
    const AdoptionPolicy policy = kadoka::world_model_planning::standard_policy();
    require(current.max_horizon == 5 && current.max_nodes == 4096, "初期設定は5と4096");

    std::set<std::pair<std::size_t, std::size_t>> trials;
    for (std::uint64_t seed = 0; seed < 64; ++seed) {
        const PlanningSettings trial = propose_trial(current, bounds, seed);
        require(trial.max_horizon >= bounds.min_horizon && trial.max_horizon <= bounds.max_horizon,
                "試行のunroll長は範囲内");
        require(trial.max_nodes >= bounds.min_nodes && trial.max_nodes <= bounds.max_nodes, "試行の節点数は範囲内");
        require(trial.max_horizon == propose_trial(current, bounds, seed).max_horizon, "同じseedは同じ試行");
        trials.insert({trial.max_horizon, trial.max_nodes});
    }
    require(trials.size() >= 2, "seedで試行の方向が変わること");

    const PlanningSettings edge{1, 256};
    for (std::uint64_t seed = 0; seed < 16; ++seed) {
        const PlanningSettings trial = propose_trial(edge, bounds, seed);
        require(trial.max_horizon >= 1 && trial.max_nodes >= 256, "下限で丸めること");
    }

    const PlanningSettings trial{6, 8192};
    require(update_settings(current, trial, LeagueSignal{0.5, 199}, policy).max_nodes == 4096,
            "対局数不足は現行を保つ");
    require(update_settings(current, trial, LeagueSignal{0.01, 300}, policy).max_nodes == 4096, "不感帯は現行を保つ");
    require(update_settings(current, trial, LeagueSignal{-0.1, 300}, policy).max_nodes == 4096, "負の差は現行を保つ");
    require(decide_adoption(LeagueSignal{-0.1, 300}, policy).reason == AdoptionReason::regressed,
            "負の差の理由はregressed");
    const PlanningSettings next = update_settings(current, trial, LeagueSignal{0.1, 300}, policy);
    require(next.max_horizon == 6 && next.max_nodes == 8192, "正の差なら試行を採用する");

    expect_invalid([&]() { decide_adoption(LeagueSignal{1.5, 300}, policy); }, "勝率差の範囲外は拒否すること");
    expect_invalid([&]() { propose_trial(current, TuningBounds{6, 4, 256, 65536}, 1); }, "範囲の逆順は拒否すること");
}

} // namespace

// {
//   責務: [main: 段階1の全試行を実行し、失敗があれば非0で終わる],
//   処理: [1: 各試行を順に実行する] [2: 例外があれば失敗を表示する],
//   引数: [なし],
//   戻り値: [終了コード: 成功0・失敗1],
//   副作用: [標準出力と標準エラーへ結果を書く],
//   エラー: [なし（例外は捕捉して終了コードにする）]
// }
int main() {
    const std::vector<std::pair<std::string, std::function<void()>>> tests = {
        {"negamax_flips_opponent_turn", test_negamax_flips_opponent_turn},
        {"horizon_one_picks_best_leaf", test_horizon_one_picks_best_leaf},
        {"mate_is_preferred", test_mate_is_preferred},
        {"cancel_keeps_last_completed_depth", test_cancel_keeps_last_completed_depth},
        {"cancel_before_start_returns_nothing", test_cancel_before_start_returns_nothing},
        {"budget_keeps_last_completed_depth", test_budget_keeps_last_completed_depth},
        {"budget_before_first_depth_returns_nothing", test_budget_before_first_depth_returns_nothing},
        {"empty_candidates", test_empty_candidates},
        {"terminal_root", test_terminal_root},
        {"ties_are_seeded", test_ties_are_seeded},
        {"invalid_inputs", test_invalid_inputs},
        {"standard_settings_and_adoption", test_standard_settings_and_adoption},
    };
    int failures = 0;
    for (const auto& [name, test] : tests) {
        try {
            test();
            std::cout << "PASS " << name << '\n';
        } catch (const std::exception& error) {
            ++failures;
            std::cerr << "FAIL " << name << ": " << error.what() << '\n';
        }
    }
    return failures == 0 ? 0 : 1;
}
