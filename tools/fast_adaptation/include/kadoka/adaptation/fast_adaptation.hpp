#pragma once

#include <cstddef>
#include <span>
#include <vector>

namespace kadoka::adaptation {

/* {
  "責務": "[Episode: 相手やルール variant との1局（1件の結果）を、凍結された基礎モデルの出力と合わせて表す]",
  "フィールド": "[features: 適応器に掛ける特徴量（有限値。長さは適応器と同じ）] [base_score: 凍結された基礎モデルの対数オッズ（有限値。学習では更新しない）] [outcome: 実現した結果（[0,1]。勝ち1、負け0、引き分けは0.5）]"
} */
struct Episode {
    std::vector<double> features;
    double base_score = 0.0;
    double outcome = 0.0;
};

/* {
  "責務": "[AdaptationConfig: 少数 episode で適応器を更新する際の内側ループの設定を表す（既定値は根拠付き）]",
  "フィールド": "[learning_rate: 内側ループの学習率（有限かつ正。学習率 x（正則化係数 + 0.25 x 最大の特徴量の二乗ノルム）が2以下でなければ拒否する）。既定 0.1 は特徴量の二乗ノルムが8以下（各要素を[-1,1]に収めた8次元以下）なら安定条件を満たす値] [steps: 内側ループの更新回数（0なら適応器を変えない）。既定 5 は、テストで少数 episode の平均損失が step ごとに下がることを確認した回数] [regularization: 初期値（メタ初期値）へ戻す力の係数（0以上）。既定 0.01 は少数 episode の揺れを抑える弱い値]"
} */
struct AdaptationConfig {
    double learning_rate = 0.1;
    std::size_t steps = 5;
    double regularization = 0.01;
};

/* {
  "責務": "[predict: 基礎モデルの対数オッズに適応器の寄与を加え、勝つ確率を返す]",
  "処理": "[1: 適応器と特徴量の内積を求める] [2: 基礎の対数オッズを足す] [3: シグモイドで確率にする（大きな値でもオーバーフローしない形）]",
  "引数": "[base_score: 凍結された基礎モデルの対数オッズ] [adapter: 適応器の重み] [features: 特徴量（adapterと同じ長さ）]",
  "戻り値": "[probability: 勝つ確率（[0,1]）]",
  "エラー": "[長さが一致しない、または値が非有限ならinvalid_argument]"
} */
double predict(double base_score, std::span<const double> adapter, std::span<const double> features);

/* {
  "責務": "[mean_log_loss: 適応器の下での episode 群の平均交差エントロピー（学習の評価指標）を求める]",
  "処理": "[1: 各 episode の確率を predict で求める] [2: 二値交差エントロピーを数値的に安定な式（log(1+e^z) - y z）で求める] [3: 件数で平均する]",
  "引数": "[episodes: 評価する episode 群（空でないこと）] [adapter: 適応器の重み]",
  "戻り値": "[loss: 平均損失（0以上の有限値）]",
  "エラー": "[episodesが空、または入力が不正ならinvalid_argument]"
} */
double mean_log_loss(std::span<const Episode> episodes, std::span<const double> adapter);

/* {
  "責務": "[adapt: メタ初期値から、少数 episode の結果だけで適応器を更新する（基礎モデルは更新しない）]",
  "処理": "[1: 設定の値と入力を検査する] [2: 各ステップで平均交差エントロピーの勾配と初期値へ戻す項を求める] [3: 学習率で重みを下げる] [4: episodes が空なら初期値をそのまま返す]",
  "引数": "[initial: メタ初期値の適応器（空でないこと）] [episodes: 少数の episode 群] [config: 内側ループの設定]",
  "戻り値": "[adapter: 更新後の適応器（initialと同じ長さ）]",
  "エラー": "[設定・入力が不正ならinvalid_argument]"
} */
std::vector<double> adapt(std::span<const double> initial, std::span<const Episode> episodes,
                          const AdaptationConfig& config);

/* {
  "責務": "[meta_train_reptile: 複数の相手・ルール variant（task）を通して、少数 episode で素早く適応できる初期値を学ぶ（Reptile 型の外側ループ）]",
  "処理": "[1: 入力を検査する] [2: 各 task を現在の初期値から adapt で適応させる] [3: 適応後の重みと初期値の差の平均へ meta_rate だけ近づける] [4: outer_steps 回繰り返す]",
  "引数": "[tasks: task ごとの episode 群（各 task は空でないこと）] [initial: 開始時の初期値（空でないこと）] [outer_steps: 外側ループの回数] [meta_rate: 外側の更新率（(0,1]）] [inner: 内側ループの設定]",
  "戻り値": "[meta_initial: 学習後の初期値]",
  "エラー": "[入力が不正ならinvalid_argument]"
} */
std::vector<double> meta_train_reptile(std::span<const std::vector<Episode>> tasks, std::span<const double> initial,
                                       std::size_t outer_steps, double meta_rate, const AdaptationConfig& inner);

/* {
  "責務": "[adaptation_gain: 少数 episode で適応した適応器が、零の適応器（基礎モデルのみ）より未見の episode をどれだけ良く予測するかを求める（未見の相手・規則 variant の評価に使う）]",
  "処理": "[1: query と adapter の次元を検査する] [2: 零の適応器の平均損失を求める] [3: 適応器の平均損失を求める] [4: 零の損失から適応後の損失を引いて返す（正なら改善）]",
  "引数": "[query: 適応に使っていない評価用 episode 群（空でないこと）] [adapter: 適応後の適応器の重み]",
  "戻り値": "[gain: 平均損失の改善量（零の適応器の損失 - 適応器の損失）]",
  "エラー": "[query が空、または入力が不正なら invalid_argument]",
  "補足": "[本関数は評価の数値を返すだけで、対局の評価基盤や Game Adapter には依存しない]"
} */
double adaptation_gain(std::span<const Episode> query, std::span<const double> adapter);

/* {
  "責務": "[is_adaptation_improved: 改善量が利用者の定めた最低限の改善量以上かを判定する]",
  "処理": "[1: 改善量と最低改善量が有限で、最低改善量が0以上か検査する] [2: 改善量が最低改善量以上かを返す]",
  "引数": "[gain: adaptation_gain の戻り値] [min_gain: 改善と認める最低の改善量（0以上の有限値）]",
  "戻り値": "[improved: 改善と判定すれば true]",
  "エラー": "[値が非有限、または min_gain が負なら invalid_argument]"
} */
bool is_adaptation_improved(double gain, double min_gain);

/* {
  "責務": "[UnseenTaskResult: 未見の相手・規則 variant 1件の評価結果（適応後の重み・改善量・改善判定）を表す]",
  "フィールド": "[adapter: 支援 episode で適応した後の適応器の重み] [gain: 評価用 episode に対する改善量（adaptation_gain の値）] [improved: 改善量が最低改善量以上なら true]"
} */
struct UnseenTaskResult {
    std::vector<double> adapter;
    double gain = 0.0;
    bool improved = false;
};

/* {
  "責務": "[evaluate_unseen_task: 未見の task について、少数の支援 episode で適応し、別の評価用 episode で改善を判定する（対局の評価基盤には依存しない純粋な手順）]",
  "処理": "[1: 最低改善量が有効か検査する] [2: 支援 episode で meta_initial を adapt する] [3: 評価用 episode で adaptation_gain を求める] [4: is_adaptation_improved で判定する]",
  "引数": "[meta_initial: メタ初期値の適応器（空でないこと）] [support: 適応に使う少数の episode] [query: 適応に使っていない評価用 episode（空でないこと）] [config: 内側ループの設定] [min_gain: 改善と認める最低の改善量（0以上の有限値）]",
  "戻り値": "[result: 適応後の重み・改善量・改善判定]",
  "エラー": "[入力が不正（次元違い・空の評価用 episode・min_gain が不正など）なら invalid_argument]",
  "補足": "[支援と評価用の episode は呼び出し元が分けること。同じ episode を両方に入れると改善量が過大になる]"
} */
UnseenTaskResult evaluate_unseen_task(std::span<const double> meta_initial, std::span<const Episode> support,
                                      std::span<const Episode> query, const AdaptationConfig& config, double min_gain);

} /* namespace kadoka::adaptation */
