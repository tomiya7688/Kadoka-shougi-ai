#include "kadoka/imagination/imagination_rollout.hpp"

#include <cmath>
#include <limits>
#include <stdexcept>
#include <string>
#include <utility>

namespace kadoka::imagination {

namespace {

/* {
  "責務": "数値が有限かを確かめ、有限でなければ例外にする",
  "引数": {
    "value": "検査する値",
    "name": "エラー文に出す名前"
  },
  "戻り値": "なし",
  "エラー": "有限でない時は std::invalid_argument",
  "副作用": "なし"
} */
void require_finite(double value, const char* name) {
    if (!std::isfinite(value)) {
        throw std::invalid_argument(std::string(name) + " は有限な値でなければなりません");
    }
}

/* {
  "責務": "世界モデルの3つの関数が設定されているかを確かめる",
  "引数": {
    "model": "検査する世界モデル"
  },
  "戻り値": "なし",
  "エラー": "未設定の関数があれば std::invalid_argument",
  "副作用": "なし"
} */
void require_model(const WorldModel& model) {
    if (!model.step || !model.reward || !model.terminal) {
        throw std::invalid_argument("WorldModel の step・reward・terminal は全て設定が必要です");
    }
}

/* {
  "責務": "想像ロールアウトの条件（割引率）が有効かを確かめる",
  "引数": {
    "config": "検査する条件"
  },
  "戻り値": "なし",
  "エラー": "割引率が [0, 1] の外、または有限でない時は std::invalid_argument",
  "副作用": "なし"
} */
void require_config(const RolloutConfig& config) {
    require_finite(config.discount, "discount");
    if (config.discount < 0.0 || config.discount > 1.0) {
        throw std::invalid_argument("discount は [0, 1] の範囲でなければなりません");
    }
}

} // namespace

/* {
  "責務": "行動の種類数と地平線から、全ての行動列を辞書順で列挙する",
  "処理": [
    "行動数^地平線の総数を検査し、上限を超えれば拒否する",
    "各行動列を辞書順で列に加える"
  ],
  "引数": {
    "num_actions": "行動の種類数。1以上",
    "horizon": "行動列の長さ。1以上",
    "max_sequences": "列挙する総数の上限"
  },
  "戻り値": "全ての行動列（各要素は horizon 個の行動）",
  "副作用": "なし",
  "エラー": "num_actions か horizon が 0、または総数が max_sequences を超える時は std::invalid_argument",
  "補足": "総数は行動数の累乗なので、総数の計算で溢れないよう段階的に検査する"
} */
std::vector<std::vector<std::size_t>> enumerate_action_sequences(std::size_t num_actions, std::size_t horizon,
                                                                 std::size_t max_sequences) {
    if (num_actions == 0 || horizon == 0) {
        throw std::invalid_argument("num_actions と horizon は 1 以上でなければなりません");
    }
    // 総数を段階的に掛け、上限を超える前に拒否する（溢れ防止）。
    std::size_t total = 1;
    for (std::size_t step = 0; step < horizon; ++step) {
        if (total > max_sequences / num_actions) {
            throw std::invalid_argument("行動列の総数が max_sequences を超えます");
        }
        total *= num_actions;
    }

    std::vector<std::vector<std::size_t>> sequences;
    sequences.reserve(total);
    // 各桁を行動番号とみなし、最後の桁から繰り上がる辞書順の列挙にする。
    std::vector<std::size_t> current(horizon, 0);
    for (std::size_t index = 0; index < total; ++index) {
        sequences.push_back(current);
        for (std::size_t digit = horizon; digit-- > 0;) {
            if (++current[digit] < num_actions) {
                break;
            }
            current[digit] = 0;
        }
    }
    return sequences;
}

/* {
  "責務": "1つの行動列を世界モデルの中で想像し、割引報酬の合計を求める",
  "処理": [
    "各ステップで遷移し、報酬を生存確率と割引係数で重み付けして加える",
    "終端確率で生存確率を減らし、生存確率が0になれば打ち切る"
  ],
  "引数": {
    "model": "遷移・報酬・終端の関数",
    "start": "想像を始める潜在状態",
    "actions": "行動の列",
    "config": "割引率と地平線の条件"
  },
  "戻り値": "割引合計・生存確率・使ったステップ数",
  "副作用": "なし",
  "エラー": "model の関数が未設定、割引率が範囲外、終端確率が [0, 1] の外、または報酬・終端が有限でない時は std::invalid_argument",
  "補足": "終端に当たった後の報酬は数えない（生存確率で重み付けするため）"
} */
ImaginedReturn imagine_sequence(const WorldModel& model, const Latent& start, const std::vector<std::size_t>& actions,
                                const RolloutConfig& config) {
    require_model(model);
    require_config(config);
    if (actions.size() > config.horizon) {
        throw std::invalid_argument("行動列の長さが horizon を超えています");
    }

    ImaginedReturn result;
    Latent state = start;
    double discount_factor = 1.0;
    for (std::size_t index = 0; index < actions.size(); ++index) {
        // 1ステップ先の潜在状態を世界モデルで想像する。
        state = model.step(state, actions[index]);
        const double reward = model.reward(state);
        const double end_probability = model.terminal(state);
        require_finite(reward, "reward");
        require_finite(end_probability, "terminal");
        if (end_probability < 0.0 || end_probability > 1.0) {
            throw std::invalid_argument("terminal は [0, 1] の範囲でなければなりません");
        }

        // 生存している確率で報酬を重み付けして、割引して加える。
        result.total_return += result.survival * discount_factor * reward;
        // 終端に当たる確率の分だけ生存確率を減らす。
        result.survival *= (1.0 - end_probability);
        discount_factor *= config.discount;
        ++result.steps_used;
        // 生存確率が0になったら以降の報酬は数えないので打ち切る。
        if (result.survival <= 0.0) {
            break;
        }
    }
    return result;
}

/* {
  "責務": "全ての行動列を想像し、割引合計が最大の行動列を最善計画として選ぶ",
  "処理": [
    "行動数と地平線から行動列を列挙する",
    "各行動列を想像し、割引合計が最大のものを選ぶ",
    "同点は辞書順で先頭の行動列を選ぶ（決定的な結果にするため）"
  ],
  "引数": {
    "model": "遷移・報酬・終端の関数",
    "start": "想像を始める潜在状態",
    "num_actions": "行動の種類数。1以上",
    "config": "割引率・地平線・列挙の上限"
  },
  "戻り値": "最善の行動列とその割引合計、評価した数",
  "副作用": "なし",
  "エラー": "enumerate_action_sequences と imagine_sequence の条件に従う",
  "補足": "列挙は全探索なので小さい地平線と行動数の検証用。大きい場合の近似（ビーム・サンプリング）は後続の #226 作業とする"
} */
ImaginationPlan plan_best_sequence(const WorldModel& model, const Latent& start, std::size_t num_actions,
                                   const RolloutConfig& config) {
    require_model(model);
    require_config(config);
    const std::vector<std::vector<std::size_t>> sequences =
        enumerate_action_sequences(num_actions, config.horizon, config.max_sequences);

    ImaginationPlan plan;
    plan.value = -std::numeric_limits<double>::infinity();
    for (const std::vector<std::size_t>& sequence : sequences) {
        const double value = imagine_sequence(model, start, sequence, config).total_return;
        ++plan.evaluated;
        // 厳密に大きい時だけ置き換えるので、同点は先に列挙された（辞書順で先頭の）行動列が残る。
        if (value > plan.value) {
            plan.value = value;
            plan.actions = sequence;
        }
    }
    return plan;
}

} // namespace kadoka::imagination
