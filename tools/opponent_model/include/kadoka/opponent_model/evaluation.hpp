#pragma once

/* {
  "責務": "トラップネズミ（#307）の評価の純粋部分を提供する。信頼度の較正、対局の A/B 搾取利得、対戦表、未知相手の held-out 分割、罠の失敗と最悪ケース回帰、モデル版の指紋を扱う",
  "依存": ["標準ライブラリのみ"],
  "補足": "対局の実行・League 登録・AI Pool 接続は含まない。それらは未実装（依存: #307 の対局評価基盤、#16 League）"
} */

#include "kadoka/opponent_model/opponent_model.hpp"

#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace kadoka::opponent_model {

/* {
  "責務": "信頼度の予測と実際の結果の組を表す。較正の評価に使う",
  "フィールド": {
    "predicted": "予測確率（0以上1以下。搾取が効く確率など）",
    "occurred": "予測した事象が実際に起きたか"
  }
} */
struct CalibrationSample {
    double predicted = 0.0;
    bool occurred = false;
};

/* {
  "責務": "較正の区間1つ分の集計を表す",
  "フィールド": {
    "lower": "区間の下端（含む）",
    "upper": "区間の上端（1の区間のみ含む、それ以外は含まない）",
    "count": "区間に入った標本数",
    "mean_predicted": "区間内の予測確率の平均（標本が無ければ0）",
    "observed_rate": "区間内で事象が起きた割合（標本が無ければ0）"
  }
} */
struct CalibrationBin {
    double lower = 0.0;
    double upper = 0.0;
    std::size_t count = 0;
    double mean_predicted = 0.0;
    double observed_rate = 0.0;
};

/* {
  "責務": "信頼度の較正結果（区間ごとの集計と誤差の要約）を保持する",
  "フィールド": {
    "bins": "等幅の区間ごとの集計（下端の昇順）",
    "expected_calibration_error": "標本数で重み付けした |平均予測 - 実測割合| の和（標本が無ければ0）",
    "max_calibration_error": "標本が1つ以上ある区間の |平均予測 - 実測割合| の最大値（無ければ0）",
    "sample_count": "総標本数"
  }
} */
struct CalibrationReport {
    std::vector<CalibrationBin> bins;
    double expected_calibration_error = 0.0;
    double max_calibration_error = 0.0;
    std::size_t sample_count = 0;
};

/* {
  "責務": "信頼度の予測と実測の一致度を等幅区間で評価する。標本の偏りを見る診断として使い、初期値の根拠にはしない",
  "処理": [
    "入力と区間数を検証する",
    "予測確率を区間へ割り当てる（1.0 は最後の区間へ入れる）",
    "区間ごとに平均予測と実測割合を求める",
    "標本数で重み付けした誤差と最大誤差を求める"
  ],
  "引数": {
    "samples": "予測と結果の組。空でも良い",
    "bin_count": "区間数（1以上）"
  },
  "戻り値": "区間ごとの集計と誤差の要約",
  "副作用": "なし",
  "エラー": "bin_count が0、予測が非有限または0〜1の範囲外なら std::invalid_argument",
  "補足": "標本が空なら誤差は0で sample_count は0になる"
} */
CalibrationReport compute_calibration(const std::vector<CalibrationSample>& samples, std::size_t bin_count);

/* {
  "責務": "1局の結果（0.0 負け、0.5 引き分け、1.0 勝ち）を表す",
  "フィールド": {
    "opponent_id": "相手の識別子（空文字は不可）",
    "baseline_score": "Opponent Modeling OFF（同一 Base Engine）の得点",
    "exploit_score": "Opponent Modeling ON の得点"
  }
} */
struct PairedGame {
    std::string opponent_id;
    double baseline_score = 0.0;
    double exploit_score = 0.0;
};

/* {
  "責務": "搾取利得（ON - OFF）の統計量を保持する",
  "フィールド": {
    "games": "対局数",
    "mean_gain": "1局あたりの搾取利得の平均",
    "standard_error": "平均の標準誤差（標本の不偏分散から求める）",
    "ci_low": "95%信頼区間の下端（正規近似）",
    "ci_high": "95%信頼区間の上端（正規近似）"
  }
} */
struct ExploitGainReport {
    std::size_t games = 0;
    double mean_gain = 0.0;
    double standard_error = 0.0;
    double ci_low = 0.0;
    double ci_high = 0.0;
};

/* {
  "責務": "同一 Base Engine の OFF と ON の対局から、搾取利得の平均と95%信頼区間を求める",
  "処理": [
    "各局の得点を検証する",
    "利得 = exploit_score - baseline_score を局ごとに求める",
    "平均、不偏分散、標準誤差を求める",
    "平均 ± 1.96 × 標準誤差 を信頼区間とする"
  ],
  "引数": {"games": "同じ条件で対にした対局。2局以上必要"},
  "戻り値": "搾取利得の統計量",
  "副作用": "なし",
  "エラー": "対局数が2未満、得点が0〜1の範囲外または非有限、相手IDが空なら std::invalid_argument",
  "補足": "正規近似の95%は標本が少ない時に粗くなる。確定の判断は十分な対局数で行う（#307）"
} */
ExploitGainReport measure_exploit_gain(const std::vector<PairedGame>& games);

/* {
  "責務": "相手どうしの対戦表（行の相手に対する勝率）を保持する",
  "処理": ["記録された得点を相手IDの組ごとに合計し、行と列の反対側も補完して勝率を返す"],
  "フィールド": {
    "cells_": "(行, 列) ごとの得点の合計と対局数。行の視点で保持する"
  }
} */
class MatchupMatrix {
  public:
    /* {
      "責務": "1局の結果を対戦表へ記録する",
      "処理": ["得点と相手IDを検証し、行の視点と列の視点の両方へ加算する"],
      "引数": {
        "row": "行の相手ID（列と異なること）",
        "column": "列の相手ID",
        "score": "行の相手から見た得点（0.0〜1.0）"
      },
      "戻り値": "なし",
      "副作用": "内部の集計を更新する",
      "エラー": "IDが空・同一、得点が範囲外または非有限なら std::invalid_argument",
      "補足": "同じ組に対する複数の記録は平均される"
    } */
    void record(const std::string& row, const std::string& column, double score);

    /* {
      "責務": "行の相手が列の相手に対して得た平均得点（勝率）を返す",
      "処理": ["記録が無い組なら空を返す", "合計を対局数で割る"],
      "引数": {"row": "行の相手ID", "column": "列の相手ID"},
      "戻り値": "平均得点。記録が無ければ std::nullopt",
      "副作用": "なし",
      "エラー": "なし",
      "補足": "記録の無い組を0と誤認しないよう optional で返す"
    } */
    std::optional<double> win_rate(const std::string& row, const std::string& column) const;

    /* {
      "責務": "対戦表に現れる相手IDを昇順で返す",
      "処理": ["内部の集計のキーから重複なしで集める"],
      "引数": {},
      "戻り値": "相手IDの昇順の一覧",
      "副作用": "なし",
      "エラー": "なし",
      "補足": "family 別の集計はこの一覧を使って呼び出し側で行う"
    } */
    std::vector<std::string> opponent_ids() const;

  private:
    /* {
      "責務": "(行, 列) の得点合計と対局数を保持する",
      "フィールド": {"score_sum": "得点の合計", "games": "対局数"}
    } */
    struct Cell {
        double score_sum = 0.0;
        std::size_t games = 0;
    };

    std::map<std::pair<std::string, std::string>, Cell> cells_;
};

/* {
  "責務": "相手IDの分割結果（学習用と held-out 用）を保持する",
  "フィールド": {
    "train": "学習に使う相手ID（昇順）",
    "heldout": "held-out に使う相手ID（昇順）"
  }
} */
struct HeldOutSplit {
    std::vector<std::string> train;
    std::vector<std::string> heldout;
};

/* {
  "責務": "未知相手の検証のため、相手IDを学習用と held-out 用に決定的に分ける",
  "処理": [
    "IDの空と重複を検証する",
    "seed と ID から 64bit の FNV-1a ハッシュを作る",
    "ハッシュの昇順で先頭 heldout_count 個を held-out にする",
    "両方を ID の昇順に並べて返す"
  ],
  "引数": {
    "opponent_ids": "相手IDの一覧（重複不可）",
    "heldout_count": "held-out の相手数（1以上、かつ総数より小さいこと）",
    "seed": "分割の種。同じ種と一覧なら同じ分割になる"
  },
  "戻り値": "学習用と held-out 用の分割。両者は互いに素",
  "副作用": "なし",
  "エラー": "IDが空・重複、heldout_count が範囲外なら std::invalid_argument",
  "補足": "相手IDの暗記と未知相手への適応を分けて評価するための入口。held-out を学習に混ぜないことは呼び出し側の責務"
} */
HeldOutSplit split_held_out(const std::vector<std::string>& opponent_ids, std::size_t heldout_count,
                            std::uint64_t seed);

/* {
  "責務": "罠（搾取）を選んだ1局の結果を表す。基準手の結果と比べて失敗と回帰を判定する",
  "フィールド": {
    "trap_applied": "搾取（基準手以外）を実際に選んだか",
    "baseline_score": "基準手で指した場合の得点（0.0〜1.0）",
    "trap_score": "実際の得点（0.0〜1.0）"
  }
} */
struct TrapResult {
    bool trap_applied = false;
    double baseline_score = 0.0;
    double trap_score = 0.0;
};

/* {
  "責務": "罠の失敗率と最悪ケースの回帰を要約する。Safe Exploitation の監視値",
  "フィールド": {
    "applied_count": "搾取を選んだ局数",
    "trap_failure_rate": "搾取を選んだ局のうち得点が基準を下回った割合（applied_count が0なら0）",
    "worst_case_regression": "全局の (trap_score - baseline_score) の最小値。回帰が無ければ0以上の値になる",
    "regression_count": "(trap_score - baseline_score) が -max_regression を下回った局数"
  }
} */
struct TrapRiskReport {
    std::size_t applied_count = 0;
    double trap_failure_rate = 0.0;
    double worst_case_regression = 0.0;
    std::size_t regression_count = 0;
};

/* {
  "責務": "罠の失敗率と最悪ケースの回帰を、局の結果から求める",
  "処理": [
    "入力と閾値を検証する",
    "搾取を選んだ局のうち trap_score < baseline_score の割合を求める",
    "全局の差の最小値を求める",
    "差が -max_regression を下回る局数を数える"
  ],
  "引数": {
    "results": "局ごとの結果。空でも良い（その場合は全て0）",
    "max_regression": "回帰とみなす下振れの大きさ（0以上の有限値、単位は得点）"
  },
  "戻り値": "罠の失敗と最悪ケースの要約",
  "副作用": "なし",
  "エラー": "得点が0〜1の範囲外または非有限、max_regression が負または非有限なら std::invalid_argument",
  "補足": "最悪ケースは1局の値で判断する。平均で隠さない"
} */
TrapRiskReport evaluate_trap_risk(const std::vector<TrapResult>& results, double max_regression);

/* {
  "責務": "モデル版の指紋（checkpoint の識別子）を、設定と版名から決定的に作る",
  "処理": [
    "版名が空でないことを検証する",
    "設定の各値を %.17g の固定表記で連結する",
    "版名と連結文字列の FNV-1a 64bit ハッシュを返す"
  ],
  "引数": {
    "config": "指紋に含める設定",
    "version": "モデル版名（空文字は不可）"
  },
  "戻り値": "64bit の指紋。同じ設定と版名なら同じ値",
  "副作用": "なし",
  "エラー": "版名が空なら std::invalid_argument",
  "補足": "相手ID（対象の相手）と版（モデルの版）は別物なので、指紋は相手IDを含めない。設定の追加時は連結順を変えないこと"
} */
std::uint64_t model_fingerprint(const ModelConfig& config, std::string_view version);

} // namespace kadoka::opponent_model
