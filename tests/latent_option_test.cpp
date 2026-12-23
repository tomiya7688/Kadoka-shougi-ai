#include "kadoka/latent_option/latent_option.hpp"
#include "kadoka/tree_strategy/tree_search_strategy.hpp"

#include <functional>
#include <iostream>
#include <limits>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using kadoka::latent_option::end_reason_name;
using kadoka::latent_option::EndReason;
using kadoka::latent_option::Option;
using kadoka::latent_option::OptionRun;
using kadoka::latent_option::run_option;
using kadoka::latent_option::select_option;
using kadoka::tree_strategy::ChildStats;
using kadoka::tree_strategy::PuctStrategy;
using kadoka::tree_strategy::UctStrategy;

using State = int;
using Action = int;
using Transition = std::function<State(const State&, const Action&)>;

/* {
  "責務": "require: Releaseでも回帰条件を評価し、失敗理由を報告する",
  "処理": ["1: 条件が偽なら例外を送出する"],
  "引数": ["condition: 期待条件", "message: 失敗理由"],
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "期待条件が偽なら runtime_error"
} */
void require(const bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

/* {
  "責務": "make_counting_option: 状態を1ずつ増やし、終了値に達すると終える定義を作る",
  "処理": ["1: 開始条件を常に真にする", "2: 方策は常に1を返す", "3: 状態が終了値以上で終える"],
  "引数": ["end_value: 終了条件の状態の値", "prior: 事前確率"],
  "戻り値": "作ったオプション",
  "副作用": "なし",
  "エラー": "なし"
} */
Option<State, Action> make_counting_option(int end_value, double prior) {
    Option<State, Action> option;
    option.name = "counting";
    option.prior = prior;
    option.can_start = [](const State&) { return true; };
    option.policy = [](const State&) { return std::optional<Action>(1); };
    option.should_terminate = [end_value](const State& state) { return state >= end_value; };
    return option;
}

/* {
  "責務": "add_transition: 行動を状態へ加える遷移関数を返す",
  "処理": ["1: 状態に行動を加える"],
  "引数": "なし",
  "戻り値": "遷移関数",
  "副作用": "なし",
  "エラー": "なし"
} */
Transition add_transition() {
    return [](const State& state, const Action& action) { return state + action; };
}

/* {
  "責務": "test_run_stops_at_termination: 終了条件に当たったら終えることを確かめる",
  "処理": ["1: 0から3に達したら終える定義を実行する", "2: 行動数・終了理由・最後の状態を確かめる", "3: 開始時点で終了条件を満たすと0手で終わることを確かめる"],
  "引数": "なし",
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "不一致なら runtime_error"
} */
void test_run_stops_at_termination() {
    const auto option = make_counting_option(3, 1.0);
    const OptionRun<State, Action> run = run_option(option, 0, add_transition(), 10);
    require(run.reason == EndReason::Terminated, "run must stop at termination");
    require(run.actions.size() == 3, "run must take one action per step until termination");
    require(run.final_state == 3, "final state must be the terminal state");

    const OptionRun<State, Action> immediate = run_option(option, 5, add_transition(), 10);
    require(immediate.reason == EndReason::Terminated, "terminal start must end at once");
    require(immediate.actions.empty(), "terminal start must take no action");
}

/* {
  "責務": "test_run_stops_at_max_steps: 最大手数で必ず終えることを確かめる",
  "処理": ["1: 終了条件に届かない定義を最大手数2で実行する", "2: 行動数が上限に等しく理由がMaxStepsか確かめる", "3: 終了条件と最大手数が同時ならTerminatedになるか確かめる"],
  "引数": "なし",
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "不一致なら runtime_error"
} */
void test_run_stops_at_max_steps() {
    const auto option = make_counting_option(100, 1.0);
    const OptionRun<State, Action> run = run_option(option, 0, add_transition(), 2);
    require(run.reason == EndReason::MaxSteps, "run must stop at max steps");
    require(run.actions.size() == 2, "run must take exactly max_steps actions");

    const auto reached = make_counting_option(2, 1.0);
    const OptionRun<State, Action> both = run_option(reached, 0, add_transition(), 2);
    require(both.reason == EndReason::Terminated, "termination must take priority over max steps");
    require(both.actions.size() == 2, "termination at the limit must keep the actions taken");
}

/* {
  "責務": "test_run_handles_no_action_and_not_started: 方策が行動を返さない時と開始できない時を確かめる",
  "処理": ["1: 方策がnulloptを返すとNoActionになるか確かめる", "2: 開始条件が偽ならNotStartedで行動が無いか確かめる"],
  "引数": "なし",
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "不一致なら runtime_error"
} */
void test_run_handles_no_action_and_not_started() {
    Option<State, Action> silent = make_counting_option(10, 1.0);
    silent.policy = [](const State&) { return std::optional<Action>(); };
    const OptionRun<State, Action> run = run_option(silent, 0, add_transition(), 5);
    require(run.reason == EndReason::NoAction, "nullopt action must end with NoAction");
    require(run.actions.empty(), "NoAction must not record an action");

    Option<State, Action> closed = make_counting_option(10, 1.0);
    closed.can_start = [](const State&) { return false; };
    const OptionRun<State, Action> not_started = run_option(closed, 7, add_transition(), 5);
    require(not_started.reason == EndReason::NotStarted, "closed start condition must give NotStarted");
    require(not_started.final_state == 7, "NotStarted must keep the start state");
}

/* {
  "責務": "test_option_definition_is_validated: 不正な定義と引数が拒否されることを確かめる",
  "処理": ["1: 空の名前・負と非有限の事前確率・未設定の方策・最大手数0・遷移関数の未設定を順に拒否する", "2: 拒否時に invalid_argument が送出されるか確かめる"],
  "引数": "なし",
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "拒否されなければ runtime_error"
} */
void test_option_definition_is_validated() {
    const auto expect_rejected = [](const std::function<void()>& call, const std::string& message) {
        bool thrown = false;
        try {
            call();
        } catch (const std::invalid_argument&) {
            thrown = true;
        }
        require(thrown, message);
    };

    auto unnamed = make_counting_option(3, 1.0);
    unnamed.name.clear();
    expect_rejected([&] { run_option(unnamed, 0, add_transition(), 1); }, "empty name must be rejected");

    expect_rejected([] { run_option(make_counting_option(3, -0.5), 0, add_transition(), 1); },
                    "negative prior must be rejected");
    expect_rejected(
        [] { run_option(make_counting_option(3, std::numeric_limits<double>::quiet_NaN()), 0, add_transition(), 1); },
        "non-finite prior must be rejected");

    auto no_policy = make_counting_option(3, 1.0);
    no_policy.policy = nullptr;
    expect_rejected([&] { run_option(no_policy, 0, add_transition(), 1); }, "missing policy must be rejected");

    expect_rejected([] { run_option(make_counting_option(3, 1.0), 0, add_transition(), 0); },
                    "zero max_steps must be rejected");
    expect_rejected([] { run_option(make_counting_option(3, 1.0), 0, Transition(), 1); },
                    "missing transition must be rejected");
}

/* {
  "責務": "test_select_skips_closed_options: 開始できないオプションを候補から外すことを確かめる",
  "処理": ["1: 2番目だけ開始できない候補を並べる", "2: 開始できる候補の添字を返すか確かめる", "3: 全部開始できなければnulloptになるか確かめる"],
  "引数": "なし",
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "不一致なら runtime_error"
} */
void test_select_skips_closed_options() {
    std::vector<Option<State, Action>> options;
    options.push_back(make_counting_option(3, 1.0));
    options.push_back(make_counting_option(3, 1.0));
    options[1].can_start = [](const State&) { return false; };
    options[1].name = "closed";
    const std::vector<ChildStats> stats(2);
    const UctStrategy uct(0.0);

    const auto chosen = select_option(options, stats, 0, uct);
    require(chosen.has_value() && *chosen == 0, "closed option must not be chosen");

    options[0].can_start = [](const State&) { return false; };
    require(!select_option(options, stats, 0, uct).has_value(), "no startable option must give nullopt");
}

/* {
  "責務": "test_select_uses_prior_and_stats: 事前確率と統計で方針を選ぶことを確かめる",
  "処理": ["1: PUCTで事前確率の高い候補を選ぶか確かめる", "2: UCTで未訪問の候補を優先するか確かめる", "3: 統計数が違う時と事前確率が負の時に拒否されるか確かめる"],
  "引数": "なし",
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "不一致なら runtime_error"
} */
void test_select_uses_prior_and_stats() {
    std::vector<Option<State, Action>> options;
    options.push_back(make_counting_option(3, 0.2));
    options.push_back(make_counting_option(3, 0.8));
    const std::vector<ChildStats> equal(2);
    const PuctStrategy puct(1.0);
    const auto by_prior = select_option(options, equal, 0, puct);
    require(by_prior.has_value() && *by_prior == 1, "PUCT must prefer the higher prior option");

    std::vector<ChildStats> visited(2);
    visited[0].visits = 4;
    visited[0].value_sum = 2.0;
    const UctStrategy uct(1.0);
    const auto unvisited = select_option(options, visited, 0, uct);
    require(unvisited.has_value() && *unvisited == 1, "UCT must try the unvisited option first");

    bool thrown = false;
    try {
        select_option(options, std::vector<ChildStats>(1), 0, uct);
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    require(thrown, "statistics count must match option count");

    options[0].prior = -1.0;
    thrown = false;
    try {
        select_option(options, equal, 0, puct);
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    require(thrown, "negative prior must be rejected");
}

/* {
  "責務": "test_end_reason_names_are_distinct: 終了理由の名前が理由ごとに異なることを確かめる",
  "処理": ["1: 4つの理由の名前を集める", "2: 重複が無いか確かめる"],
  "引数": "なし",
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "重複があれば runtime_error"
} */
void test_end_reason_names_are_distinct() {
    const std::string names[] = {
        std::string(end_reason_name(EndReason::NotStarted)),
        std::string(end_reason_name(EndReason::Terminated)),
        std::string(end_reason_name(EndReason::MaxSteps)),
        std::string(end_reason_name(EndReason::NoAction)),
    };
    for (std::size_t i = 0; i < 4; ++i)
        for (std::size_t j = i + 1; j < 4; ++j)
            require(names[i] != names[j], "end reason names must be distinct");
}

} // namespace

/* {
  "責務": "main: オプションの定義・選択・継続判定の検証を順に実行する",
  "処理": ["1: 各検証を実行する", "2: 失敗時は理由を表示して終了コード1を返す"],
  "引数": "なし",
  "戻り値": "全て成功なら0",
  "副作用": "失敗時は標準エラーへ理由を出す",
  "エラー": "検証の失敗は終了コード1"
} */
int main() {
    try {
        test_run_stops_at_termination();
        test_run_stops_at_max_steps();
        test_run_handles_no_action_and_not_started();
        test_option_definition_is_validated();
        test_select_skips_closed_options();
        test_select_uses_prior_and_stats();
        test_end_reason_names_are_distinct();
    } catch (const std::exception& error) {
        std::cerr << "latent_option_test failed: " << error.what() << '\n';
        return 1;
    }
    return 0;
}
