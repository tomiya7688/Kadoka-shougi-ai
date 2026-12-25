#pragma once

// 系統別の学習器の更新式（TD(0)、n-step 時間差、方策勾配）の純粋ロジック。Issue #211。
// 学習の本体（実データでの学習）は学習基盤の Issue に依存するため含めない。ここは数式だけを持つ。
// 割引率・学習率などの値は呼び出し側が渡す。この層は既定値を持たない。
// 仕様と仮の値の扱いは doc/training/TRAINER_CONTRACT_V1.md の「系統別の更新式（#211）」を参照する。

#include <cmath>
#include <cstddef>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

namespace kadoka::ai_technique {

/*
{
  "責務": { "require_finite": "数値が有限であることを検査する共通の関数" },
  "処理": ["NaN と無限大を std::invalid_argument で拒否する"],
  "引数": { "value": "検査する値", "name": "エラー文に入れる引数名" },
  "戻り値": "なし（違反時は例外）",
  "エラー": { "std::invalid_argument": "値が有限でない" }
}
*/
inline void require_finite(double value, const char* name) {
    if (!std::isfinite(value)) {
        throw std::invalid_argument(std::string(name) + " must be finite");
    }
}

/*
{
  "責務": { "require_discount": "割引率が [0, 1] の有限値であることを検査する" },
  "処理": ["有限でない、または 0 未満・1 より大きい値を拒否する"],
  "引数": { "discount": "割引率" },
  "戻り値": "なし（違反時は例外）",
  "エラー": { "std::invalid_argument": "割引率が [0, 1] の外、または有限でない" }
}
*/
inline void require_discount(double discount) {
    require_finite(discount, "discount");
    if (discount < 0.0 || discount > 1.0) {
        throw std::invalid_argument("discount must be in [0, 1]");
    }
}

/*
{
  "責務": { "require_step_size": "学習率（ステップ幅）が (0, 1] の有限値であることを検査する" },
  "処理": ["有限でない、0 以下、1 より大きい値を拒否する"],
  "引数": { "step_size": "学習率。既定値は持たない（呼び出し側が指定する）" },
  "戻り値": "なし（違反時は例外）",
  "エラー": { "std::invalid_argument": "学習率が (0, 1] の外、または有限でない" }
}
*/
inline void require_step_size(double step_size) {
    require_finite(step_size, "step_size");
    if (step_size <= 0.0 || step_size > 1.0) {
        throw std::invalid_argument("step_size must be in (0, 1]");
    }
}

/*
{
  "責務": { "td0_target": "TD(0) の教師値（1 手先の報酬と次局面の評価の和）を求める" },
  "処理": ["target = reward + discount * next_value を返す"],
  "引数": {
    "reward": "この手で得た報酬（有限）",
    "next_value": "次局面の評価値（有限）",
    "discount": "割引率。[0, 1]。既定値は持たない（呼び出し側が指定する）"
  },
  "戻り値": { "target": "TD(0) の教師値" },
  "エラー": { "std::invalid_argument": "報酬・評価が有限でない、または割引率が範囲外" }
}
*/
inline double td0_target(double reward, double next_value, double discount) {
    require_finite(reward, "reward");
    require_finite(next_value, "next_value");
    require_discount(discount);
    return reward + discount * next_value;
}

/*
{
  "責務": { "td0_update": "TD(0) の更新で、現在の評価値を教師値へ近づけた新しい評価値を求める" },
  "処理": ["value' = value + step_size * (target - value) を返す"],
  "引数": {
    "value": "現在の評価値（有限）",
    "target": "教師値。td0_target で作る（有限）",
    "step_size": "学習率。(0, 1]。既定値は持たない（呼び出し側が指定する）"
  },
  "戻り値": { "value": "更新後の評価値" },
  "エラー": { "std::invalid_argument": "値・教師値が有限でない、または学習率が範囲外" }
}
*/
inline double td0_update(double value, double target, double step_size) {
    require_finite(value, "value");
    require_finite(target, "target");
    require_step_size(step_size);
    return value + step_size * (target - value);
}

/*
{
  "責務": { "n_step_return": "n 手先までの報酬の割引和と、最後の局面の評価の割引値から n-step の教師値を求める" },
  "処理": [
    "G = sum_k discount^k * rewards[k] + discount^n * bootstrap_value を返す（n = rewards.size()）"
  ],
  "引数": {
    "rewards": "各手の報酬の列（空は不可。各要素は有限）",
    "bootstrap_value": "n 手先の局面の評価値（有限）",
    "discount": "割引率。[0, 1]。既定値は持たない（呼び出し側が指定する）"
  },
  "戻り値": { "target": "n-step の教師値" },
  "エラー": { "std::invalid_argument": "報酬の列が空、要素・評価が有限でない、または割引率が範囲外" }
}
*/
inline double n_step_return(std::span<const double> rewards, double bootstrap_value, double discount) {
    if (rewards.empty()) {
        throw std::invalid_argument("rewards must not be empty");
    }
    for (const double reward : rewards) {
        require_finite(reward, "reward");
    }
    require_finite(bootstrap_value, "bootstrap_value");
    require_discount(discount);
    double total = 0.0;
    double weight = 1.0;
    for (const double reward : rewards) {
        total += weight * reward;
        weight *= discount;
    }
    // weight は discount^n になっている。
    return total + weight * bootstrap_value;
}

/*
{
  "責務": { "softmax": "論理値（logit）の列を確率の列へ変換する" },
  "処理": [
    "最大値を引いてから指数を取り、和で割る（オーバーフローを避ける）",
    "各確率は [0, 1] で、和は 1"
  ],
  "引数": { "logits": "論理値の列。空は不可。各要素は有限" },
  "戻り値": { "probabilities": "確率の列（logits と同じ長さ）" },
  "エラー": { "std::invalid_argument": "列が空、または要素が有限でない" }
}
*/
inline std::vector<double> softmax(std::span<const double> logits) {
    if (logits.empty()) {
        throw std::invalid_argument("logits must not be empty");
    }
    double maximum = logits[0];
    for (const double logit : logits) {
        require_finite(logit, "logit");
        if (logit > maximum) {
            maximum = logit;
        }
    }
    std::vector<double> probabilities;
    probabilities.reserve(logits.size());
    double sum = 0.0;
    for (const double logit : logits) {
        const double e = std::exp(logit - maximum);
        probabilities.push_back(e);
        sum += e;
    }
    for (double& probability : probabilities) {
        probability /= sum;
    }
    return probabilities;
}

/*
{
  "責務": { "reinforce_logit_update": "方策勾配（REINFORCE）で、選んだ手の論理値を有利な方向へ動かした新しい論理値を求める" },
  "処理": [
    "確率 p = softmax(logits) を求める",
    "logits'[i] = logits[i] + learning_rate * advantage * (1[i == action] - p[i]) を返す",
    "log p[action] の論理値に対する勾配が (1[i == action] - p[i]) であることに基づく"
  ],
  "引数": {
    "logits": "現在の論理値の列（空は不可。各要素は有限）",
    "action": "選んだ手の添字（logits の範囲内）",
    "advantage": "行動の有利さ（報酬から基準を引いた値。有限）",
    "learning_rate": "学習率。正の有限値。既定値は持たない（呼び出し側が指定する）"
  },
  "戻り値": { "logits": "更新後の論理値の列（同じ長さ）" },
  "エラー": { "std::invalid_argument": "列が空、添字が範囲外、有利さ・学習率が不正" }
}
*/
inline std::vector<double> reinforce_logit_update(std::span<const double> logits, std::size_t action, double advantage,
                                                  double learning_rate) {
    if (action >= logits.size()) {
        throw std::invalid_argument("action is out of range");
    }
    require_finite(advantage, "advantage");
    require_finite(learning_rate, "learning_rate");
    if (learning_rate <= 0.0) {
        throw std::invalid_argument("learning_rate must be positive");
    }
    const std::vector<double> probabilities = softmax(logits);
    std::vector<double> updated(logits.begin(), logits.end());
    for (std::size_t i = 0; i < updated.size(); ++i) {
        const double indicator = (i == action) ? 1.0 : 0.0;
        updated[i] += learning_rate * advantage * (indicator - probabilities[i]);
    }
    return updated;
}

/*
{
  "責務": { "require_weight": "重み（学習の強さの係数）が 0 以上の有限値であることを検査する" },
  "処理": ["有限でない、または負の値を std::invalid_argument で拒否する"],
  "引数": { "weight": "検査する重み", "name": "エラー文に入れる引数名" },
  "戻り値": "なし（違反時は例外）",
  "エラー": { "std::invalid_argument": "重みが負、または有限でない" }
}
*/
inline void require_weight(double weight, const char* name) {
    require_finite(weight, name);
    if (weight < 0.0) {
        throw std::invalid_argument(std::string(name) + " must be non-negative");
    }
}

/*
{
  "責務": { "weighted_td0_update": "重み付きの TD(0) 更新。出所の強さ・確からしさ（teacher_weight）を学習の強さに掛ける" },
  "処理": ["value' = value + step_size * weight * (target - value) を返す", "weight が 0 なら値は変わらない"],
  "引数": {
    "value": "現在の評価値（有限）",
    "target": "教師値（有限）",
    "step_size": "学習率。(0, 1]。既定値は持たない",
    "weight": "教師値の重み。[0, 1]。例: source_strength × confidence（どちらも [0, 1]）"
  },
  "戻り値": { "value": "更新後の評価値" },
  "エラー": { "std::invalid_argument": "値・教師値が有限でない、学習率が範囲外、重みが [0, 1] の外" }
}
*/
inline double weighted_td0_update(double value, double target, double step_size, double weight) {
    require_step_size(step_size);
    require_finite(weight, "weight");
    if (weight < 0.0 || weight > 1.0) {
        throw std::invalid_argument("weight must be in [0, 1]");
    }
    if (weight == 0.0) {
        require_finite(value, "value");
        require_finite(target, "target");
        return value;
    }
    return td0_update(value, target, step_size * weight);
}

/*
{
  "責務": { "td_lambda_targets": "TD(lambda) の教師値を後ろ向きの再帰で求める" },
  "処理": [
    "G[n] = values[n]（末端の評価）から始める",
    "G[t] = rewards[t] + discount * ((1 - lambda) * values[t + 1] + lambda * G[t + 1]) を t = n-1 から 0 まで計算する",
    "lambda = 0 なら TD(0)、lambda = 1 なら割引収益になる"
  ],
  "引数": {
    "rewards": "各手の報酬（長さ n。有限）",
    "values": "局面ごとの評価（長さ n + 1。末端を含む。有限）",
    "discount": "割引率。[0, 1]",
    "lambda": "TD(lambda) の lambda。[0, 1]"
  },
  "戻り値": { "targets": "各手の教師値（長さ n）" },
  "エラー": { "std::invalid_argument": "報酬が空、values の長さが n + 1 でない、値・割引・lambda が範囲外" }
}
*/
inline std::vector<double> td_lambda_targets(std::span<const double> rewards, std::span<const double> values,
                                             double discount, double lambda) {
    if (rewards.empty()) {
        throw std::invalid_argument("rewards must not be empty");
    }
    if (values.size() != rewards.size() + 1) {
        throw std::invalid_argument("values must have one more element than rewards");
    }
    for (const double reward : rewards) {
        require_finite(reward, "reward");
    }
    for (const double value : values) {
        require_finite(value, "value");
    }
    require_discount(discount);
    require_finite(lambda, "lambda");
    if (lambda < 0.0 || lambda > 1.0) {
        throw std::invalid_argument("lambda must be in [0, 1]");
    }
    const std::size_t n = rewards.size();
    std::vector<double> targets(n);
    double next = values[n];
    for (std::size_t i = n; i-- > 0;) {
        next = rewards[i] + discount * ((1.0 - lambda) * values[i + 1] + lambda * next);
        targets[i] = next;
    }
    return targets;
}

/*
{
  "責務": { "td_lambda_trace_step": "表形式の TD(lambda)（累積の適格度トレース）で1手ぶんの逐次更新を行う" },
  "処理": [
    "delta = reward + discount * next_value - values[state] を、更新前の評価から求める",
    "traces[state] に 1 を加える（今の局面を累積トレースに載せる）",
    "全状態 s について values[s] += step_size * delta * traces[s] を行う",
    "全状態 s について traces[s] *= discount * lambda で減衰させる",
    "lambda = 0 なら TD(0) の更新（今の局面だけが変わる）になる"
  ],
  "引数": {
    "values": "状態ごとの評価値（更新される。有限）",
    "traces": "状態ごとの適格度（更新される。有限で 0 以上。values と同じ長さ）",
    "state": "今の局面の添字（values の範囲内）",
    "reward": "この手で得た報酬（有限）",
    "next_value": "次局面の評価値（有限。終局なら 0 を渡す）",
    "discount": "割引率。[0, 1]。既定値は持たない（呼び出し側が指定する）",
    "lambda": "TD(lambda) の lambda。[0, 1]",
    "step_size": "学習率。(0, 1]。既定値は持たない（呼び出し側が指定する）"
  },
  "戻り値": { "td_error": "今回の TD 誤差 delta（更新前の評価から求めた値）" },
  "副作用": "values と traces を in-place で更新する。検査で例外となった場合は変更しない",
  "エラー": { "std::invalid_argument": "長さが違う、添字が範囲外、値・割引・lambda・学習率が範囲外、traces に負の値がある" }
}
*/
inline double td_lambda_trace_step(std::span<double> values, std::span<double> traces, std::size_t state, double reward,
                                   double next_value, double discount, double lambda, double step_size) {
    if (values.size() != traces.size()) {
        throw std::invalid_argument("traces must have the same size as values");
    }
    if (state >= values.size()) {
        throw std::invalid_argument("state is out of range");
    }
    for (const double value : values) {
        require_finite(value, "value");
    }
    for (const double trace : traces) {
        require_finite(trace, "trace");
        if (trace < 0.0) {
            throw std::invalid_argument("trace must not be negative");
        }
    }
    require_finite(reward, "reward");
    require_finite(next_value, "next_value");
    require_discount(discount);
    require_finite(lambda, "lambda");
    if (lambda < 0.0 || lambda > 1.0) {
        throw std::invalid_argument("lambda must be in [0, 1]");
    }
    require_step_size(step_size);

    // 更新前の評価から TD 誤差を求める。以降の更新で values[state] は変わる。
    const double delta = reward + discount * next_value - values[state];
    traces[state] += 1.0;
    for (std::size_t s = 0; s < values.size(); ++s) {
        values[s] += step_size * delta * traces[s];
        traces[s] *= discount * lambda;
    }
    return delta;
}

/*
{
  "責務": { "q_learning_target":"Q 学習の教師値（報酬と次局面の行動価値の最大値の割引和）を求める" },
  "処理": ["target = reward + discount * max(next_q_values) を返す"],
  "引数": {
    "reward": "報酬（有限）",
    "next_q_values": "次局面で合法な各手の行動価値（空は不可。有限）",
    "discount": "割引率。[0, 1]"
  },
  "戻り値": { "target": "Q 学習の教師値" },
  "エラー": { "std::invalid_argument": "行動価値の列が空、値が有限でない、割引率が範囲外" }
}
*/
inline double q_learning_target(double reward, std::span<const double> next_q_values, double discount) {
    if (next_q_values.empty()) {
        throw std::invalid_argument("next_q_values must not be empty");
    }
    require_finite(reward, "reward");
    double best = next_q_values[0];
    for (const double q : next_q_values) {
        require_finite(q, "q value");
        if (q > best) {
            best = q;
        }
    }
    return td0_target(reward, best, discount);
}

/*
{
  "責務": { "advantage_weight": "オフライン RL の advantage 重み（exp(advantage / beta) を上限付きで）を求める" },
  "処理": ["w = min(exp(advantage / beta), max_weight) を返す", "advantage が大きいほど重みは大きく、上限で打ち切る"],
  "引数": {
    "advantage": "行動の advantage（有限）",
    "beta": "温度。正の有限値。既定値は持たない（#211 の仮の値は呼び出し側が指定する）",
    "max_weight": "重みの上限。正の有限値"
  },
  "戻り値": { "weight": "[0, max_weight] の重み" },
  "エラー": { "std::invalid_argument": "advantage が有限でない、beta や max_weight が正の有限値でない" }
}
*/
inline double advantage_weight(double advantage, double beta, double max_weight) {
    require_finite(advantage, "advantage");
    require_finite(beta, "beta");
    require_finite(max_weight, "max_weight");
    if (beta <= 0.0 || max_weight <= 0.0) {
        throw std::invalid_argument("beta and max_weight must be positive");
    }
    const double raw = std::exp(advantage / beta);
    return raw < max_weight ? raw : max_weight;
}

/*
{
  "責務": { "self_play_outcome_targets": "自己対局の結果を各手の手番側の視点の教師値（交互に符号が変わる）へ変換する" },
  "処理": ["手番 0 の視点で final_result（[-1, 1]）を求め、手ごとに符号を反転させて並べる"],
  "引数": {
    "plies": "手数（1 以上）",
    "final_result": "先手（手番 0）から見た最終結果。[-1, 1]（勝ち 1、負け -1、引き分け 0）"
  },
  "戻り値": { "targets": "各手の手番側から見た教師値（長さ plies）" },
  "エラー": { "std::invalid_argument": "手数が 0、結果が [-1, 1] の外または有限でない" }
}
*/
inline std::vector<double> self_play_outcome_targets(std::size_t plies, double final_result) {
    if (plies == 0) {
        throw std::invalid_argument("plies must be positive");
    }
    require_finite(final_result, "final_result");
    if (final_result < -1.0 || final_result > 1.0) {
        throw std::invalid_argument("final_result must be in [-1, 1]");
    }
    std::vector<double> targets(plies);
    double sign = 1.0;
    for (std::size_t i = 0; i < plies; ++i) {
        targets[i] = sign * final_result;
        sign = -sign;
    }
    return targets;
}

/*
{
  "責務": { "distillation_gradient": "蒸留の損失（教師分布と生徒分布の交差エントロピー）の生徒の論理値に対する勾配を求める" },
  "処理": [
    "教師の確率 q = softmax(teacher / T)、生徒の確率 p = softmax(student / T) を求める",
    "勾配 g[i] = (p[i] - q[i]) / T を返す（T は温度）"
  ],
  "引数": {
    "student_logits": "生徒の論理値（空は不可。有限）",
    "teacher_logits": "教師の論理値（生徒と同じ長さ。有限）",
    "temperature": "温度 T。正の有限値。既定値は持たない（#211 の仮の値は呼び出し側が指定する）"
  },
  "戻り値": { "gradient": "生徒の論理値に対する勾配（長さは生徒と同じ）" },
  "エラー": { "std::invalid_argument": "列が空・長さ違い、値が有限でない、温度が正の有限値でない" }
}
*/
inline std::vector<double> distillation_gradient(std::span<const double> student_logits,
                                                 std::span<const double> teacher_logits, double temperature) {
    if (student_logits.size() != teacher_logits.size()) {
        throw std::invalid_argument("student and teacher logits must have the same length");
    }
    require_finite(temperature, "temperature");
    if (temperature <= 0.0) {
        throw std::invalid_argument("temperature must be positive");
    }
    std::vector<double> scaled_student(student_logits.size());
    std::vector<double> scaled_teacher(teacher_logits.size());
    for (std::size_t i = 0; i < student_logits.size(); ++i) {
        scaled_student[i] = student_logits[i] / temperature;
        scaled_teacher[i] = teacher_logits[i] / temperature;
    }
    const std::vector<double> p = softmax(std::span<const double>(scaled_student));
    const std::vector<double> q = softmax(std::span<const double>(scaled_teacher));
    std::vector<double> gradient(p.size());
    for (std::size_t i = 0; i < p.size(); ++i) {
        gradient[i] = (p[i] - q[i]) / temperature;
    }
    return gradient;
}

/*
{
  "責務": { "multi_task_loss": "複数課題の損失を課題ごとの重みで足し合わせる（カリキュラムの重みを含む）" },
  "処理": ["sum_k weights[k] * losses[k] を返す", "重みは 0 以上の有限値"],
  "引数": {
    "losses": "課題ごとの損失（空は不可。有限）",
    "weights": "課題ごとの重み（losses と同じ長さ。0 以上）"
  },
  "戻り値": { "loss": "重み付きの総損失" },
  "エラー": { "std::invalid_argument": "列が空・長さ違い、損失が有限でない、重みが負または有限でない" }
}
*/
inline double multi_task_loss(std::span<const double> losses, std::span<const double> weights) {
    if (losses.empty()) {
        throw std::invalid_argument("losses must not be empty");
    }
    if (losses.size() != weights.size()) {
        throw std::invalid_argument("losses and weights must have the same length");
    }
    double total = 0.0;
    for (std::size_t k = 0; k < losses.size(); ++k) {
        require_finite(losses[k], "loss");
        require_weight(weights[k], "task weight");
        total += weights[k] * losses[k];
    }
    return total;
}

/*
{
  "責務": { "ensemble_predict": "アンサンブルの予測を、各メンバーの予測の平均として求める" },
  "処理": ["メンバーの予測の算術平均を返す"],
  "引数": { "member_predictions": "各メンバーの予測（空は不可。有限）" },
  "戻り値": { "prediction": "平均の予測値" },
  "エラー": { "std::invalid_argument": "予測が空、または有限でない" }
}
*/
inline double ensemble_predict(std::span<const double> member_predictions) {
    if (member_predictions.empty()) {
        throw std::invalid_argument("member_predictions must not be empty");
    }
    double total = 0.0;
    for (const double prediction : member_predictions) {
        require_finite(prediction, "member prediction");
        total += prediction;
    }
    return total / static_cast<double>(member_predictions.size());
}

/*
{
  "責務": { "ensemble_member_update": "アンサンブルの 1 メンバーを、ブートストラップの採用（0 か 1）付きの教師値へ近づける" },
  "処理": ["採用されない（mask が 0）なら値は変えない", "採用されるなら weighted_td0_update と同じ式で更新する"],
  "引数": {
    "value": "メンバーの現在の予測（有限）",
    "target": "教師値（有限）",
    "step_size": "学習率。(0, 1]。既定値は持たない",
    "included": "このデータをメンバーが使うか（ブートストラップの採用）"
  },
  "戻り値": { "value": "更新後の予測" },
  "エラー": { "std::invalid_argument": "値・教師値が有限でない、学習率が範囲外" }
}
*/
inline double ensemble_member_update(double value, double target, double step_size, bool included) {
    require_finite(value, "value");
    require_finite(target, "target");
    require_step_size(step_size);
    if (!included) {
        return value;
    }
    return td0_update(value, target, step_size);
}

} // namespace kadoka::ai_technique
