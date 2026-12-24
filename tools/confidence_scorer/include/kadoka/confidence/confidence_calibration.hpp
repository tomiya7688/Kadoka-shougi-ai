#pragma once

#include <cstddef>
#include <optional>
#include <string>
#include <vector>

namespace kadoka::confidence {

/* {
  "責務": { "CalibrationSample": "1回の予測について、AIのconfidenceと実測結果を組にして保持する" },
  "フィールド": {
    "game": "ゲーム名。ゲーム別の集計に使う",
    "confidence": "AIが出したconfidence（0から1）",
    "correct": "予測が実測で正しかったか",
    "strength": "強さの実測値（0から1。勝ちは1、引き分けは0.5、負けは0）"
  }
} */
struct CalibrationSample {
    std::string game;
    double confidence = 0.0;
    bool correct = false;
    double strength = 0.0;
};

/* {
  "責務": { "CalibrationBin": "confidenceの区間1つについて、予測値と実測正解率の対応を保持する" },
  "フィールド": {
    "lower": "区間の下端（含む）",
    "upper": "区間の上端（最後の区間だけ1を含む）",
    "count": "区間に入った予測の件数",
    "mean_confidence": "区間内のconfidenceの平均。件数0の時は空",
    "observed_accuracy": "区間内の実測正解率。件数0の時は空"
  }
} */
struct CalibrationBin {
    double lower = 0.0;
    double upper = 0.0;
    std::size_t count = 0;
    std::optional<double> mean_confidence;
    std::optional<double> observed_accuracy;
};

/* {
  "責務": { "CalibrationReport": "実測結果に対するconfidenceの誤差を区間ごとと全体で保持する" },
  "フィールド": {
    "bins": "confidenceの区間ごとの集計",
    "sample_count": "評価した予測の件数",
    "accuracy": "全体の正解率",
    "expected_calibration_error": "区間ごとの|正解率 - 平均confidence|を件数で重み付けした和",
    "brier_score": "confidenceと正解（0か1）の二乗誤差の平均。小さいほど良い"
  }
} */
struct CalibrationReport {
    std::vector<CalibrationBin> bins;
    std::size_t sample_count = 0;
    double accuracy = 0.0;
    double expected_calibration_error = 0.0;
    double brier_score = 0.0;
};

/* {
  "責務": { "CalibrationModel": "confidenceの区間ごとに、過去の実測結果から得た正解率の対応表を保持する" },
  "フィールド": {
    "bin_accuracy": "区間ごとの校正後の正解率。添字は区間番号で、区間は等幅に分かれる",
    "prior_accuracy": "全件の正解率。件数の少ない区間をこの値へ寄せる",
    "sample_count": "対応表を作った予測の件数"
  }
} */
struct CalibrationModel {
    std::vector<double> bin_accuracy;
    double prior_accuracy = 0.0;
    std::size_t sample_count = 0;
};

/* {
  "責務": { "ConformalThreshold": "分割conformal predictionの許容誤差と分位点を保持する" },
  "フィールド": {
    "alpha": "許容する誤り率（0から1の開区間）。正解が予測集合に入る確率は1 - alpha 以上になる",
    "quantile": "較正データの非適合度スコアの分位点。1なら集合は常に両方の結果を含む",
    "calibration_count": "分位点を求めた較正データの件数"
  }
} */
struct ConformalThreshold {
    double alpha = 0.0;
    double quantile = 1.0;
    std::size_t calibration_count = 0;
};

/* {
  "責務": { "ConformalDecision": "予測集合から、予測を採用・保留・却下のどれにするかを表す" },
  "補足": [
    "accept: 予測集合が正解だけを含む。採用してよい",
    "reject: 予測集合が不正解だけを含む。別の手段へ回す",
    "abstain: 予測集合が両方を含むか空。深く探索するなどの保留に使う"
  ]
} */
enum class ConformalDecision { accept, abstain, reject };

/* {
  "責務": { "GameTradeoffPoint": "ゲーム1つと閾値1つについて、回答率・正解率・強さの組を保持する" },
  "フィールド": {
    "game": "ゲーム名",
    "threshold": "confidenceの閾値。この値以上の予測だけに回答する",
    "total_count": "ゲーム内の予測の件数",
    "answered_count": "閾値以上で回答した件数",
    "coverage": "回答率（answered_count / total_count）",
    "accuracy": "回答した予測の正解率。回答が0件の時は空",
    "mean_strength": "回答した予測の強さの平均。回答が0件の時は空"
  }
} */
struct GameTradeoffPoint {
    std::string game;
    double threshold = 0.0;
    std::size_t total_count = 0;
    std::size_t answered_count = 0;
    double coverage = 0.0;
    std::optional<double> accuracy;
    std::optional<double> mean_strength;
};

/* {
  "責務": { "measure_calibration": "実測結果に対してconfidenceの誤差を区間ごとに測る" },
  "処理": [
    "入力を検証する",
    "confidenceを等幅の区間へ振り分ける",
    "区間ごとの平均confidenceと正解率を求める",
    "区間の差を件数で重み付けして期待誤差を求める",
    "Brier scoreと全体の正解率を求める"
  ],
  "引数": {
    "samples": "実測結果の一覧（空は不可）",
    "bin_count": "confidenceを分ける区間の数（1以上）"
  },
  "戻り値": { "report": "区間ごとと全体の校正誤差" },
  "エラー": { "std::invalid_argument": "件数0、bin_count 0、confidenceや強さが有限でないか0から1の外にある場合" }
} */
CalibrationReport measure_calibration(const std::vector<CalibrationSample>& samples, std::size_t bin_count);

/* {
  "責務": { "fit_calibration": "過去の実測結果から、区間ごとの校正後の正解率を学習する" },
  "処理": [
    "入力を検証し、全体の正解率を求める",
    "区間ごとに正解数と件数を数える",
    "件数の少ない区間は全体の正解率を1件分の擬似件数として加えて平均する"
  ],
  "引数": {
    "samples": "較正に使う実測結果の一覧（空は不可）",
    "bin_count": "confidenceを分ける区間の数（1以上）"
  },
  "戻り値": { "model": "区間ごとの校正後の正解率の対応表" },
  "エラー": { "std::invalid_argument": "件数0、bin_count 0、または値が無効な場合" }
} */
CalibrationModel fit_calibration(const std::vector<CalibrationSample>& samples, std::size_t bin_count);

/* {
  "責務": { "calibrate": "confidenceを学習済みの対応表で実測正解率へ写す" },
  "処理": ["confidenceの有限性と範囲を検証する", "所属する区間の校正後の正解率を返す"],
  "引数": {
    "model": "学習済みの対応表（空は不可）",
    "confidence": "AIのconfidence（0から1）"
  },
  "戻り値": { "probability": "校正後の正解率（0から1）" },
  "エラー": { "std::invalid_argument": "対応表が空、またはconfidenceが無効な場合" }
} */
double calibrate(const CalibrationModel& model, double confidence);

/* {
  "責務": { "fit_conformal": "較正データの非適合度から、許容誤り率に対応する分位点を求める" },
  "処理": [
    "alphaと入力を検証する",
    "各予測の校正後の正解率と結果の差を非適合度スコアとして求める",
    "スコアを昇順に並べ、ceil((n + 1)(1 - alpha))番目の値を分位点とする",
    "その番号が件数を超える時は分位点を1にする"
  ],
  "引数": {
    "model": "confidenceを校正する対応表",
    "samples": "較正データ（空は不可）",
    "alpha": "許容する誤り率（0より大きく1未満）"
  },
  "戻り値": { "threshold": "分位点と許容誤り率" },
  "エラー": { "std::invalid_argument": "alphaが範囲外、件数0、または値が無効な場合" },
  "補足": [
    "較正データと評価データが交換可能であることを前提とする分割conformal predictionの有限標本補正を使う",
    "ceilの計算には1e-12の許容を入れ、浮動小数点の誤差で番号が1つ増えないようにする"
  ]
} */
ConformalThreshold fit_conformal(const CalibrationModel& model, const std::vector<CalibrationSample>& samples,
                                 double alpha);

/* {
  "責務": { "decide_conformal": "confidenceの予測集合から採用・保留・却下を決める" },
  "処理": [
    "校正後の正解率を求める",
    "非適合度が分位点以下となる結果（0と1）を集める",
    "集合が正解だけならaccept、不正解だけならreject、それ以外はabstainを返す"
  ],
  "引数": {
    "model": "confidenceを校正する対応表",
    "threshold": "fit_conformalで得た分位点",
    "confidence": "AIのconfidence（0から1）"
  },
  "戻り値": { "decision": "採用・保留・却下の判定" },
  "エラー": { "std::invalid_argument": "対応表が空、またはconfidenceが無効な場合" }
} */
ConformalDecision decide_conformal(const CalibrationModel& model, const ConformalThreshold& threshold,
                                   double confidence);

/* {
  "責務": { "measure_conformal_coverage": "予測集合が実測結果を含んだ割合を測る" },
  "処理": [
    "入力を検証する",
    "各予測の非適合度が分位点以下なら、その結果は予測集合に含まれると数える",
    "含まれた割合を返す"
  ],
  "引数": {
    "model": "confidenceを校正する対応表",
    "threshold": "fit_conformalで得た分位点",
    "samples": "評価に使う実測結果（較正と別のデータが望ましい。空は不可）"
  },
  "戻り値": { "coverage": "予測集合が正解を含んだ割合（0から1）" },
  "エラー": { "std::invalid_argument": "件数0、対応表が空、または値が無効な場合" }
} */
double measure_conformal_coverage(const CalibrationModel& model, const ConformalThreshold& threshold,
                                  const std::vector<CalibrationSample>& samples);

/* {
  "責務": { "ConformalGameCoverage": "ゲーム1つについて、予測集合が正解を含んだ件数と割合を保持する" },
  "フィールド": {
    "game": "ゲーム名",
    "total_count": "ゲーム内の評価件数",
    "covered_count": "予測集合が正解を含んだ件数",
    "coverage": "被覆率（covered_count / total_count）"
  }
} */
struct ConformalGameCoverage {
    std::string game;
    std::size_t total_count = 0;
    std::size_t covered_count = 0;
    double coverage = 0.0;
};

/* {
  "責務": { "measure_conformal_coverage_by_game": "予測集合が実測結果を含んだ割合を、ゲームごとに測る" },
  "処理": [
    "入力を検証する",
    "ゲーム名の順に予測を分ける",
    "各予測の非適合度が分位点以下なら、そのゲームの被覆件数として数える",
    "ゲームごとの被覆件数と割合を返す"
  ],
  "引数": {
    "model": "confidenceを校正する対応表",
    "threshold": "fit_conformalで得た分位点",
    "samples": "評価に使う実測結果（空は不可）"
  },
  "戻り値": { "coverages": "ゲーム名の順に並んだ被覆率の一覧" },
  "エラー": { "std::invalid_argument": "件数0、または値が無効な場合" }
} */
std::vector<ConformalGameCoverage> measure_conformal_coverage_by_game(const CalibrationModel& model,
                                                                      const ConformalThreshold& threshold,
                                                                      const std::vector<CalibrationSample>& samples);

/* {
  "責務": { "tradeoff_by_game": "ゲームごと・閾値ごとに回答率、正解率、強さの関係を測る" },
  "処理": [
    "入力を検証する",
    "ゲーム名の順に予測を分ける",
    "閾値ごとに、confidenceが閾値以上の予測を回答として数える",
    "回答率、回答の正解率、回答の強さの平均を求める"
  ],
  "引数": {
    "samples": "実測結果の一覧（空は不可）",
    "thresholds": "比較する閾値の一覧（空は不可。各値は0から1）"
  },
  "戻り値": { "points": "ゲーム名の順、閾値は引数の順に並んだ点の一覧" },
  "エラー": { "std::invalid_argument": "件数0、閾値が空、または値が無効な場合" },
  "補足": ["閾値はconfidenceに対して直接掛ける。校正後の値を使う場合は呼び出し側で校正してから渡す"]
} */
std::vector<GameTradeoffPoint> tradeoff_by_game(const std::vector<CalibrationSample>& samples,
                                                const std::vector<double>& thresholds);

} /* namespace kadoka::confidence */
