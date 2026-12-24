#pragma once

/* {
  "責務": {"latent_jepa": "JEPA型の潜在表現予測の線形版。オンライン・エンコーダ、潜在予測器、EMA教師、分散・共分散正則化による崩壊検査を提供する"},
  "依存": ["標準ライブラリのみ（盤面・合法手生成には依存しない）"]
} */

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace kadoka::latent_jepa {

/* {
  "責務": {"LatentJepaConfig": "潜在表現予測器の次元・学習率・EMA係数・損失重みを保持する"},
  "フィールド": {
    "input_dim": "観測特徴の次元（1以上）",
    "latent_dim": "潜在表現の次元（2以上。共分散の計算に2件以上の要素が必要）",
    "action_dim": "行動（合法手の特徴）の次元（0以上）",
    "learning_rate": "SGD の学習率（正の有限値）",
    "ema_momentum": "EMA教師の保持係数（[0, 1) の有限値）",
    "variance_target": "各潜在次元の標準偏差の下限 gamma（正の有限値）",
    "variance_weight": "分散正則化の重み（0以上の有限値）",
    "covariance_weight": "共分散正則化の重み（0以上の有限値）",
    "invariance_weight": "予測誤差（不変性）の重み（0以上の有限値）",
    "seed": "初期重みを決める決定的な種"
  },
  "補足": [
    "既定値は doc/ai/JEPA_LATENT_PREDICTION_V1.md の『決めた値と根拠』による",
    "学習率 0.01 は doc/training/TRAINING_RECIPE_V1.md の既定値と揃える",
    "重み 25 / 25 / 1 と gamma 1 は VICReg の既定値、EMA 0.996 は I-JEPA の開始値に従う"
  ]
} */
struct LatentJepaConfig {
    std::size_t input_dim = 0;
    std::size_t latent_dim = 0;
    std::size_t action_dim = 0;
    double learning_rate = 0.01;
    double ema_momentum = 0.996;
    double variance_target = 1.0;
    double variance_weight = 25.0;
    double covariance_weight = 1.0;
    double invariance_weight = 25.0;
    std::uint64_t seed = 1;
};

/* {
  "責務": {"Transition": "1組の遷移（観測・行動・次の観測）を保持する"},
  "フィールド": {
    "observation": "時刻 t の観測特徴（input_dim 件）",
    "action": "時刻 t の行動の特徴（action_dim 件）",
    "next_observation": "時刻 t+1 の観測特徴（input_dim 件）"
  }
} */
struct Transition {
    std::vector<double> observation{};
    std::vector<double> action{};
    std::vector<double> next_observation{};
};

/* {
  "責務": {"LossTerms": "損失の内訳（重み付け前の各項と重み付け後の総和）を保持する"},
  "フィールド": {
    "invariance": "予測と EMA 教師の差の平均二乗（重み付け前）",
    "variance": "潜在次元の標準偏差が gamma を下回る分のヒンジ平均（重み付け前）",
    "covariance": "潜在次元間の共分散の二乗和を D で割った値（重み付け前）",
    "total": "各項を重みで掛けた総和"
  }
} */
struct LossTerms {
    double invariance = 0.0;
    double variance = 0.0;
    double covariance = 0.0;
    double total = 0.0;
};

/* {
  "責務": {"Gradients": "損失と、オンライン重みに対する勾配を保持する"},
  "フィールド": {
    "terms": "損失の内訳",
    "encoder": "エンコーダ重み W（latent_dim × input_dim、行優先）に対する勾配",
    "predictor": "予測器重み V（latent_dim × (latent_dim + action_dim)、行優先）に対する勾配"
  }
} */
struct Gradients {
    LossTerms terms{};
    std::vector<double> encoder{};
    std::vector<double> predictor{};
};

/* {
  "責務": {"CollapseReport": "潜在表現の崩壊の度合いを保持する"},
  "フィールド": {
    "mean_std": "各潜在次元の標準偏差の平均",
    "min_std": "各潜在次元の標準偏差の最小値（0 に近いほど次元が死んでいる）",
    "max_abs_correlation": "異なる潜在次元の相関係数の絶対値の最大（1 に近いほど次元が重複している）"
  }
} */
struct CollapseReport {
    double mean_std = 0.0;
    double min_std = 0.0;
    double max_abs_correlation = 0.0;
};

/* {
  "責務": {"LatentJepa": "線形エンコーダ・線形予測器・EMA教師からなるJEPA型の潜在予測器を学習・評価する"},
  "フィールド": {
    "config_": "構成（検証済み）",
    "encoder_": "オンライン・エンコーダの重み W",
    "predictor_": "予測器の重み V（入力は [潜在; 行動]）",
    "target_": "EMA 教師エンコーダの重み（勾配を流さない）"
  },
  "処理": [
    "潜在 z = W x を求める",
    "予測 p = V [z; a] を求める",
    "教師 t = W_ema x_next を求め、p と t の差を不変性損失とする",
    "潜在の分散・共分散に正則化を掛け、崩壊を抑える",
    "損失の勾配を解析的に求め、SGD で W と V を更新し、EMA 教師を追従させる"
  ],
  "補足": [
    "合法手の生成・合法性の判定は担当しない。行動は呼び出し側が与えた特徴である",
    "教師側は勾配を流さない（stop-gradient）"
  ]
} */
class LatentJepa {
  public:
    /* {
      "責務": {"LatentJepa": "構成を検証し、seed から決定的に初期重みを作る"},
      "処理": ["構成の値域を検査する", "seed から W と V を一様乱数で初期化する", "EMA 教師を W の複製で初期化する"],
      "引数": {"config": "学習器の構成"},
      "戻り値": {},
      "副作用": {},
      "エラー": {"invalid_argument": "次元が0、学習率・gamma・重みが有限でない、EMA係数が [0, 1) の外"}
    } */
    explicit LatentJepa(const LatentJepaConfig& config);

    /* {
      "責務": {"config": "構成を返す"},
      "処理": ["保持している構成をそのまま返す"],
      "引数": {},
      "戻り値": {"config": "構成（参照）"},
      "副作用": {},
      "エラー": {}
    } */
    [[nodiscard]] const LatentJepaConfig& config() const noexcept;

    /* {
      "責務": {"encode": "オンライン・エンコーダで観測を潜在表現へ写す"},
      "処理": ["z = W x を求める"],
      "引数": {"observation": "観測特徴（input_dim 件）"},
      "戻り値": {"latent": "潜在表現（latent_dim 件）"},
      "副作用": {},
      "エラー": {"invalid_argument": "観測の件数が input_dim と一致しない、または非有限値を含む"}
    } */
    [[nodiscard]] std::vector<double> encode(std::span<const double> observation) const;

    /* {
      "責務": {"predict": "潜在表現と行動から次の潜在表現を予測する"},
      "処理": ["u = [latent; action] を作る", "p = V u を求める"],
      "引数": {"latent": "潜在表現（latent_dim 件）", "action": "行動の特徴（action_dim 件）"},
      "戻り値": {"predicted": "予測された次の潜在表現（latent_dim 件）"},
      "副作用": {},
      "エラー": {"invalid_argument": "件数が一致しない、または非有限値を含む"}
    } */
    [[nodiscard]] std::vector<double> predict(std::span<const double> latent,
                                              std::span<const double> action) const;

    /* {
      "責務": {"compute_gradients": "遷移の列について損失と、オンライン重みの勾配を求める"},
      "処理": [
        "各遷移の z, p, t を求める",
        "不変性損失の勾配を p に、そこから z と V に伝える",
        "分散・共分散の正則化を z に掛け、W の勾配を求める"
      ],
      "引数": {"batch": "遷移の列（2件以上）"},
      "戻り値": {"gradients": "損失の内訳と勾配"},
      "副作用": {},
      "エラー": {"invalid_argument": "件数が2未満、次元が一致しない、または非有限値を含む"}
    } */
    [[nodiscard]] Gradients compute_gradients(std::span<const Transition> batch) const;

    /* {
      "責務": {"loss": "遷移の列の損失の内訳を返す"},
      "処理": ["compute_gradients と同じ前向き計算で損失だけを求める"],
      "引数": {"batch": "遷移の列（2件以上）"},
      "戻り値": {"terms": "損失の内訳"},
      "副作用": {},
      "エラー": {"invalid_argument": "compute_gradients と同じ"}
    } */
    [[nodiscard]] LossTerms loss(std::span<const Transition> batch) const;

    /* {
      "責務": {"train_step": "1回の SGD 更新と EMA 教師の追従を行う"},
      "処理": ["compute_gradients で勾配を求める", "W と V を学習率で更新する", "EMA 教師を m W_ema + (1 - m) W に更新する"],
      "引数": {"batch": "遷移の列（2件以上）"},
      "戻り値": {"terms": "更新前の損失の内訳"},
      "副作用": {"encoder": "W を更新する", "predictor": "V を更新する", "target": "EMA 教師を更新する"},
      "エラー": {"invalid_argument": "compute_gradients と同じ", "runtime_error": "更新後の重みが有限でなくなった（学習率が大きすぎる）。throw 時は W/V が部分的に更新されている。呼び出し側は状態を捨てること"}
    } */
    LossTerms train_step(std::span<const Transition> batch);

    /* {
      "責務": {"collapse_report": "遷移の列の観測から潜在表現の崩壊の度合いを測る"},
      "処理": ["各観測を encode する", "次元ごとの標準偏差の平均と最小を求める", "次元間の相関係数の絶対値の最大を求める"],
      "引数": {"observations": "観測の列（2件以上）"},
      "戻り値": {"report": "崩壊の度合い"},
      "副作用": {},
      "エラー": {"invalid_argument": "件数が2未満、または観測の次元が一致しない"}
    } */
    [[nodiscard]] CollapseReport collapse_report(std::span<const std::vector<double>> observations) const;

    /* {
      "責務": {"encoder_weights": "オンライン・エンコーダの重みを返す"},
      "処理": ["重みへの const 参照を返す（コピーはしない）"],
      "引数": {},
      "戻り値": {"weights": "W（行優先）への const 参照。次の train_step や重みの更新で内容が変わる"},
      "副作用": {},
      "エラー": {}
    } */
    [[nodiscard]] const std::vector<double>& encoder_weights() const noexcept;

    /* {
      "責務": {"predictor_weights": "予測器の重みを返す"},
      "処理": ["重みを返す"],
      "引数": {},
      "戻り値": {"weights": "V（行優先）"},
      "副作用": {},
      "エラー": {}
    } */
    [[nodiscard]] const std::vector<double>& predictor_weights() const noexcept;

    /* {
      "責務": {"target_weights": "EMA 教師の重みを返す"},
      "処理": ["重みを返す"],
      "引数": {},
      "戻り値": {"weights": "W_ema（行優先）"},
      "副作用": {},
      "エラー": {}
    } */
    [[nodiscard]] const std::vector<double>& target_weights() const noexcept;

    /* {
      "責務": {"set_online_weights": "オンライン重みを差し替える（勾配検査と復元に使う）"},
      "処理": ["W と V の件数を検査する", "値を差し替える"],
      "引数": {"encoder": "W（latent_dim × input_dim）", "predictor": "V（latent_dim × (latent_dim + action_dim)）"},
      "戻り値": {},
      "副作用": {"encoder": "W を差し替える", "predictor": "V を差し替える"},
      "エラー": {"invalid_argument": "件数が一致しない、または非有限値を含む"}
    } */
    void set_online_weights(std::span<const double> encoder, std::span<const double> predictor);

  private:
    LatentJepaConfig config_{};
    std::vector<double> encoder_{};
    std::vector<double> predictor_{};
    std::vector<double> target_{};
};

}  // namespace kadoka::latent_jepa
