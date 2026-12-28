#include "kadoka/best/manifest.hpp"
#include "kadoka/best/participant_registry.hpp"
#include "kadoka/game_ai/game_ai_contract.hpp"
#include "kadoka/game_ai/strategy_config_hashes.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <cstdint>
#include <iostream>
#include <limits>
#include <map>
#include <optional>
#include <random>
#include <stdexcept>
#include <string>
#include <vector>

using namespace kadoka::game_ai;

/* {
  "責務": "check: 条件が false なら検証を失敗させる",
  "処理": ["1: 条件が false なら std::runtime_error を投げる"],
  "引数": [
    "condition: 検証条件",
    "message: 失敗理由"
  ],
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "条件が false なら std::runtime_error"
}
*/
void check(const bool condition, const char* message) {
    if (!condition)
        throw std::runtime_error(message);
}

/* {
  "責務": "NimAdapter: 石を1から3個ずつ取り、最後の石を取った側が勝つ Nim を GameAdapter として表す",
  "フィールド": [
    "State: 残りの石数と手番の PlayerId",
    "Action: 取る石の数（1から3）",
    "Observation: 完全情報のため State をそのまま使う"
  ]
}
*/
struct NimAdapter {
    struct State {
        int stones;
        PlayerId to_move;
    };
    using Action = int;
    using Observation = State;

    /* {
      "責務": "legal_actions: 現在の石数で取れる個数の一覧を返す",
      "処理": ["1: 1 から min(3, 石数) までの整数を順に集める"],
      "引数": ["state: 現在の状態"],
      "戻り値": "合法手の一覧",
      "副作用": "なし",
      "エラー": "なし"
    }
    */
    [[nodiscard]] std::vector<Action> legal_actions(const State& state) const {
        std::vector<Action> actions;
        for (int take = 1; take <= 3 && take <= state.stones; ++take)
            actions.push_back(take);
        return actions;
    }

    /* {
      "責務": "apply: 石を取った次の状態を返す",
      "処理": [
        "1: 取る数が 1 から 3 で石数以下かを確かめる",
        "2: 石数を減らし、手番を相手へ移す"
      ],
      "引数": [
        "state: 現在の状態",
        "action: 取る石の数"
      ],
      "戻り値": "次の状態",
      "副作用": "なし",
      "エラー": "合法でない取り方なら std::invalid_argument"
    }
    */
    [[nodiscard]] State apply(const State& state, const Action& action) const {
        if (action < 1 || action > 3 || action > state.stones)
            throw std::invalid_argument("合法でない取り方です");
        return State{state.stones - action, static_cast<PlayerId>(1 - state.to_move)};
    }

    /* {
      "責務": "is_terminal: 石が無くなったかを返す",
      "処理": ["1: 石数が 0 なら true"],
      "引数": ["state: 現在の状態"],
      "戻り値": "終局なら true",
      "副作用": "なし",
      "エラー": "なし"
    }
    */
    [[nodiscard]] bool is_terminal(const State& state) const {
        return state.stones == 0;
    }

    /* {
      "責務": "observe: 完全情報の観測として状態をそのまま返す",
      "処理": ["1: 状態を複写して返す（viewer は使わない）"],
      "引数": [
        "state: 現在の状態",
        "viewer: 観測を受け取る PlayerId（完全情報のため未使用）"
      ],
      "戻り値": "観測",
      "副作用": "なし",
      "エラー": "なし"
    }
    */
    [[nodiscard]] Observation observe(const State& state, PlayerId /* viewer */) const {
        return state;
    }

    /* {
      "責務": "outcome: 終局時に最後の石を取った側の視点で 1、相手の視点で 0 を返す",
      "処理": [
        "1: 終局でなければ例外を投げる",
        "2: 最後に取ったのは手番の相手（to_move の反対）と決める",
        "3: viewer が勝者なら 1.0、それ以外は 0.0"
      ],
      "引数": [
        "state: 終局状態",
        "viewer: 値を求める視点"
      ],
      "戻り値": "viewer 視点の値",
      "副作用": "なし",
      "エラー": "終局でなければ std::logic_error"
    }
    */
    [[nodiscard]] double outcome(const State& state, PlayerId viewer) const {
        if (!is_terminal(state))
            throw std::logic_error("終局していない状態の結果は求められません");
        const PlayerId winner = static_cast<PlayerId>(1 - state.to_move);
        return viewer == winner ? 1.0 : 0.0;
    }
};

/* {
  "責務": "RandomStrategy: seed から決まる乱数で合法手に評価値を付ける軽量 Strategy",
  "フィールド": ["engine_: 決定的な乱数生成器（mt19937_64）"]
}
*/
class RandomStrategy {
  public:
    /* {
      "責務": "RandomStrategy: seed を受け取って乱数生成器を初期化する",
      "処理": ["1: engine_ を seed で初期化する"],
      "引数": ["seed: 乱数の seed"],
      "戻り値": "なし",
      "副作用": "なし",
      "エラー": "なし"
    }
    */
    explicit RandomStrategy(const std::uint64_t seed) : engine_(seed) {}

    /* {
      "責務": "rank: 合法手に乱数の評価値を付け、降順に並べて返す",
      "処理": [
        "1: 各合法手に engine_ の出力を最大値で割った値を付ける",
        "2: 評価値の降順に安定ソートする"
      ],
      "引数": [
        "observation: 観測（未使用）",
        "actions: 合法手の一覧",
        "budget: 計算量の上限（未使用）"
      ],
      "戻り値": "順位表",
      "副作用": "engine_ の内部状態が進む",
      "エラー": "なし"
    }
    */
    std::vector<ActionScore<int>> rank(const NimAdapter::Observation& /* observation */,
                                       const std::vector<int>& actions, const ComputeBudget& /* budget */) {
        std::vector<ActionScore<int>> ranked;
        for (const int action : actions) {
            const double score = static_cast<double>(engine_()) / static_cast<double>(std::mt19937_64::max());
            ranked.push_back(ActionScore<int>{action, score, std::nullopt});
        }
        std::stable_sort(ranked.begin(), ranked.end(),
                         [](const ActionScore<int>& a, const ActionScore<int>& b) { return a.score > b.score; });
        return ranked;
    }

  private:
    std::mt19937_64 engine_;
};

/* {
  "責務": "GreedyStrategy: 残り石数を 4 の倍数にする手を優先する、Nim 向けの軽量 Strategy",
  "補足": "先手で石数が 4 の倍数でなければ必勝になるため、その性質を検証に使う"
}
*/
class GreedyStrategy {
  public:
    /* {
      "責務": "rank: 取った後の石数が 4 の倍数になる手を最優先にして順位表を作る",
      "処理": [
        "1: 取った後の石数が 4 の倍数なら評価値 2.0、確信度 1.0 を付ける",
        "2: それ以外は評価値 0.0、確信度 0.5 を付ける",
        "3: 同点の順序を決めるため、取る数に 0.01 を加える",
        "4: 評価値の降順に安定ソートする"
      ],
      "引数": [
        "observation: 観測（石数を使う）",
        "actions: 合法手の一覧",
        "budget: 計算量の上限（未使用）"
      ],
      "戻り値": "順位表",
      "副作用": "なし",
      "エラー": "なし"
    }
    */
    std::vector<ActionScore<int>> rank(const NimAdapter::Observation& observation, const std::vector<int>& actions,
                                       const ComputeBudget& /* budget */) const {
        std::vector<ActionScore<int>> ranked;
        for (const int action : actions) {
            const bool good = (observation.stones - action) % 4 == 0;
            const double score = (good ? 2.0 : 0.0) + 0.01 * action;
            ranked.push_back(ActionScore<int>{action, score, good ? 1.0 : 0.5});
        }
        std::stable_sort(ranked.begin(), ranked.end(),
                         [](const ActionScore<int>& a, const ActionScore<int>& b) { return a.score > b.score; });
        return ranked;
    }
};

/* {
  "責務": "BrokenStrategy: 契約に違反する順位表を返し、検査が働くことを確かめるための Strategy",
  "フィールド": ["mode: 0 は取る数の重複、1 は確信度 1.5 を返す"]
}
*/
class BrokenStrategy {
  public:
    /* {
      "責務": "BrokenStrategy: 違反の種類を受け取る",
      "処理": ["1: mode を保持する"],
      "引数": ["mode: 違反の種類"],
      "戻り値": "なし",
      "副作用": "なし",
      "エラー": "なし"
    }
    */
    explicit BrokenStrategy(const int mode) : mode_(mode) {}

    /* {
      "責務": "rank: mode に応じて契約に違反する順位表を返す",
      "処理": [
        "1: mode が 0 なら全件に先頭の手を付ける（重複）",
        "2: それ以外は各手に確信度 1.5 を付ける"
      ],
      "引数": [
        "observation: 観測（未使用）",
        "actions: 合法手の一覧",
        "budget: 計算量の上限（未使用）"
      ],
      "戻り値": "違反を含む順位表",
      "副作用": "なし",
      "エラー": "なし"
    }
    */
    std::vector<ActionScore<int>> rank(const NimAdapter::Observation& /* observation */,
                                       const std::vector<int>& actions, const ComputeBudget& /* budget */) const {
        std::vector<ActionScore<int>> ranked;
        for (const int action : actions) {
            if (mode_ == 0)
                ranked.push_back(ActionScore<int>{actions.front(), 1.0, std::nullopt});
            else
                ranked.push_back(ActionScore<int>{action, 1.0, 1.5});
        }
        return ranked;
    }

  private:
    int mode_;
};

/* {
  "責務": "ToyCheckpoint: 合計と件数だけを持つ checkpoint",
  "フィールド": [
    "sum: 学習済みデータの合計",
    "count: 学習済みデータの件数"
  ]
}
*/
struct ToyCheckpoint {
    long long sum = 0;
    std::uint64_t count = 0;

    bool operator==(const ToyCheckpoint&) const = default;
};

/* {
  "責務": "ToyTrainer: 整数データの合計を checkpoint にする Trainer",
  "フィールド": []
}
*/
class ToyTrainer {
  public:
    /* {
      "責務": "train: データセットを空の checkpoint から学習する",
      "処理": ["1: 空の checkpoint から resume へ委譲する"],
      "引数": [
        "dataset: 学習データ",
        "budget: 計算量の上限"
      ],
      "戻り値": "学習後の checkpoint",
      "副作用": "なし",
      "エラー": "なし"
    }
    */
    [[nodiscard]] ToyCheckpoint train(const std::vector<int>& dataset, const ComputeBudget& budget) const {
        return resume(ToyCheckpoint{}, dataset, budget);
    }

    /* {
      "責務": "resume: 保存済み checkpoint に追加データの合計と件数を加える",
      "処理": ["1: checkpoint を複写し、データを1件ずつ加える"],
      "引数": [
        "checkpoint: 再開元の checkpoint",
        "dataset: 追加の学習データ",
        "budget: 計算量の上限（未使用）"
      ],
      "戻り値": "再開後の checkpoint",
      "副作用": "なし",
      "エラー": "なし"
    }
    */
    [[nodiscard]] ToyCheckpoint resume(const ToyCheckpoint& checkpoint, const std::vector<int>& dataset,
                                       const ComputeBudget& /* budget */) const {
        ToyCheckpoint next = checkpoint;
        for (const int value : dataset) {
            next.sum += value;
            ++next.count;
        }
        return next;
    }
};

/* {
  "責務": "HighCardAdapter: 札 0・1・2 から2人に1枚ずつ配り、先手が勝負か降りるかを選ぶ、chance と隠れた情報の検証用ゲーム",
  "フィールド": [
    "State: 2人の札（未配布は -1）と、先手の選択（未選択は -1）",
    "Action: 0 は降りる、1 は勝負する",
    "Observation: 視点の席と自分の札と先手の選択",
    "ChanceEvent: 次の席に配る札"
  ]
}
*/
struct HighCardAdapter {
    struct State {
        std::array<int, 2> cards{-1, -1};
        int choice = -1;
    };
    struct Observation {
        PlayerId viewer;
        int own;
        int choice;

        bool operator==(const Observation&) const = default;
    };
    using Action = int;
    using ChanceEvent = int;

    /* {
      "責務": "legal_actions: 両方の札が配られ、未選択なら 0 と 1 を返す",
      "処理": ["1: 配布中と終局では空を返す"],
      "引数": ["state: 現在の状態"],
      "戻り値": "合法手の一覧",
      "副作用": "なし",
      "エラー": "なし"
    }
    */
    [[nodiscard]] std::vector<Action> legal_actions(const State& state) const {
        if (state.cards[1] < 0 || state.choice >= 0)
            return {};
        return {0, 1};
    }

    /* {
      "責務": "apply: 先手の選択を記録した状態を返す",
      "処理": ["1: 状態を複写して選択を書く"],
      "引数": [
        "state: 現在の状態",
        "action: 選択"
      ],
      "戻り値": "次の状態",
      "副作用": "なし",
      "エラー": "なし"
    }
    */
    [[nodiscard]] State apply(const State& state, const Action& action) const {
        State next = state;
        next.choice = action;
        return next;
    }

    /* {
      "責務": "is_terminal: 先手が選択済みかを返す",
      "処理": ["1: choice が 0 以上なら true"],
      "引数": ["state: 現在の状態"],
      "戻り値": "終局なら true",
      "副作用": "なし",
      "エラー": "なし"
    }
    */
    [[nodiscard]] bool is_terminal(const State& state) const {
        return state.choice >= 0;
    }

    /* {
      "責務": "observe: 視点の札だけを含む観測を返す",
      "処理": ["1: 相手の札を除いて複写する"],
      "引数": [
        "state: 現在の状態",
        "viewer: 観測を受け取る席"
      ],
      "戻り値": "観測",
      "副作用": "なし",
      "エラー": "なし"
    }
    */
    [[nodiscard]] Observation observe(const State& state, PlayerId viewer) const {
        return Observation{viewer, state.cards[viewer], state.choice};
    }

    /* {
      "責務": "outcome: 降りた場合は 0.5、勝負した場合は札が大きい側を 1、他方を 0 とする",
      "処理": ["1: 選択と札の大小から viewer 視点の値を返す"],
      "引数": [
        "state: 終局状態",
        "viewer: 値を求める視点"
      ],
      "戻り値": "viewer 視点の値",
      "副作用": "なし",
      "エラー": "なし"
    }
    */
    [[nodiscard]] double outcome(const State& state, PlayerId viewer) const {
        if (state.choice == 0)
            return 0.5;
        return state.cards[viewer] > state.cards[1 - viewer] ? 1.0 : 0.0;
    }

    /* {
      "責務": "chance_outcomes: 配布中なら残りの札を重み 1 で返す",
      "処理": ["1: 2人とも配布済みなら空を返す", "2: まだ配っていない札を集める"],
      "引数": ["state: 現在の状態"],
      "戻り値": "事象と重みの一覧",
      "副作用": "なし",
      "エラー": "なし"
    }
    */
    [[nodiscard]] std::vector<ChanceOutcome<ChanceEvent>> chance_outcomes(const State& state) const {
        std::vector<ChanceOutcome<ChanceEvent>> outcomes;
        if (state.cards[1] >= 0)
            return outcomes;
        for (int card = 0; card < 3; ++card) {
            if (card != state.cards[0])
                outcomes.push_back({card, 1});
        }
        return outcomes;
    }

    /* {
      "責務": "apply_chance: 札を次の未配布の席に配る",
      "処理": ["1: 席 0、席 1 の順に配る"],
      "引数": [
        "state: 現在の状態",
        "event: 配る札"
      ],
      "戻り値": "次の状態",
      "副作用": "なし",
      "エラー": "なし"
    }
    */
    [[nodiscard]] State apply_chance(const State& state, const ChanceEvent& event) const {
        State next = state;
        next.cards[next.cards[0] < 0 ? 0 : 1] = event;
        return next;
    }

    /* {
      "責務": "sample_state: 観測の札以外の2枚から、seed で相手の札を1枚選んだ状態を返す",
      "処理": ["1: 自分の札を除く札を集める", "2: seed の剰余で相手の札を選ぶ"],
      "引数": [
        "observation: 観測",
        "viewer: 観測を受け取った席",
        "seed: 抽出の seed"
      ],
      "戻り値": "観測と矛盾しない状態",
      "副作用": "なし",
      "エラー": "なし"
    }
    */
    [[nodiscard]] State sample_state(const Observation& observation, PlayerId viewer, std::uint64_t seed) const {
        std::vector<int> rest;
        for (int card = 0; card < 3; ++card) {
            if (card != observation.own)
                rest.push_back(card);
        }
        State state;
        state.cards[viewer] = observation.own;
        state.cards[1 - viewer] = rest[seed % rest.size()];
        state.choice = observation.choice;
        return state;
    }
};

/* {
  "責務": "FixedEvaluator: 指定した評価値と確信度をそのまま返す検証用の Evaluator",
  "フィールド": ["result: 返す評価"]
}
*/
struct FixedEvaluator {
    Evaluation result;

    /* {
      "責務": "evaluate: 保持している評価を返す",
      "処理": ["1: result を返す"],
      "引数": [
        "observation: 観測（未使用）",
        "budget: 計算量の上限（未使用）"
      ],
      "戻り値": "評価",
      "副作用": "なし",
      "エラー": "なし"
    }
    */
    [[nodiscard]] Evaluation evaluate(const NimAdapter::Observation& /* observation */,
                                      const ComputeBudget& /* budget */) const {
        return result;
    }
};

/* {
  "責務": "FixedRouter: 指定した番号を返す検証用の Router",
  "フィールド": ["selected: 返す番号"]
}
*/
struct FixedRouter {
    std::size_t selected;

    /* {
      "責務": "route: 保持している番号を返す",
      "処理": ["1: selected を返す"],
      "引数": [
        "observation: 観測（未使用）",
        "actions: 合法手（未使用）",
        "budget: 計算量の上限（未使用）"
      ],
      "戻り値": "手法の番号",
      "副作用": "なし",
      "エラー": "なし"
    }
    */
    [[nodiscard]] std::size_t route(const NimAdapter::Observation& /* observation */,
                                    const std::vector<int>& /* actions */, const ComputeBudget& /* budget */) const {
        return selected;
    }
};

static_assert(GameAdapter<NimAdapter>, "NimAdapter は GameAdapter を満たすこと");
static_assert(Strategy<RandomStrategy, NimAdapter>, "RandomStrategy は Strategy を満たすこと");
static_assert(Strategy<GreedyStrategy, NimAdapter>, "GreedyStrategy は Strategy を満たすこと");
static_assert(Trainer<ToyTrainer, std::vector<int>, ToyCheckpoint>, "ToyTrainer は Trainer を満たすこと");
static_assert(ChanceGameAdapter<HighCardAdapter>, "HighCardAdapter は ChanceGameAdapter を満たすこと");
static_assert(HiddenInformationGameAdapter<HighCardAdapter>,
              "HighCardAdapter は HiddenInformationGameAdapter を満たすこと");
static_assert(!ChanceGameAdapter<NimAdapter>, "chance の無い Adapter は ChanceGameAdapter を満たさないこと");
static_assert(Evaluator<FixedEvaluator, NimAdapter>, "FixedEvaluator は Evaluator を満たすこと");
static_assert(Router<FixedRouter, NimAdapter>, "FixedRouter は Router を満たすこと");
static_assert(Strategy<RoutedOrchestrator<NimAdapter, FixedRouter, GreedyStrategy, BrokenStrategy>, NimAdapter>,
              "RoutedOrchestrator は Strategy を満たすこと");

/* {
  "責務": "play: 2つの Strategy で Nim を最後まで指し、終局状態を返す",
  "処理": [
    "1: 終局まで、手番側の Strategy で select_action により手を選ぶ",
    "2: 手数が max_moves を超えたら例外を投げる",
    "3: 終局状態を返す"
  ],
  "引数": [
    "stones: 初期の石数",
    "first: 手番 0 の Strategy",
    "second: 手番 1 の Strategy",
    "budget: 計算量の上限",
    "max_moves: 手数の上限"
  ],
  "戻り値": "終局状態",
  "副作用": "Strategy の内部状態が進む",
  "エラー": "手数上限を超えたら std::logic_error、契約違反は select_action の例外"
}
*/
template <typename S0, typename S1>
    requires Strategy<S0, NimAdapter> && Strategy<S1, NimAdapter>
NimAdapter::State play(const int stones, S0& first, S1& second, const ComputeBudget& budget, const int max_moves) {
    const NimAdapter game{};
    NimAdapter::State state{stones, 0};
    int moves = 0;
    while (!game.is_terminal(state)) {
        if (++moves > max_moves)
            throw std::logic_error("手数の上限を超えました");
        const std::vector<int> actions = game.legal_actions(state);
        const int action = state.to_move == 0
                               ? select_action<NimAdapter>(first, game.observe(state, 0), actions, budget)
                               : select_action<NimAdapter>(second, game.observe(state, 1), actions, budget);
        state = game.apply(state, action);
    }
    return state;
}

/* {
  "責務": "expect_logic_error: 関数が std::logic_error を投げることを確かめる",
  "処理": [
    "1: 関数を実行する",
    "2: std::logic_error が投げられたら true を返す",
    "3: 投げられなければ false を返す"
  ],
  "引数": ["operation: 検査する処理"],
  "戻り値": "logic_error が投げられたか",
  "副作用": "なし",
  "エラー": "logic_error 以外の例外はそのまま伝播する"
}
*/
template <typename Operation> bool expect_logic_error(Operation operation) {
    try {
        operation();
    } catch (const std::logic_error&) {
        return true;
    }
    return false;
}

/* {
  "責務": "expect_invalid_argument: 関数が std::invalid_argument を投げることを確かめる",
  "処理": [
    "1: 関数を実行する",
    "2: std::invalid_argument が投げられたら true を返す",
    "3: 投げられなければ false を返す"
  ],
  "引数": ["operation: 検査する処理"],
  "戻り値": "invalid_argument が投げられたか",
  "副作用": "なし",
  "エラー": "invalid_argument 以外の例外はそのまま伝播する"
}
*/
template <typename Operation> bool expect_invalid_argument(Operation operation) {
    try {
        operation();
    } catch (const std::invalid_argument&) {
        return true;
    }
    return false;
}

/* {
  "責務": "check_registration: 手法の設定 hash を持つ個体を共通 Registry に登録できることを確かめる",
  "処理": [
    "1: 例の制限と seed から3つの設定 hash を作り、設計書の例の値と規則に一致することを確かめる",
    "2: Participant に設定して ParticipantRegistry に登録する",
    "3: 保存形式を経て同じ個体を復元できることを確かめる",
    "4: 手法の設定が違えば search_config_hash だけが変わることを確かめる"
  ],
  "引数": ["なし"],
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "検証に失敗した場合は例外"
}
*/
void check_registration() {
    DecisionLimits limits;
    limits.time_limit_ms = 1000;
    limits.node_limit = 10000;
    const StrategyConfigHashes hashes = strategy_config_hashes(limits, {{"seed", "7"}});
    check(hashes.time_control_config_hash == "sha256:7957925584117861ed81213dfb5f37a2ec58d704be1fd1facfdfc9df3240ecf9",
          "time_control_config_hash が例の値と一致すること");
    check(hashes.orchestrator_config_hash == "sha256:44136fa355b3678a1146ad16f7e8649e94fb4fc21fe77e8310c060f61caaff8a",
          "orchestrator がない場合は空 config の hash になること");

    kadoka::best::Participant participant;
    participant.family = "random";
    participant.model_id = "random.uniform";
    participant.model_version = "1";
    participant.search_config_hash = hashes.search_config_hash;
    participant.orchestrator_config_hash = hashes.orchestrator_config_hash;
    participant.time_control_config_hash = hashes.time_control_config_hash;
    participant.id = kadoka::best::participant_id(participant);

    kadoka::best::ParticipantRegistry registry;
    registry.register_participant(participant);
    const auto restored = kadoka::best::deserialize_registry(kadoka::best::serialize_registry(registry));
    check(restored.find(participant.id) != nullptr, "登録した個体を復元できること");

    const StrategyConfigHashes other = strategy_config_hashes(limits, {{"seed", "8"}});
    check(other.search_config_hash != hashes.search_config_hash &&
              other.time_control_config_hash == hashes.time_control_config_hash,
          "手法の設定の違いは search_config_hash だけに出ること");
}

/* {
  "責務": "main: 契約の型検査、Strategy の差し替え、順位表の検査、Trainer の再開を確かめる",
  "処理": [
    "1: Nim で Greedy を先手にして、石数が 4 の倍数でなければ必ず勝つことを確かめる",
    "2: Random と Greedy を両方の手番で入れ替えても全局が終局し、結果が整合することを確かめる",
    "3: 同じ seed の RandomStrategy は同じ順位表を返すことを確かめる",
    "4: 契約違反の順位表が例外になることを確かめる",
    "5: ComputeBudget の中断要求を確かめる",
    "6: ToyTrainer の resume が train と一致することを確かめる",
    "7: 手法の設定 hash を持つ個体を共通 Registry に登録できることを確かめる"
  ],
  "引数": ["なし"],
  "戻り値": "成功なら 0、失敗なら 1",
  "副作用": "標準出力へ結果を表示する",
  "エラー": "検証に失敗した場合は標準エラーへ理由を出して 1 を返す"
}
*/
int main() {
    try {
        const NimAdapter game{};
        ComputeBudget budget;

        for (int stones = 1; stones <= 40; ++stones) {
            if (stones % 4 == 0)
                continue;
            GreedyStrategy greedy;
            RandomStrategy random(static_cast<std::uint64_t>(stones));
            const NimAdapter::State end = play(stones, greedy, random, budget, 100);
            check(game.outcome(end, 0) == 1.0, "先手の Greedy が 4 の倍数でない石数で勝つこと");
        }

        for (int stones = 1; stones <= 20; ++stones) {
            RandomStrategy random(static_cast<std::uint64_t>(100 + stones));
            GreedyStrategy greedy;
            const NimAdapter::State first_random = play(stones, random, greedy, budget, 100);
            const NimAdapter::State first_greedy = play(stones, greedy, random, budget, 100);
            check(game.is_terminal(first_random) && game.is_terminal(first_greedy),
                  "差し替えた両方の対局が終局すること");
            check(game.outcome(first_random, 0) + game.outcome(first_random, 1) == 1.0,
                  "勝敗の値が両視点で整合すること");
            check(game.outcome(first_greedy, 0) + game.outcome(first_greedy, 1) == 1.0,
                  "差し替え後の勝敗の値が両視点で整合すること");
        }

        const NimAdapter::Observation observation{10, 0};
        const std::vector<int> actions = game.legal_actions(observation);
        RandomStrategy seeded_a(7);
        RandomStrategy seeded_b(7);
        const auto ranked_a = seeded_a.rank(observation, actions, budget);
        const auto ranked_b = seeded_b.rank(observation, actions, budget);
        check(ranked_a.size() == ranked_b.size(), "同じ seed の順位表の件数が一致すること");
        for (std::size_t i = 0; i < ranked_a.size(); ++i)
            check(ranked_a[i].action == ranked_b[i].action && ranked_a[i].score == ranked_b[i].score,
                  "同じ seed の順位表が一致すること");

        BrokenStrategy duplicate(0);
        check(expect_logic_error([&] { select_action<NimAdapter>(duplicate, observation, actions, budget); }),
              "重複した手を検出すること");
        BrokenStrategy bad_confidence(1);
        check(expect_logic_error([&] { select_action<NimAdapter>(bad_confidence, observation, actions, budget); }),
              "範囲外の確信度を検出すること");
        const std::vector<int> empty_actions;
        GreedyStrategy greedy_for_empty;
        bool rejected_empty = false;
        try {
            select_action<NimAdapter>(greedy_for_empty, observation, empty_actions, budget);
        } catch (const std::invalid_argument&) {
            rejected_empty = true;
        }
        check(rejected_empty, "合法手が空なら拒否すること");

        std::atomic<bool> cancel{false};
        ComputeBudget cancellable;
        cancellable.cancel_flag = &cancel;
        check(!cancellable.cancelled(), "中断要求が無い時は中断扱いにならないこと");
        cancel.store(true);
        check(cancellable.cancelled(), "中断要求が出たら中断扱いになること");

        const ToyTrainer trainer;
        const ToyCheckpoint trained = trainer.train({1, 2, 3}, budget);
        check(trained == ToyCheckpoint{6, 3}, "train が合計と件数を求めること");
        const ToyCheckpoint resumed = trainer.resume(trained, {4}, budget);
        check(resumed == trainer.train({1, 2, 3, 4}, budget), "resume が train の全データ学習と一致すること");

        DecisionLimits limits;
        limits.time_limit_ms = 1000;
        limits.node_limit = 10000;
        check(canonical_config_json(limits_config_map(limits)) ==
                  R"({"limits.node_limit":"10000","limits.time_limit_ms":"1000"})",
              "制限の正規化 JSON がキーの辞書順で一致すること");
        check(canonical_config_json(limits_config_map(DecisionLimits{})) == "{}",
              "未指定の制限は設定 hash の入力に含まれないこと");
        DecisionLimits zero_limits;
        zero_limits.depth_limit = 0;
        check(canonical_config_json(limits_config_map(zero_limits)) == R"({"limits.depth_limit":"0"})",
              "0 の制限は \"0\" と書くこと");
        DecisionLimits negative_time;
        negative_time.time_limit_ms = -1;
        check(expect_invalid_argument([&] { limits_config_map(negative_time); }), "負の時間を拒否すること");
        const std::map<std::string, std::string> reserved{{"limits.depth_limit", "3"}};
        check(expect_invalid_argument([&] { search_config_map(limits, reserved); }),
              "手法の設定で limits. のキーを拒否すること");
        const std::map<std::string, std::string> settings{{"seed", "7"}};
        check(canonical_config_json(search_config_map(limits, settings)) ==
                  R"({"limits.node_limit":"10000","limits.time_limit_ms":"1000","seed":"7"})",
              "search の入力に制限と手法の設定を合わせること");
        check(canonical_config_json({{"quote\"key", "back\\slash\n"}}) == R"({"quote\"key":"back\\slash\u000a"})",
              "JSON の文字列を escape すること");
        check(kadoka::best::compute_config_hash(limits_config_map(limits)) ==
                  "sha256:7957925584117861ed81213dfb5f37a2ec58d704be1fd1facfdfc9df3240ecf9",
              "時間制御の hash が GAME_AI_CONTRACT_V1 の例と一致すること");
        check(kadoka::best::compute_config_hash({}) ==
                  "sha256:44136fa355b3678a1146ad16f7e8649e94fb4fc21fe77e8310c060f61caaff8a",
              "orchestrator が無い時の空 config の hash が一致すること");

        const HighCardAdapter cards{};
        HighCardAdapter::State deal;
        check(validate_chance_outcomes(cards.chance_outcomes(deal)) == 3, "最初の配布は重みの合計が 3 であること");
        deal = cards.apply_chance(deal, 2);
        check(validate_chance_outcomes(cards.chance_outcomes(deal)) == 2, "次の配布は残り2枚であること");
        check(cards.legal_actions(deal).empty(), "chance node では合法手が空であること");
        deal = cards.apply_chance(deal, 0);
        check(cards.chance_outcomes(deal).empty(), "配布後は chance node でないこと");
        using Outcomes = std::vector<ChanceOutcome<int>>;
        check(expect_logic_error([] { validate_chance_outcomes(Outcomes{}); }), "空の事象を拒否すること");
        check(expect_logic_error([] { validate_chance_outcomes(Outcomes{{0, 0}}); }), "重み 0 を拒否すること");
        check(expect_logic_error([] { validate_chance_outcomes(Outcomes{{0, 1}, {0, 1}}); }),
              "重複した事象を拒否すること");
        check(expect_logic_error(
                  [] { validate_chance_outcomes(Outcomes{{0, std::numeric_limits<std::uint64_t>::max()}, {1, 1}}); }),
              "重みの合計の超過を拒否すること");

        const HighCardAdapter::Observation seen = cards.observe(deal, 0);
        std::array<bool, 3> sampled{};
        for (std::uint64_t seed = 0; seed < 2; ++seed) {
            const HighCardAdapter::State world = sample_consistent_state(cards, seen, 0, seed);
            sampled[static_cast<std::size_t>(world.cards[1])] = true;
            check(sample_consistent_state(cards, seen, 0, seed).cards == world.cards, "同じ seed の抽出が一致すること");
        }
        check(!sampled[2] && sampled[0] && sampled[1], "自分の札を除く札だけが相手の札になること");
        check(expect_logic_error([&] { sample_consistent_state(cards, seen, 1, 0); }),
              "観測と矛盾する抽出を拒否すること");

        FixedEvaluator valid_evaluator{{0.25, 0.5}};
        check(checked_evaluation<NimAdapter>(valid_evaluator, observation, budget).value == 0.25,
              "有効な評価を返すこと");
        FixedEvaluator nan_evaluator{{std::numeric_limits<double>::quiet_NaN(), std::nullopt}};
        check(expect_logic_error([&] { checked_evaluation<NimAdapter>(nan_evaluator, observation, budget); }),
              "有限でない評価値を拒否すること");
        FixedEvaluator over_evaluator{{0.0, 1.5}};
        check(expect_logic_error([&] { checked_evaluation<NimAdapter>(over_evaluator, observation, budget); }),
              "範囲外の評価の確信度を拒否すること");

        GreedyStrategy routed_greedy;
        BrokenStrategy routed_broken(0);
        FixedRouter router{0};
        RoutedOrchestrator<NimAdapter, FixedRouter, GreedyStrategy, BrokenStrategy> orchestrator(router, routed_greedy,
                                                                                                 routed_broken);
        check(select_action<NimAdapter>(orchestrator, observation, actions, budget) == 2,
              "番号 0 の Strategy の手を選ぶこと");
        router.selected = 1;
        check(expect_logic_error([&] { select_action<NimAdapter>(orchestrator, observation, actions, budget); }),
              "番号 1 の Strategy の順位表を使うこと");
        router.selected = 2;
        check(expect_logic_error([&] { orchestrator.rank(observation, actions, budget); }),
              "範囲外の番号を拒否すること");

        check_registration();
    } catch (const std::exception& error) {
        std::cerr << "game_ai_contract_test: " << error.what() << '\n';
        return 1;
    }
    std::cout << "game_ai_contract_test: OK\n";
    return 0;
}
