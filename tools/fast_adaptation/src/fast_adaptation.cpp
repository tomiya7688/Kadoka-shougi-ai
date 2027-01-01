#include "kadoka/adaptation/fast_adaptation.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <string>

namespace kadoka::adaptation {

namespace {

/* {
  "責務": "[require: 条件が偽なら入力不正として例外を送出する]",
  "処理": "[1: 条件が偽ならinvalid_argumentを送出する]",
  "引数": "[condition: 満たすべき条件] [message: 失敗理由]",
  "戻り値": "[]",
  "エラー": "[条件が偽ならinvalid_argument]"
} */
void require(const bool condition, const std::string& message) {
    if (!condition)
        throw std::invalid_argument(message);
}

/* {
  "責務": "[sigmoid: 対数オッズを確率へ変換する（符号により式を分け、大きな値でもオーバーフローしない）]",
  "処理": "[1: 0以上なら1/(1+e^-z) を使う] [2: 負なら e^z/(1+e^z) を使う]",
  "引数": "[z: 対数オッズ（有限値）]",
  "戻り値": "[p: 確率（[0,1]）]"
} */
double sigmoid(const double z) {
    if (z >= 0.0)
        return 1.0 / (1.0 + std::exp(-z));
    const double e = std::exp(z);
    return e / (1.0 + e);
}

/* {
  "責務": "[check_adapter: 適応器の重みが空でなく有限値だけであることを確認する]",
  "処理": "[1: 空なら例外にする] [2: 非有限値があれば例外にする]",
  "引数": "[adapter: 検査する適応器]",
  "戻り値": "[]",
  "エラー": "[空または非有限値ならinvalid_argument]"
} */
void check_adapter(const std::span<const double> adapter) {
    require(!adapter.empty(), "適応器は1次元以上が必要です");
    for (const double w : adapter)
        require(std::isfinite(w), "適応器の重みは有限値が必要です");
}

/* {
  "責務": "[check_episodes: episode 群の特徴量・基礎スコア・結果が学習に使える値かを確認する]",
  "処理": "[1: 特徴量の長さが適応器と一致するか確認する] [2: 特徴量と基礎スコアが有限値か確認する] [3: 結果が[0,1]か確認する]",
  "引数": "[episodes: 検査する episode 群] [dimension: 適応器の次元]",
  "戻り値": "[]",
  "エラー": "[不正な値があればinvalid_argument]"
} */
void check_episodes(const std::span<const Episode> episodes, const std::size_t dimension) {
    for (const Episode& episode : episodes) {
        require(episode.features.size() == dimension, "特徴量の長さが適応器と一致しません");
        require(std::isfinite(episode.base_score), "基礎スコアは有限値が必要です");
        for (const double x : episode.features)
            require(std::isfinite(x), "特徴量は有限値が必要です");
        require(std::isfinite(episode.outcome) && episode.outcome >= 0.0 && episode.outcome <= 1.0,
                "結果は[0,1]が必要です");
    }
}

/* {
  "責務": "[check_config: 内側ループの設定が有効な値かを確認する]",
  "処理": "[1: 学習率が有限かつ正か確認する] [2: 初期値へ戻す係数が有限かつ0以上か確認する]",
  "引数": "[config: 検査する設定]",
  "戻り値": "[]",
  "エラー": "[不正な値ならinvalid_argument]"
} */
void check_config(const AdaptationConfig& config) {
    require(std::isfinite(config.learning_rate) && config.learning_rate > 0.0, "学習率は有限かつ正が必要です");
    require(std::isfinite(config.regularization) && config.regularization >= 0.0,
            "正則化係数は有限かつ0以上が必要です");
}

/* {
  "責務": "[check_step_size: 学習率が勾配降下の安定条件（学習率 × L <= 2）を満たすか確認する。L = 正則化係数 + 0.25 × 最大の特徴量の二乗ノルム で、平均交差エントロピーの滑らかさの上界]",
  "処理": "[1: episodes の特徴量の最大二乗ノルムを求める] [2: L を求める] [3: 学習率 × L が2以下か確認する]",
  "引数": "[episodes: 勾配を求める episode 群] [config: 内側ループの設定]",
  "戻り値": "[]",
  "エラー": "[安定条件を満たさなければinvalid_argument（学習率を下げる必要がある）]"
} */
void check_step_size(const std::span<const Episode> episodes, const AdaptationConfig& config) {
    double max_norm_sq = 0.0;
    for (const Episode& episode : episodes) {
        double norm_sq = 0.0;
        for (const double x : episode.features)
            norm_sq += x * x;
        max_norm_sq = std::max(max_norm_sq, norm_sq);
    }
    const double smoothness = config.regularization + 0.25 * max_norm_sq;
    require(config.learning_rate * smoothness <= 2.0,
            "学習率が大きすぎます（学習率 x（正則化係数 + 0.25 x 最大の特徴量の二乗ノルム）は2以下が必要です）");
}

/* {
  "責務": "[episode_gradient: 適応器の下での平均交差エントロピーの勾配を求める]",
  "処理": "[1: 各 episode の予測誤差（確率 - 結果）と特徴量の積を平均する] [2: 初期値へ戻す項 regularization * (w - w0) を足す]",
  "引数": "[episodes: 勾配を求める episode 群（空でないこと）] [current: 現在の適応器] [anchor: 初期値（メタ初期値）] [regularization: 初期値へ戻す係数]",
  "戻り値": "[gradient: 適応器と同じ長さの勾配]"
} */
std::vector<double> episode_gradient(const std::span<const Episode> episodes, const std::span<const double> current,
                                     const std::span<const double> anchor, const double regularization) {
    std::vector<double> gradient(current.size(), 0.0);
    for (const Episode& episode : episodes) {
        const double probability = predict(episode.base_score, current, episode.features);
        const double error = probability - episode.outcome;
        for (std::size_t j = 0; j < gradient.size(); ++j)
            gradient[j] += error * episode.features[j];
    }
    const double count = static_cast<double>(episodes.size());
    for (std::size_t j = 0; j < gradient.size(); ++j)
        gradient[j] = gradient[j] / count + regularization * (current[j] - anchor[j]);
    return gradient;
}

} // namespace

/* {
  "責務": "[predict: 基礎モデルの対数オッズに適応器の寄与を加え、勝つ確率を返す]",
  "処理": "[1: 適応器と特徴量の内積を求める] [2: 基礎の対数オッズを足す] [3: シグモイドで確率にする]",
  "引数": "[base_score: 凍結された基礎モデルの対数オッズ] [adapter: 適応器の重み] [features: 特徴量（adapterと同じ長さ）]",
  "戻り値": "[probability: 勝つ確率（[0,1]）]",
  "エラー": "[長さが一致しない、または値が非有限ならinvalid_argument]"
} */
double predict(const double base_score, const std::span<const double> adapter, const std::span<const double> features) {
    require(features.size() == adapter.size(), "特徴量の長さが適応器と一致しません");
    require(std::isfinite(base_score), "基礎スコアは有限値が必要です");
    check_adapter(adapter);
    double logit = base_score;
    for (std::size_t j = 0; j < adapter.size(); ++j) {
        require(std::isfinite(features[j]), "特徴量は有限値が必要です");
        logit += adapter[j] * features[j];
    }
    return sigmoid(logit);
}

/* {
  "責務": "[mean_log_loss: 適応器の下での episode 群の平均交差エントロピー（学習の評価指標）を求める]",
  "処理": "[1: 入力を検査する] [2: 各 episode の対数オッズを求める] [3: log(1+e^z) - y z を数値的に安定な形（max(z,0) + log1p(e^-|z|)）で求める] [4: 件数で平均する]",
  "引数": "[episodes: 評価する episode 群（空でないこと）] [adapter: 適応器の重み]",
  "戻り値": "[loss: 平均損失（0以上の有限値）]",
  "エラー": "[episodesが空、または入力が不正ならinvalid_argument]"
} */
double mean_log_loss(const std::span<const Episode> episodes, const std::span<const double> adapter) {
    require(!episodes.empty(), "損失の評価には1件以上の episode が必要です");
    check_adapter(adapter);
    check_episodes(episodes, adapter.size());
    double total = 0.0;
    for (const Episode& episode : episodes) {
        double logit = episode.base_score;
        for (std::size_t j = 0; j < adapter.size(); ++j)
            logit += adapter[j] * episode.features[j];
        total += std::max(logit, 0.0) + std::log1p(std::exp(-std::fabs(logit))) - episode.outcome * logit;
    }
    return total / static_cast<double>(episodes.size());
}

/* {
  "責務": "[adapt: メタ初期値から、少数 episode の結果だけで適応器を更新する（基礎モデルは更新しない）]",
  "処理": "[1: 設定と入力を検査する] [2: episodesが空なら初期値をそのまま返す] [3: 学習率が安定条件を満たすか確認する] [4: 各ステップで勾配を求め、学習率だけ重みを下げる]",
  "引数": "[initial: メタ初期値の適応器（空でないこと）] [episodes: 少数の episode 群] [config: 内側ループの設定]",
  "戻り値": "[adapter: 更新後の適応器（initialと同じ長さ）]",
  "エラー": "[設定・入力が不正ならinvalid_argument]"
} */
std::vector<double> adapt(const std::span<const double> initial, const std::span<const Episode> episodes,
                          const AdaptationConfig& config) {
    check_adapter(initial);
    check_config(config);
    check_episodes(episodes, initial.size());
    std::vector<double> current(initial.begin(), initial.end());
    if (episodes.empty())
        return current;
    check_step_size(episodes, config);
    for (std::size_t step = 0; step < config.steps; ++step) {
        const std::vector<double> gradient = episode_gradient(episodes, current, initial, config.regularization);
        for (std::size_t j = 0; j < current.size(); ++j)
            current[j] -= config.learning_rate * gradient[j];
    }
    return current;
}

/* {
  "責務": "[meta_train_reptile: 複数の相手・ルール variant（task）を通して、少数 episode で素早く適応できる初期値を学ぶ（Reptile 型の外側ループ）]",
  "処理": "[1: 入力を検査する] [2: 各 task を現在の初期値から adapt で適応させる] [3: 適応後の重みと初期値の差の平均へ meta_rate だけ近づける] [4: outer_steps 回繰り返す]",
  "引数": "[tasks: task ごとの episode 群（各 task は空でないこと）] [initial: 開始時の初期値（空でないこと）] [outer_steps: 外側ループの回数] [meta_rate: 外側の更新率（(0,1]）] [inner: 内側ループの設定]",
  "戻り値": "[meta_initial: 学習後の初期値]",
  "エラー": "[入力が不正ならinvalid_argument]"
} */
std::vector<double> meta_train_reptile(const std::span<const std::vector<Episode>> tasks,
                                       const std::span<const double> initial, const std::size_t outer_steps,
                                       const double meta_rate, const AdaptationConfig& inner) {
    check_adapter(initial);
    check_config(inner);
    require(!tasks.empty(), "task は1件以上が必要です");
    require(std::isfinite(meta_rate) && meta_rate > 0.0 && meta_rate <= 1.0, "外側の更新率は(0,1]が必要です");
    for (const std::vector<Episode>& task : tasks) {
        require(!task.empty(), "各 task は1件以上の episode が必要です");
        check_episodes(task, initial.size());
    }
    std::vector<double> meta(initial.begin(), initial.end());
    const double task_count = static_cast<double>(tasks.size());
    for (std::size_t outer = 0; outer < outer_steps; ++outer) {
        std::vector<double> mean_shift(meta.size(), 0.0);
        for (const std::vector<Episode>& task : tasks) {
            const std::vector<double> adapted = adapt(meta, task, inner);
            for (std::size_t j = 0; j < meta.size(); ++j)
                mean_shift[j] += adapted[j] - meta[j];
        }
        for (std::size_t j = 0; j < meta.size(); ++j)
            meta[j] += meta_rate * mean_shift[j] / task_count;
    }
    return meta;
}

/* {
  "責務": "[adaptation_gain: 少数 episode で適応した適応器が、零の適応器より未見の episode をどれだけ良く予測するかを求める]",
  "処理": "[1: query が空でないことを確認する] [2: 零の適応器の平均損失を求める] [3: 適応器の平均損失を求める] [4: 差を返す]",
  "引数": "[query: 評価用 episode 群（空でないこと）] [adapter: 適応後の適応器の重み]",
  "戻り値": "[gain: 零の適応器の損失 - 適応器の損失]",
  "エラー": "[query が空、または入力が不正なら invalid_argument]"
} */
double adaptation_gain(const std::span<const Episode> query, const std::span<const double> adapter) {
    require(!query.empty(), "改善量の評価には1件以上の episode が必要です");
    const std::vector<double> zero(adapter.size(), 0.0);
    return mean_log_loss(query, zero) - mean_log_loss(query, adapter);
}

/* {
  "責務": "[is_adaptation_improved: 改善量が利用者の定めた最低限の改善量以上かを判定する]",
  "処理": "[1: 改善量と最低改善量が有限で、最低改善量が0以上か検査する] [2: 改善量が最低改善量以上かを返す]",
  "引数": "[gain: 改善量] [min_gain: 最低改善量]",
  "戻り値": "[improved: 改善と判定すれば true]",
  "エラー": "[値が非有限、または min_gain が負なら invalid_argument]"
} */
bool is_adaptation_improved(const double gain, const double min_gain) {
    require(std::isfinite(gain), "改善量は有限値である必要があります");
    require(std::isfinite(min_gain) && min_gain >= 0.0, "最低改善量は0以上の有限値である必要があります");
    return gain >= min_gain;
}

/* {
  "責務": "[evaluate_unseen_task: 未見の task について、少数の支援 episode で適応し、別の評価用 episode で改善を判定する]",
  "処理": "[1: 最低改善量を検査する] [2: 支援 episode で meta_initial を adapt する] [3: 評価用 episode で改善量を求める] [4: 最低改善量で判定して結果にまとめる]",
  "引数": "[meta_initial: メタ初期値の適応器] [support: 適応に使う episode 群] [query: 評価用 episode 群] [config: 内側ループの設定] [min_gain: 最低改善量]",
  "戻り値": "[result: 適応後の重み・改善量・改善判定]",
  "エラー": "[入力が不正なら invalid_argument]"
} */
UnseenTaskResult evaluate_unseen_task(const std::span<const double> meta_initial,
                                      const std::span<const Episode> support, const std::span<const Episode> query,
                                      const AdaptationConfig& config, const double min_gain) {
    require(std::isfinite(min_gain) && min_gain >= 0.0, "最低改善量は0以上の有限値である必要があります");
    UnseenTaskResult result;
    result.adapter = adapt(meta_initial, support, config);
    result.gain = adaptation_gain(query, result.adapter);
    result.improved = is_adaptation_improved(result.gain, min_gain);
    return result;
}

} /* namespace kadoka::adaptation */
