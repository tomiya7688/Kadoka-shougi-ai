#pragma once

/* {
  "責務": "内部表現に特定の性質（例えば駒の位置・玉の安全度）が線形に読み取れるかを診断する純粋部分を提供する。最小二乗の線形プローブで重みを求め、正答率と決定係数を返す。NN の内部表現の取得・学習・Core への接続は未実装（依存: 学習基盤 / Core。#289）",
  "依存": [
    "kadoka_shogi_minimax_regret（連立一次方程式の解法 solve_linear_system）"
  ]
} */

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace kadoka::representation_probe {

/* {
  "責務": {
    "ProbeSample": "1件の診断データ（内部表現の特徴の列と、調べたい性質の正解ラベル）を保持する"
  },
  "フィールド": {
    "features": "内部表現の特徴の列（有限値）",
    "label": "正解ラベル（有限値。正答率は四捨五入した値の一致で測る）"
  }
} */
struct ProbeSample {
    std::vector<double> features;
    double label = 0.0;
};

/* {
  "責務": {
    "ProbeResult": "線形プローブの診断結果（重み・件ごとの予測・決定係数・正答率）を保持する"
  },
  "フィールド": {
    "weights": "切片と特徴の重み（先頭が切片）",
    "predictions": "学習データの各件の予測値（入力と同じ順）",
    "r_squared": "決定係数（1 が完全な一致、0 以下は平均以下の予測）",
    "accuracy": "正答率（0 以上 1 以下。予測と正解をそれぞれ四捨五入した値が一致した件数の割合）"
  }
} */
struct ProbeResult {
    std::vector<double> weights;
    std::vector<double> predictions;
    double r_squared = 0.0;
    double accuracy = 0.0;
};

/* {
  "責務": {
    "evaluate_linear_probe": "特徴と正解ラベルから最小二乗で重みを求め、学習データ上の決定係数と正答率を返す"
  },
  "処理": [
    "件数が1以上で、特徴の数が揃い、値が有限かを検証する",
    "切片の列を先頭に置いた正規方程式 X^T X w = X^T y を組む",
    "共通の連立一次方程式の解法で重みを求める",
    "各件の予測値を求め、決定係数と正答率を計算する"
  ],
  "引数": {
    "samples": "診断データの列"
  },
  "戻り値": {
    "result": "重み・予測値・決定係数・正答率"
  },
  "副作用": [],
  "エラー": [
    "件数0・特徴の数の不一致・非有限値は invalid_argument、解けない（特異。特徴が共線または件数が不足）場合は runtime_error"
  ],
  "補足": [
    "罰則（リッジ）は設けず、純粋な最小二乗とする。特異になる場合は診断の対象外として拒否する",
    "評価は学習データ上の値（学習と評価を分けた汎化の診断は後続。#289）",
    "決定係数の正解が全件同じ（分散0）の場合は、予測が正解と一致すれば 1、そうでなければ 0 とする"
  ]
} */
[[nodiscard]] ProbeResult evaluate_linear_probe(std::span<const ProbeSample> samples);

/* {
  "責務": {
    "verify_probe_result": "診断結果が入力の件数と一致し、すべての値が有限で範囲内かを検査する"
  },
  "処理": [
    "予測値の件数が入力の件数と一致するかを検証する",
    "重み・予測値・決定係数が有限かを検証する",
    "正答率が0以上1以下かを検証する"
  ],
  "引数": {
    "result": "検査する診断結果",
    "sample_count": "入力の件数"
  },
  "戻り値": [],
  "副作用": [],
  "エラー": [
    "件数の不一致・非有限値・正答率の範囲外は invalid_argument"
  ]
} */
void verify_probe_result(const ProbeResult& result, std::size_t sample_count);

/* {
  "責務": {
    "ProbeScore": "1つの評価データ上の決定係数と正答率を保持する"
  },
  "フィールド": {
    "r_squared": "決定係数（評価データ上。1 が完全な一致）",
    "accuracy": "正答率（0 以上 1 以下）"
  }
} */
struct ProbeScore {
    double r_squared = 0.0;
    double accuracy = 0.0;
};

/* {
  "責務": {
    "CrossValidationResult": "交差検証の各分割の評価と、その平均を保持する"
  },
  "フィールド": {
    "folds": "分割ごとの評価（分割の番号順）",
    "mean_r_squared": "分割ごとの決定係数の平均",
    "mean_accuracy": "分割ごとの正答率の平均"
  }
} */
struct CrossValidationResult {
    std::vector<ProbeScore> folds;
    double mean_r_squared = 0.0;
    double mean_accuracy = 0.0;
};

/* {
  "責務": {
    "evaluate_held_out_probe": "学習データだけで重みを求め、別の評価データ上で決定係数と正答率を測る（汎化の診断）"
  },
  "処理": [
    "学習データで evaluate_linear_probe により重みを求める",
    "評価データの各件を、その重みで予測して決定係数と正答率を測る"
  ],
  "引数": {
    "train": "重みを求めるための学習データ",
    "test": "評価に使う、学習に含めなかったデータ"
  },
  "戻り値": {
    "result": "重み・評価データ上の予測値・決定係数・正答率（予測値は評価データの件数と同じ）"
  },
  "副作用": [],
  "エラー": [
    "評価データの件数0・特徴の数の不一致・非有限値は invalid_argument。学習データが特異なときは runtime_error"
  ],
  "補足": [
    "評価データの決定係数は評価データ自身の平均を基準にする（学習データの平均は使わない）",
    "評価データの正解が全件同じ場合の決定係数は、evaluate_linear_probe と同じ規則に従う",
    "同じ対局や同じ局面由来のデータを学習と評価に分けると漏れが生じるため、分け方は呼び出し側が決める（#289）"
  ]
} */
[[nodiscard]] ProbeResult evaluate_held_out_probe(std::span<const ProbeSample> train,
                                                  std::span<const ProbeSample> test);

/* {
  "責務": {
    "cross_validate_linear_probe": "データを fold_count 個の分割に分け、各分割を評価データとして汎化の決定係数と正答率を測り、平均を返す"
  },
  "処理": [
    "件数と分割数（2以上、件数以下）を検証する",
    "各件の分割番号を assign_fold_ids で決める（件数の順に 0, 1, ... と循環させる）",
    "分割ごとに、その分割以外を学習、その分割を評価として evaluate_held_out_probe を呼ぶ",
    "分割ごとの決定係数と正答率の平均を求める"
  ],
  "引数": {
    "samples": "診断データの列",
    "fold_count": "分割の数（2 以上で件数以下）"
  },
  "戻り値": {
    "result": "分割ごとの評価と、その平均"
  },
  "副作用": [],
  "エラー": [
    "件数0・分割数が2未満または件数超過・特徴の数の不一致・非有限値は invalid_argument。いずれかの分割の学習データが特異なときは runtime_error"
  ],
  "補足": [
    "分割は件数の順に循環させる決定的な割り当てで、乱数は使わない",
    "件数の順に並んだデータで偏りがある場合は、呼び出し側が並べ替えてから渡す"
  ]
} */
[[nodiscard]] CrossValidationResult cross_validate_linear_probe(std::span<const ProbeSample> samples,
                                                                std::size_t fold_count);

/* {
  "責務": {
    "assign_fold_ids": "各件の分割番号（0 から fold_count - 1 の循環）を返す"
  },
  "処理": [
    "件数の番号 i に対して i を fold_count で割った余りを分割番号とする"
  ],
  "引数": {
    "sample_count": "件数",
    "fold_count": "分割の数（1 以上）"
  },
  "戻り値": {
    "fold_ids": "各件の分割番号（入力と同じ順）"
  },
  "副作用": [],
  "エラー": [
    "分割数が0なら invalid_argument"
  ]
} */
[[nodiscard]] std::vector<std::size_t> assign_fold_ids(std::size_t sample_count, std::size_t fold_count);

/* {
  "責務": {
    "assign_group_fold_ids": "同じ群（同じ対局・同じ局面由来など）の件を同じ分割に入れ、学習と評価の漏れを防ぐ分割番号を返す"
  },
  "処理": [
    "群の鍵を出現順に 0, 1, ... の群番号へ直す",
    "各件の分割番号を、その件の群番号を fold_count で割った余りとする"
  ],
  "引数": {
    "group_keys": "各件の群の鍵（入力と同じ順。同じ値は同じ群）",
    "fold_count": "分割の数（1 以上）"
  },
  "戻り値": {
    "fold_ids": "各件の分割番号（入力と同じ順）"
  },
  "副作用": [],
  "エラー": [
    "分割数が0なら invalid_argument"
  ],
  "補足": [
    "乱数は使わず、群の出現順で決まる決定的な割り当てとする（既定値の理由は doc/ai/REPRESENTATION_PROBE_DEFAULTS_V1.md）",
    "群の数が分割数より少ないと空の分割が生じるため、cross_validate_grouped_probe が拒否する"
  ]
} */
[[nodiscard]] std::vector<std::size_t> assign_group_fold_ids(std::span<const std::uint64_t> group_keys,
                                                             std::size_t fold_count);

/* {
  "責務": {
    "cross_validate_grouped_probe": "同じ群の件を同じ分割に入れて交差検証し、群をまたぐ漏れのない汎化の決定係数と正答率を返す"
  },
  "処理": [
    "件数・特徴の数・分割数を検証し、群の数が分割数以上かを確かめる",
    "assign_group_fold_ids で各件の分割番号を決める",
    "分割ごとに evaluate_held_out_probe で評価し、決定係数と正答率の平均を求める"
  ],
  "引数": {
    "samples": "診断データの列",
    "group_keys": "各件の群の鍵（samples と同じ件数）",
    "fold_count": "分割の数（2 以上で群の数以下）"
  },
  "戻り値": {
    "result": "分割ごとの評価と、その平均"
  },
  "副作用": [],
  "エラー": [
    "件数0・群の鍵と件数の不一致・分割数が2未満または群の数超過・特徴の数の不一致・非有限値は invalid_argument。いずれかの分割の学習データが特異なときは runtime_error"
  ],
  "補足": [
    "群の鍵は呼び出し側が決める（例: 対局 ID や局面の元データの ID）。仕様の詳細は doc/ai/REPRESENTATION_PROBE_DEFAULTS_V1.md"
  ]
} */
[[nodiscard]] CrossValidationResult cross_validate_grouped_probe(std::span<const ProbeSample> samples,
                                                                 std::span<const std::uint64_t> group_keys,
                                                                 std::size_t fold_count);

/* {
  "責務": {
    "ProbeDiagnosis": "線形プローブの世代間の診断結果（問題なし・negative transfer・feature collapse）を表す"
  },
  "値": {
    "Stable": "明らかな問題は見つからない",
    "NegativeTransfer": "前の世代より決定係数が閾値以上に下がった（negative transfer の疑い）",
    "FeatureCollapse": "予測値のばらつきが正解のばらつきに比べて閾値未満に縮んだ（feature collapse の疑い）"
  }
} */
enum class ProbeDiagnosis {
    Stable,
    NegativeTransfer,
    FeatureCollapse,
};

/* {
  "責務": {
    "DiagnosisThresholds": "診断の判定に使うしきい値を保持する"
  },
  "フィールド": {
    "max_r_squared_drop": "前の世代に対する決定係数の下がり幅の上限（これを超えると negative transfer）。仮の値 #289",
    "min_prediction_variance_ratio": "予測値の分散と正解の分散の比の下限（これ未満で feature collapse）。仮の値 #289"
  },
  "補足": [
    "既定値の理由と退けた案は doc/ai/REPRESENTATION_PROBE_DEFAULTS_V1.md に書く"
  ]
} */
struct DiagnosisThresholds {
    double max_r_squared_drop = 0.05;            // 仮の値 #289
    double min_prediction_variance_ratio = 0.01; // 仮の値 #289
};

/* {
  "責務": {
    "prediction_variance_ratio": "予測値の母分散と正解の母分散の比を返し、表現が性質の変化を保っているかの目安にする"
  },
  "処理": [
    "予測値と正解の件数が一致し、1件以上で値が有限かを検証する",
    "正解の母分散が0なら 1 を返す（崩壊と判定できないため）",
    "予測値の母分散を正解の母分散で割って返す"
  ],
  "引数": {
    "predictions": "線形プローブの予測値",
    "labels": "正解ラベル（予測値と同じ件数）"
  },
  "戻り値": {
    "ratio": "予測値の分散と正解の分散の比（0 以上）"
  },
  "副作用": [],
  "エラー": [
    "件数の不一致・0件・非有限値は invalid_argument"
  ]
} */
[[nodiscard]] double prediction_variance_ratio(std::span<const double> predictions, std::span<const double> labels);

/* {
  "責務": {
    "judge_probe_transfer": "前後の世代の決定係数と予測値のばらつきから、線形プローブの診断結果を1つ返す"
  },
  "処理": [
    "thresholds の値が有効（下がり幅は0以上、比は0以上）かを検証する",
    "予測値のばらつきの比が下限未満なら FeatureCollapse を返す",
    "決定係数の下がり幅が上限を超えれば NegativeTransfer を返す",
    "それ以外は Stable を返す"
  ],
  "引数": {
    "previous": "前の世代の決定係数と正答率",
    "current": "現在の世代の決定係数と正答率",
    "variance_ratio": "現在の世代の prediction_variance_ratio の値",
    "thresholds": "判定のしきい値"
  },
  "戻り値": {
    "diagnosis": "診断結果（崩壊を優先して判定する）"
  },
  "副作用": [],
  "エラー": [
    "しきい値が負・非有限、または variance_ratio が負・非有限なら invalid_argument"
  ],
  "補足": [
    "崩壊を先に判定する。崩壊していれば決定係数の下がりは崩壊の結果とみなす",
    "正答率は判定に使わない（四捨五入の境界に敏感なため。決定係数で判定する）"
  ]
} */
[[nodiscard]] ProbeDiagnosis judge_probe_transfer(const ProbeScore& previous, const ProbeScore& current,
                                                  double variance_ratio, const DiagnosisThresholds& thresholds);

} // namespace kadoka::representation_probe
