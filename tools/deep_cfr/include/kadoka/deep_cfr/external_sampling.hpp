#pragma once

/* {"責務": "Deep CFR の反復学習で使う external sampling の traversal を提供する。traverser の手は全合法手を展開し、相手と chance の手は方策から抽出する。advantage と方策の教師を reservoir へ追加する", "依存": ["regret_matching.hpp", "reservoir_buffer.hpp", "標準ライブラリのみ。ゲームの型には依存しない（Game は呼び出し側が与える）"], "補足": ["Game の契約（呼び出し側が実装する）: 型 State と Key、action_count・is_terminal・payoff・is_chance・chance_probabilities・apply_chance・current_player・infoset_key・legal_actions・apply_action", "この枠は #230 の試験用である。Game Adapter（#208）と traversal 方式（#229）が確定するまで、本体の契約として固定しない"]} */

#include "kadoka/deep_cfr/regret_matching.hpp"
#include "kadoka/deep_cfr/reservoir_buffer.hpp"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <random>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace kadoka::deep_cfr {

/* {"責務": "AdvantageSample<Key>: traverser の1情報集合で得た advantage（手ごとの後悔の教師）を表す", "フィールド": {"infoset": "情報集合のキー", "iteration": "反復番号（線形 CFR の重み t）", "advantages": "手ごとの advantage。非合法の手は0", "legal": "手ごとの合法性"}} */
template <typename Key> struct AdvantageSample {
    Key infoset;
    std::size_t iteration;
    std::vector<double> advantages;
    std::vector<bool> legal;
};

/* {"責務": "StrategySample<Key>: 相手の情報集合で使った方策（平均方策の教師）を表す", "フィールド": {"infoset": "情報集合のキー", "iteration": "反復番号（線形 CFR の重み t）", "strategy": "手ごとの確率。合計は1、非合法の手は0", "legal": "手ごとの合法性"}} */
template <typename Key> struct StrategySample {
    Key infoset;
    std::size_t iteration;
    std::vector<double> strategy;
    std::vector<bool> legal;
};

namespace detail {

/* {"責務": "確率の列が抽出に使える（空でなく、0以上の有限値で、合計が正）ことを確かめる", "処理": ["空なら例外を送出する", "各値が0以上の有限値か確かめる", "合計が正か確かめる"], "引数": {"probabilities": "確率の列", "where": "例外メッセージに付ける呼び出し箇所"}, "戻り値": [], "エラー": {"invalid_argument": "空、負・非有限の値、合計が0以下"}} */
inline void require_distribution(const std::vector<double>& probabilities, const char* where) {
    if (probabilities.empty())
        throw std::invalid_argument(std::string(where) + ": 確率の列が空です");
    double sum = 0.0;
    for (const double p : probabilities) {
        if (!std::isfinite(p) || p < 0.0)
            throw std::invalid_argument(std::string(where) + ": 確率は0以上の有限値が必要です");
        sum += p;
    }
    if (sum <= 0.0)
        throw std::invalid_argument(std::string(where) + ": 確率の合計が正である必要があります");
}

}

/* {"責務": "ExternalSamplingTraversal<Game>: external sampling で反復の traversal を行い、advantage と方策の教師を reservoir へ追加する", "フィールド": {"game_": "ゲームの参照（Game の契約を満たすこと）", "model_": "情報集合と合法性から手ごとの advantage を返す関数（Deep CFR では advantage network）", "advantage_memory_": "advantage の教師の reservoir", "strategy_memory_": "方策の教師の reservoir", "rng_": "相手と chance の手の抽出に使う乱数生成器（seed で再現する）"}, "処理": ["traverser の手は全合法手を再帰で展開し、その値の期待値を advantage として記録する", "相手の手は regret matching の方策から1手抽出し、方策を記録する", "chance は chance_probabilities に従って抽出する"], "補足": ["外部サンプリングでは到達確率（reach probability）を教師の重みに使わない。相手と chance を確率どおりに抽出するため、重みは1とみなせる", "モデルの更新と学習の回し方は呼び出し側の責務である"]} */
template <typename Game> class ExternalSamplingTraversal {
  public:
    using State = typename Game::State;
    using Key = typename Game::Key;
    using AdvantageModel = std::function<std::vector<double>(const Key&, const std::vector<bool>&)>;

    /* {"責務": "ゲーム・モデル・2つの reservoir・seed を受け取り、traversal を作る", "処理": ["モデルが空なら例外を送出する", "参照と乱数生成器を保持する"], "引数": {"game": "ゲーム（Game の契約を満たす）", "model": "手ごとの advantage を返す関数", "advantage_memory": "advantage の教師の reservoir", "strategy_memory": "方策の教師の reservoir", "seed": "乱数seed"}, "戻り値": {"traversal": "作成された traversal"}, "エラー": {"invalid_argument": "model が空"}} */
    ExternalSamplingTraversal(const Game& game, AdvantageModel model,
                              ReservoirBuffer<AdvantageSample<Key>>& advantage_memory,
                              ReservoirBuffer<StrategySample<Key>>& strategy_memory, std::uint64_t seed)
        : game_(game), model_(std::move(model)), advantage_memory_(advantage_memory),
          strategy_memory_(strategy_memory), rng_(seed) {
        if (!model_)
            throw std::invalid_argument("ExternalSamplingTraversal: model が空です");
    }

    /* {"責務": "1つの状態から traverser の視点で再帰的に価値を求め、教師を追加する", "処理": ["終端なら traverser の利得を返す", "chance なら確率に従って1手抽出して進める", "モデルと regret matching で方策を求める", "traverser の手なら全合法手の価値を求め、手ごとの後悔（価値差）を advantage として追加し、期待値を返す", "相手の手なら方策から1手抽出し、方策を strategy として追加して進める"], "引数": {"state": "現在の状態", "traverser": "価値を求めるプレイヤー（0始まり）", "iteration": "反復番号（重み t）"}, "戻り値": {"value": "traverser から見た期待利得"}, "エラー": {"invalid_argument": "合法手の長さが action_count と一致しない、確率や advantage が不正"}} */
    double traverse(const State& state, int traverser, std::size_t iteration) {
        if (game_.is_terminal(state))
            return game_.payoff(state, traverser);

        if (game_.is_chance(state)) {
            const std::vector<double> probabilities = game_.chance_probabilities(state);
            detail::require_distribution(probabilities, "ExternalSamplingTraversal(chance)");
            std::discrete_distribution<std::size_t> dist(probabilities.begin(), probabilities.end());
            return traverse(game_.apply_chance(state, dist(rng_)), traverser, iteration);
        }

        const int player = game_.current_player(state);
        const std::vector<bool> legal = game_.legal_actions(state);
        if (legal.size() != game_.action_count())
            throw std::invalid_argument("ExternalSamplingTraversal: 合法手の長さが action_count と一致しません");

        const Key key = game_.infoset_key(state, player);
        const std::vector<double> advantages = model_(key, legal);
        const std::vector<double> strategy = regret_matching(advantages, legal);

        if (player == traverser) {
            /* traverser は全合法手を展開し、手ごとの価値から後悔を求める */
            std::vector<double> action_values(legal.size(), 0.0);
            double node_value = 0.0;
            for (std::size_t action = 0; action < legal.size(); ++action) {
                if (!legal[action])
                    continue;
                action_values[action] = traverse(game_.apply_action(state, action), traverser, iteration);
                node_value += strategy[action] * action_values[action];
            }
            std::vector<double> regrets(legal.size(), 0.0);
            for (std::size_t action = 0; action < legal.size(); ++action) {
                if (legal[action])
                    regrets[action] = action_values[action] - node_value;
            }
            advantage_memory_.add(AdvantageSample<Key>{key, iteration, std::move(regrets), legal});
            return node_value;
        }

        /* 相手は方策から1手抽出し、その方策を教師として残す */
        strategy_memory_.add(StrategySample<Key>{key, iteration, strategy, legal});
        std::discrete_distribution<std::size_t> dist(strategy.begin(), strategy.end());
        return traverse(game_.apply_action(state, dist(rng_)), traverser, iteration);
    }

    /* {"責務": "1反復として、全プレイヤーを traverser にして traversal を1回ずつ行う", "処理": ["プレイヤーごとに traverse を呼ぶ"], "引数": {"root": "開始状態", "iteration": "反復番号（重み t）", "player_count": "プレイヤー数（1以上）"}, "戻り値": [], "エラー": {"invalid_argument": "player_count が0"}} */
    void run_iteration(const State& root, std::size_t iteration, int player_count) {
        if (player_count < 1)
            throw std::invalid_argument("ExternalSamplingTraversal: player_count は1以上が必要です");
        for (int player = 0; player < player_count; ++player)
            traverse(root, player, iteration);
    }

  private:
    const Game& game_;
    AdvantageModel model_;
    ReservoirBuffer<AdvantageSample<Key>>& advantage_memory_;
    ReservoirBuffer<StrategySample<Key>>& strategy_memory_;
    std::mt19937_64 rng_;
};

}
