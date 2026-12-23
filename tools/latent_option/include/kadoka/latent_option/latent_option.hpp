#pragma once

/* {
  "責務": "1手ではなく数手続く方針（オプション）を、開始条件・方策・終了条件の組として定義し、方針の候補から一つを選び、終了条件と最大手数で継続を判定する純粋部分を提供する。学習本体と盤面・Core には依存しない",
  "依存": ["kadoka_shogi_tree_strategy（子の選択規則 TreeSearchStrategy と backup を再利用する）"]
} */

#include "kadoka/tree_strategy/tree_search_strategy.hpp"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace kadoka::latent_option {

/* {
  "責務": "オプションの実行が終わった理由を表す",
  "処理": ["1: 開始条件を満たさなければ NotStarted", "2: 終了条件に当たれば Terminated", "3: 最大手数に達すれば MaxSteps", "4: 方策が行動を返さなければ NoAction"],
  "引数": "なし",
  "戻り値": "終了理由の列挙値",
  "副作用": "なし",
  "エラー": "なし",
  "補足": "終了条件の判定は、最大手数の判定より先に行う"
} */
enum class EndReason { NotStarted, Terminated, MaxSteps, NoAction };

/* {
  "責務": "オプションの最大手数の既定値を与える",
  "処理": "なし（定数）",
  "引数": "なし",
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "なし",
  "補足": "既定は既存の alpha_beta の既定深さ 3 に合わせる。学習データで調整する。#274"
} */
inline constexpr std::uint32_t kDefaultMaxSteps = 3; // #274 で学習データにより調整する

/* {
  "責務": "オプションの定義を検査し、不正な定義を拒否する",
  "処理": ["1: 名前が空でないか確かめる", "2: 事前確率が0以上の有限値か確かめる", "3: 3つの関数が設定されているか確かめる"],
  "引数": ["name: オプション名", "prior: 事前確率", "has_can_start: 開始条件が設定されているか", "has_policy: 方策が設定されているか", "has_should_terminate: 終了条件が設定されているか"],
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "名前が空、事前確率が負または非有限、関数が未設定なら std::invalid_argument"
} */
void require_valid_option(std::string_view name, double prior, bool has_can_start, bool has_policy,
                          bool has_should_terminate);

/* {
  "責務": "オプションの継続実行の引数を検査し、不正な引数を拒否する",
  "処理": ["1: 盤面の遷移関数が設定されているか確かめる", "2: 最大手数が1以上か確かめる"],
  "引数": ["has_transition: 遷移関数が設定されているか", "max_steps: 最大手数"],
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "遷移関数が未設定、または最大手数が0なら std::invalid_argument"
} */
void require_run_arguments(bool has_transition, std::uint32_t max_steps);

/* {
  "責務": "終了理由の名前を返す（記録とログ用）",
  "処理": "理由ごとの固定の名前を返す",
  "引数": ["reason: 終了理由"],
  "戻り値": "not_started・terminated・max_steps・no_action のいずれか",
  "副作用": "なし",
  "エラー": "なし"
} */
[[nodiscard]] std::string_view end_reason_name(EndReason reason);

/* {
  "責務": "数手続く方針（オプション）の定義。開始条件・方策・終了条件の組を持つ",
  "処理": "各関数は呼び出し側が与え、この型は盤面の意味を持たない",
  "フィールド": ["name: オプション名（空不可）", "prior: 事前確率（0以上の有限値。既定1で全候補を同じ重みにする）", "can_start: 開始条件。状態を受けて開始できるか返す", "policy: 方策。状態を受けて次の行動を返す。行動が無ければ nullopt", "should_terminate: 終了条件。状態を受けて終えるべきか返す"],
  "補足": "State は盤面などの状態型、Action は内部の行動型。学習と盤面への接続は未実装（依存: 学習基盤 / Core。#274）"
} */
template <typename State, typename Action> struct Option {
    std::string name;
    double prior = 1.0;
    std::function<bool(const State&)> can_start;
    std::function<std::optional<Action>(const State&)> policy;
    std::function<bool(const State&)> should_terminate;
};

/* {
  "責務": "オプションを1回実行した結果を保持する",
  "処理": "なし（値を持つだけ）",
  "フィールド": ["actions: 実行した行動の列（順序どおり）", "reason: 終了理由", "final_state: 最後の状態（開始できなければ開始時の状態）"],
  "補足": "実行の途中で状態を進めるのは run_option の遷移関数"
} */
template <typename State, typename Action> struct OptionRun {
    std::vector<Action> actions;
    EndReason reason = EndReason::NotStarted;
    State final_state;
};

/* {
  "責務": "選んだオプションを開始条件から終了条件・最大手数まで継続実行する",
  "処理": ["1: 定義と引数を検査する", "2: 開始条件を満たさなければ NotStarted で返す", "3: 終了条件に当たれば Terminated で返す", "4: 最大手数に達していれば MaxSteps で返す", "5: 方策が行動を返さなければ NoAction で返す", "6: 行動を遷移関数で状態へ反映し、3に戻る"],
  "引数": ["option: 実行するオプション", "start: 開始時の状態", "transition: 状態と行動から次の状態を作る関数（盤面への接続は呼び出し側）", "max_steps: 最大手数（1以上）"],
  "戻り値": "行動の列・終了理由・最後の状態",
  "副作用": "なし（引数を変更しない）",
  "エラー": "定義の不正、遷移関数の未設定、最大手数が0なら std::invalid_argument"
} */
template <typename State, typename Action>
OptionRun<State, Action> run_option(const Option<State, Action>& option, const State& start,
                                    const std::function<State(const State&, const Action&)>& transition,
                                    std::uint32_t max_steps) {
    require_valid_option(option.name, option.prior, static_cast<bool>(option.can_start),
                         static_cast<bool>(option.policy), static_cast<bool>(option.should_terminate));
    require_run_arguments(static_cast<bool>(transition), max_steps);

    OptionRun<State, Action> run{{}, EndReason::NotStarted, start};
    if (!option.can_start(run.final_state))
        return run;

    // 行動は最大手数までしか増えないため、ループは必ず終わる。
    while (true) {
        if (option.should_terminate(run.final_state)) {
            run.reason = EndReason::Terminated;
            return run;
        }
        if (run.actions.size() >= max_steps) {
            run.reason = EndReason::MaxSteps;
            return run;
        }
        std::optional<Action> action = option.policy(run.final_state);
        if (!action) {
            run.reason = EndReason::NoAction;
            return run;
        }
        run.final_state = transition(run.final_state, *action);
        run.actions.push_back(std::move(*action));
    }
}

/* {
  "責務": "開始できるオプションの候補から、選択規則（TreeSearchStrategy）で一つを選ぶ",
  "処理": ["1: 候補数と統計数が一致するか確かめる", "2: 各オプションの定義を検査する", "3: 開始条件を満たすオプションだけを、事前確率を prior にした統計として集める", "4: 選択規則で子を選び、元のオプションの添字へ戻す"],
  "引数": ["options: オプションの候補", "stats: オプションごとの統計（候補と同じ順。訪問回数・価値の合計を持つ）", "state: 現在の状態", "strategy: 選択規則（UCT・PUCT など）"],
  "戻り値": "選んだオプションの添字。開始できるものが無ければ nullopt",
  "副作用": "なし（統計を変更しない。更新は tree_strategy の backup を呼び出し側が行う）",
  "エラー": "統計数が候補数と違う、定義が不正、事前確率が負または非有限なら std::invalid_argument"
} */
template <typename State, typename Action>
std::optional<std::size_t> select_option(const std::vector<Option<State, Action>>& options,
                                         std::span<const tree_strategy::ChildStats> stats, const State& state,
                                         const tree_strategy::TreeSearchStrategy& strategy) {
    if (options.size() != stats.size())
        throw std::invalid_argument("option statistics must match the option count");

    std::vector<tree_strategy::ChildStats> candidates;
    std::vector<std::size_t> origin;
    for (std::size_t index = 0; index < options.size(); ++index) {
        const Option<State, Action>& option = options[index];
        require_valid_option(option.name, option.prior, static_cast<bool>(option.can_start),
                             static_cast<bool>(option.policy), static_cast<bool>(option.should_terminate));
        if (!option.can_start(state))
            continue;
        // 統計の訪問回数と価値は保ち、事前確率だけをオプションの定義から取る。
        tree_strategy::ChildStats child = stats[index];
        child.prior = option.prior;
        candidates.push_back(child);
        origin.push_back(index);
    }

    const std::optional<std::size_t> chosen = strategy.select_child(candidates);
    if (!chosen)
        return std::nullopt;
    return origin[*chosen];
}

} // namespace kadoka::latent_option
