#include "kadoka/weed/head_trainer.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <stdexcept>
#include <vector>

namespace kadoka::weed {

namespace {

/*
{
  "責務": {
    "check": "条件が false なら std::invalid_argument を投げる"
  },
  "処理": [
    "1: 条件を確認する",
    "2: false なら例外を投げる"
  ],
  "引数": {
    "condition": "検査する条件",
    "message": "失敗理由"
  },
  "戻り値": "なし"
}
*/
void check(const bool condition, const char* message) {
    if (!condition)
        throw std::invalid_argument(message);
}

/*
{
  "責務": {
    "CachedSample": "trunk が凍結されているため、学習の前に一度だけ求めた head への入力を保持する"
  },
  "処理": [
    "1: Policy 全結合への入力と Value 全結合への入力を保持する",
    "2: 教師の手と WDL の番号を保持する"
  ],
  "引数": {},
  "戻り値": [],
  "フィールド": {
    "policy_features": "Policy 全結合への入力（2 x 81）",
    "pooled": "Value 全結合への入力（C）",
    "legal_moves": "合法手の Policy index",
    "teacher_move": "教師の手の Policy index",
    "wdl": "WDL の番号"
  },
  "副作用": "なし",
  "エラー": "なし",
  "補足": "trunk の重みは学習で変えないため、キャッシュは学習の全エポックで有効"
}
*/
struct CachedSample {
    std::vector<float> policy_features;
    std::vector<float> pooled;
    std::vector<uint32_t> legal_moves;
    uint32_t teacher_move = 0;
    uint32_t wdl = 0;
};

/*
{
  "責務": {
    "check_sample": "1局面の教師データが spec と合うかを検査する"
  },
  "処理": [
    "1: planes の大きさが input_planes x 81 であることを確認する",
    "2: 合法手が空でなく、範囲内で重複しないことを確認する",
    "3: 教師の手が合法手に含まれ、WDL が 0 から 2 の範囲であることを確認する"
  ],
  "引数": {
    "sample": "検査する教師データ",
    "spec": "モデルの構成"
  },
  "戻り値": "なし（違反時は例外）"
}
*/
void check_sample(const TrainSample& sample, const BoardConvNeXtSpec& spec) {
    check(sample.planes.size() == static_cast<std::size_t>(spec.input_planes) * kBoardSquares,
          "教師データの planes の大きさが spec と一致しません");
    check(!sample.legal_moves.empty(), "教師データの合法手は1つ以上必要です");
    std::vector<bool> seen(spec.policy_size, false);
    bool teacher_is_legal = false;
    for (const uint32_t move : sample.legal_moves) {
        check(move < spec.policy_size, "合法手の index が policy_size の範囲外です");
        check(!seen[move], "合法手に重複があります");
        seen[move] = true;
        if (move == sample.teacher_move)
            teacher_is_legal = true;
    }
    check(teacher_is_legal, "教師の手が合法手に含まれていません");
    check(sample.wdl < kWdlClasses, "WDL は 0・1・2 のいずれかである必要があります");
}

/*
{
  "責務": {
    "log_sum_exp": "logits の対数和指数を数値的に安定に求める"
  },
  "処理": [
    "1: 最大値を求める",
    "2: 最大値を引いた指数の和の対数に最大値を足す"
  ],
  "引数": {
    "logits": "logits（空は不可）"
  },
  "戻り値": "対数和指数"
}
*/
double log_sum_exp(const std::vector<double>& logits) {
    double max_value = logits.front();
    for (const double v : logits)
        max_value = std::max(max_value, v);
    double sum = 0.0;
    for (const double v : logits)
        sum += std::exp(v - max_value);
    return max_value + std::log(sum);
}

/*
{
  "責務": {
    "policy_logit": "Policy の1手分の logit を全結合の重みから求める"
  },
  "処理": [
    "1: 行の重みと Policy 全結合への入力の内積にバイアスを足す"
  ],
  "引数": {
    "head": "Policy head",
    "features": "Policy 全結合への入力",
    "move": "Policy index"
  },
  "戻り値": "logit"
}
*/
double policy_logit(const PolicyHead& head, const std::vector<float>& features, const uint32_t move) {
    double acc = head.fc_bias[move];
    const std::size_t row = static_cast<std::size_t>(move) * features.size();
    for (std::size_t j = 0; j < features.size(); ++j)
        acc += static_cast<double>(head.fc_weight[row + j]) * features[j];
    return acc;
}

/*
{
  "責務": {
    "value_logit": "Value の1クラス分の logit を全結合の重みから求める"
  },
  "処理": [
    "1: 行の重みと Value 全結合への入力の内積にバイアスを足す"
  ],
  "引数": {
    "head": "Value head",
    "pooled": "Value 全結合への入力",
    "cls": "WDL の番号"
  },
  "戻り値": "logit"
}
*/
double value_logit(const ValueHead& head, const std::vector<float>& pooled, const std::size_t cls) {
    double acc = head.fc_bias[cls];
    const std::size_t row = cls * pooled.size();
    for (std::size_t ch = 0; ch < pooled.size(); ++ch)
        acc += static_cast<double>(head.fc_weight[row + ch]) * pooled[ch];
    return acc;
}

/*
{
  "責務": {
    "sample_loss": "1局面の損失（Policy の交差エントロピーと WDL の交差エントロピーの和）を求める"
  },
  "処理": [
    "1: 合法手の logit から Policy の交差エントロピーを求める",
    "2: WDL の logit から WDL の交差エントロピーを求める",
    "3: 2 つを足す"
  ],
  "引数": {
    "policy": "Policy head",
    "value": "Value head",
    "cs": "キャッシュした教師データ"
  },
  "戻り値": "損失"
}
*/
double sample_loss(const PolicyHead& policy, const ValueHead& value, const CachedSample& cs) {
    std::vector<double> legal_logits;
    legal_logits.reserve(cs.legal_moves.size());
    double teacher_logit = 0.0;
    for (const uint32_t move : cs.legal_moves) {
        const double z = policy_logit(policy, cs.policy_features, move);
        legal_logits.push_back(z);
        if (move == cs.teacher_move)
            teacher_logit = z;
    }
    const double policy_ce = log_sum_exp(legal_logits) - teacher_logit;

    std::vector<double> wdl_logits(kWdlClasses);
    for (std::size_t k = 0; k < kWdlClasses; ++k)
        wdl_logits[k] = value_logit(value, cs.pooled, k);
    const double value_ce = log_sum_exp(wdl_logits) - wdl_logits[cs.wdl];
    return policy_ce + value_ce;
}

/*
{
  "責務": {
    "mean_loss": "教師データ全体の損失の平均を求める"
  },
  "処理": [
    "1: 各局面の損失を合計する",
    "2: 局面数で割る"
  ],
  "引数": {
    "policy": "Policy head",
    "value": "Value head",
    "cache": "キャッシュした教師データ"
  },
  "戻り値": "平均損失"
}
*/
double mean_loss(const PolicyHead& policy, const ValueHead& value, const std::vector<CachedSample>& cache) {
    double total = 0.0;
    for (const auto& cs : cache)
        total += sample_loss(policy, value, cs);
    return total / static_cast<double>(cache.size());
}

/*
{
  "責務": {
    "sgd_step": "1局面の勾配で Policy と Value の全結合層を1歩更新する"
  },
  "処理": [
    "1: 合法手の softmax から Policy の勾配を求める（教師の手は p - 1、他の合法手は p）",
    "2: WDL の softmax から Value の勾配を求める（教師の結果は q - 1、他は q）",
    "3: 勾配を先に全部求めてから、学習率を掛けて重みとバイアスを引く"
  ],
  "引数": {
    "policy": "Policy head（全結合層だけを更新する）",
    "value": "Value head",
    "cs": "キャッシュした教師データ",
    "learning_rate": "学習率"
  },
  "戻り値": "なし"
}
*/
void sgd_step(PolicyHead& policy, ValueHead& value, const CachedSample& cs, const float learning_rate) {
    // Policy: 合法手の softmax の勾配
    std::vector<double> legal_logits;
    legal_logits.reserve(cs.legal_moves.size());
    for (const uint32_t move : cs.legal_moves)
        legal_logits.push_back(policy_logit(policy, cs.policy_features, move));
    const double lse = log_sum_exp(legal_logits);
    std::vector<double> policy_grad(cs.legal_moves.size());
    for (std::size_t i = 0; i < cs.legal_moves.size(); ++i) {
        const double p = std::exp(legal_logits[i] - lse);
        policy_grad[i] = p - (cs.legal_moves[i] == cs.teacher_move ? 1.0 : 0.0);
    }

    // Value: WDL の softmax の勾配
    std::vector<double> wdl_logits(kWdlClasses);
    for (std::size_t k = 0; k < kWdlClasses; ++k)
        wdl_logits[k] = value_logit(value, cs.pooled, k);
    const double wdl_lse = log_sum_exp(wdl_logits);
    std::vector<double> value_grad(kWdlClasses);
    for (std::size_t k = 0; k < kWdlClasses; ++k)
        value_grad[k] = std::exp(wdl_logits[k] - wdl_lse) - (k == cs.wdl ? 1.0 : 0.0);

    // 勾配で更新する（trunk と 1x1 conv は触らない）
    const std::size_t features = cs.policy_features.size();
    for (std::size_t i = 0; i < cs.legal_moves.size(); ++i) {
        const uint32_t move = cs.legal_moves[i];
        const double g = policy_grad[i];
        const std::size_t row = static_cast<std::size_t>(move) * features;
        for (std::size_t j = 0; j < features; ++j)
            policy.fc_weight[row + j] -= static_cast<float>(learning_rate * g * cs.policy_features[j]);
        policy.fc_bias[move] -= static_cast<float>(learning_rate * g);
    }
    const std::size_t channels = cs.pooled.size();
    for (std::size_t k = 0; k < kWdlClasses; ++k) {
        const double g = value_grad[k];
        const std::size_t row = k * channels;
        for (std::size_t ch = 0; ch < channels; ++ch)
            value.fc_weight[row + ch] -= static_cast<float>(learning_rate * g * cs.pooled[ch]);
        value.fc_bias[k] -= static_cast<float>(learning_rate * g);
    }
}

} // namespace

HeadTrainReport train_heads(BoardConvNeXtModel& model, const std::vector<TrainSample>& samples,
                            const HeadTrainConfig& config) {
    check(!samples.empty(), "教師データは1つ以上必要です");
    check(config.learning_rate > 0.0f && std::isfinite(config.learning_rate), "学習率は正の有限値である必要があります");
    check(config.epochs > 0, "エポック数は 1 以上である必要があります");

    const BoardConvNeXtSpec& spec = model.spec();
    std::vector<CachedSample> cache;
    cache.reserve(samples.size());
    for (const auto& sample : samples) {
        check_sample(sample, spec);
        // trunk は凍結するため、head への入力を一度だけ求める
        const std::vector<float> trunk_out = model.trunk(sample.planes);
        CachedSample cs;
        cs.policy_features = model.policy_features(trunk_out);
        cs.pooled = model.value_pooled(trunk_out);
        cs.legal_moves = sample.legal_moves;
        cs.teacher_move = sample.teacher_move;
        cs.wdl = sample.wdl;
        cache.push_back(std::move(cs));
    }

    HeadTrainReport report;
    report.initial_loss = mean_loss(model.policy_head(), model.value_head(), cache);
    for (uint32_t epoch = 0; epoch < config.epochs; ++epoch) {
        for (const auto& cs : cache)
            sgd_step(model.policy_head(), model.value_head(), cs, config.learning_rate);
    }
    report.final_loss = mean_loss(model.policy_head(), model.value_head(), cache);
    return report;
}

} // namespace kadoka::weed
