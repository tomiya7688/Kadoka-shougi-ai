#pragma once

#include <cstddef>
#include <span>
#include <vector>

namespace kadoka::confidence {

/* {
  "責務": {"CalibrationSample": "予測確率と実際の結果の1組（較正の入力）"},
  "フィールド": {
    "predicted": "予測確率。0以上1以下の有限値（ConfidenceResult.confidence を想定）",
    "observed": "実際に当たった場合true"
  },
  "補足": ["較正データは対局の実測で集める。収集と接続は Issue #261 の依存先（対局評価 / 学習基盤）で行い、本型は純粋な入力だけを扱う"]
} */
struct CalibrationSample {
    double predicted = 0.0;
    bool observed = false;
};

/* {
  "責務": {"CalibrationOptions": "確率区間の分割数と、区間を使うための最小件数を保持する"},
  "フィールド": {
    "bin_count": "0より大きい区間数。既定値10は等幅の区間（0.1刻み）",
    "min_bin_count": "区間を補正に使うための最小件数。既定値30。未満の区間は補正せず予測値をそのまま返す"
  },
  "補足": [
    "既定値は Issue #261 で確定していない。既存の類似実装（minimax_regret の較正）に固定値が無いため、一般的な期待誤差（ECE）の10区間と、件数の目安30を採用した",
    "値の確定は Issue #261 の対局評価で行う"
  ]
} */
struct CalibrationOptions {
    std::size_t bin_count = 10;
    std::size_t min_bin_count = 30;
};

/* {
  "責務": {"CalibrationBin": "1つの確率区間について、件数・予測平均・実測の割合・補正への使用可否を保持する"},
  "フィールド": {
    "lower": "区間の下端（含む）",
    "upper": "区間の上端（含まない。最後の区間だけ1を含む）",
    "count": "区間に入った件数",
    "mean_predicted": "区間内の予測確率の平均。件数0なら0",
    "observed_rate": "区間内で実際に当たった割合。件数0なら0",
    "usable": "件数がmin_bin_count以上で、補正に使えるならtrue"
  }
} */
struct CalibrationBin {
    double lower = 0.0;
    double upper = 0.0;
    std::size_t count = 0;
    double mean_predicted = 0.0;
    double observed_rate = 0.0;
    bool usable = false;
};

/* {
  "責務": {"CalibrationTable": "区間ごとの実測の割合と、全体の期待誤差を保持する較正表"},
  "フィールド": {
    "options": "作成時の区間設定",
    "bins": "等幅の区間の一覧。添字は floor(predicted * bin_count) と対応する",
    "sample_count": "較正に使った総件数",
    "expected_calibration_error": "件数で重み付けした |予測平均 - 実測割合| の和（使えない区間も含む）"
  }
} */
struct CalibrationTable {
    CalibrationOptions options;
    std::vector<CalibrationBin> bins;
    std::size_t sample_count = 0;
    double expected_calibration_error = 0.0;
};

/* {
  "責務": {"fit_calibration": "予測確率と実際の結果の組から、区間ごとの実測の割合を求めて較正表を作る"},
  "処理": [
    "1: 区間数と最小件数を検証し、入力が空でないことを確かめる",
    "2: 各組の予測確率が有限かつ0以上1以下であることを検証する",
    "3: 予測確率を floor(predicted * bin_count) の添字で区間へ振り分け、件数と当たりの数を数える",
    "4: 件数0でない区間の予測平均と実測の割合を求め、min_bin_count 以上なら usable にする",
    "5: 件数で重み付けした期待誤差を求める"
  ],
  "引数": {
    "samples": "較正データ（予測確率と結果の組）",
    "options": "区間数と最小件数。省略時は既定値"
  },
  "戻り値": {"table": "区間ごとの実測の割合と期待誤差を含む較正表"},
  "エラー": {
    "std::invalid_argument": "samples が空、bin_count または min_bin_count が0、予測確率が無効な場合"
  },
  "補足": [
    "予測確率 1.0 は最後の区間に入る",
    "浮動小数点の丸めにより、境界付近の予測確率が1つ手前の区間に入ることがある。その影響は区間幅に対して小さい"
  ]
} */
CalibrationTable fit_calibration(std::span<const CalibrationSample> samples, const CalibrationOptions& options = {});

/* {
  "責務": {"calibrate_confidence": "較正表を使って予測確率を実測の割合へ補正する"},
  "処理": [
    "1: 較正表の区間が空でなく、予測確率が有限かつ0以上1以下であることを検証する",
    "2: 予測確率が入る区間を求める",
    "3: 区間が usable なら実測の割合を返し、使えなければ予測確率をそのまま返す"
  ],
  "引数": {
    "table": "fit_calibration が作った較正表",
    "predicted": "補正前の予測確率（0以上1以下）"
  },
  "戻り値": {"calibrated": "補正後の確率（0以上1以下）"},
  "副作用": {},
  "エラー": {
    "std::invalid_argument": "区間が空、または予測確率が無効な場合"
  },
  "補足": [
    "件数不足の区間では補正せず、予測確率をそのまま返す。件数の少ない区間の実測割合は信用しないという安全側の既定動作",
    "本関数は対局評価や学習基盤へ接続しない。接続は未実装"
  ]
} */
double calibrate_confidence(const CalibrationTable& table, double predicted);

} // namespace kadoka::confidence
