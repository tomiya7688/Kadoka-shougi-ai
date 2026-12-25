#pragma once

/* {
  "責務": "Self-Consistency / Multi-sample Deliberation（#257）の候補手選択を提供する。独立に生成した複数の候補手と評価trajectoryから、一致度と分散をconfidenceとして求め、最終的な候補手は多数決ではなく再評価値で選ぶ",
  "依存": [
    "標準ライブラリのみ"
  ]
} */

#include <cstddef>
#include <functional>
#include <span>
#include <string>
#include <vector>

namespace kadoka::deliberation {

/* {
  "責務": {
    "TrajectorySample": "1回の独立したサンプルが提案した候補手と、そのサンプル自身の評価trajectoryの評価値を保持する"
  },
  "処理": [
    "候補手と評価値を値のまま保持する"
  ],
  "フィールド": {
    "move": "候補手の識別子（空文字は不可）",
    "value_cp": "そのサンプルの評価値（centipawn、手番側から見て高いほど良い、有限値）"
  }
} */
struct TrajectorySample {
    std::string move;
    double value_cp = 0.0;
};

/* {
  "責務": {
    "ReEvaluator": "候補手1つを value モデルまたは探索で再評価し、評価値（centipawn、有限値）を返す関数の型。多数決では選ばず、この値で最終候補を決める"
  },
  "引数": {
    "move": "再評価する候補手"
  },
  "戻り値": {
    "value_cp": "再評価値（centipawn、有限値）"
  }
} */
using ReEvaluator = std::function<double(const std::string& move)>;

/* {
  "責務": {
    "SampleDrawer": "独立サンプル1件を生成する関数の型。確率的 policy / model への接続は呼び出し側が行う（未実装、依存: stochastic policy または model の推論 API）"
  },
  "引数": {
    "index": "生成するサンプルの番号（0以上、sample_count 未満）。呼び出しごとに独立な乱数源を使うのは呼び出し側の責任"
  },
  "戻り値": {
    "sample": "候補手と評価値を持つサンプル（候補手は空文字不可、評価値は有限値）"
  }
} */
using SampleDrawer = std::function<TrajectorySample(std::size_t index)>;

/* {
  "責務": {
    "DeliberationOptions": "候補手選択と根拠の抽出に使うv1の基準値を保持する"
  },
  "フィールド": {
    "seed_limit": "search seeds として返す候補手の最大数（1以上）",
    "rare_share_threshold": "稀な候補とみなす得票率の上限（0以上1以下）。これ未満の得票率の候補が稀な候補",
    "rare_margin_cp": "稀な候補の再評価値が選択手からこの値（cp）以内なら、稀な代替として残す（0以上の有限値）",
    "spread_scale_cp": "分散を信頼度へ変換する基準（cp、正の有限値）。CONFIDENCE_SCORER_V1 の候補差の基準100cpに揃える"
  }
} */
struct DeliberationOptions {
    std::size_t seed_limit = 3;
    double rare_share_threshold = 0.25;
    double rare_margin_cp = 50.0;
    double spread_scale_cp = 100.0;
};

/* {
  "責務": {
    "CandidateSummary": "同じ候補手を提案したサンプルの集計と、その再評価値を保持する"
  },
  "フィールド": {
    "move": "候補手",
    "votes": "この候補手を提案したサンプル数",
    "vote_share": "得票率（votes / サンプル総数）",
    "mean_value_cp": "この候補手を提案したサンプルの評価値の平均（cp）",
    "spread_cp": "同じ評価値の母標準偏差（cp）。分散が大きいほど評価が不安定",
    "reevaluated_cp": "ReEvaluator が返した再評価値（cp）"
  }
} */
struct CandidateSummary {
    std::string move;
    std::size_t votes = 0;
    double vote_share = 0.0;
    double mean_value_cp = 0.0;
    double spread_cp = 0.0;
    double reevaluated_cp = 0.0;
};

/* {
  "責務": {
    "DeliberationResult": "選択した候補手、confidence、稀な代替と search seeds を保持する"
  },
  "フィールド": {
    "selected_move": "再評価値が最も高い候補手（同点は得票数、次に候補手名の昇順で決める）",
    "agreement_rate": "選択手の得票率（一致度）",
    "spread_cp": "選択手のサンプル評価値の母標準偏差（cp）",
    "spread_confidence": "分散を 1 / (1 + spread_cp / spread_scale_cp) で0から1へ変換した値",
    "confidence": "一致度と分散由来の値の単純平均（0から1）",
    "uncertainty": "confidenceの補数（0から1）",
    "candidates": "全候補手の集計。再評価値の降順、得票数の降順、候補手名の昇順",
    "rare_alternatives": "選択手以外で、得票率が閾値未満かつ再評価値が選択手に近い候補手",
    "search_seeds": "Full Engine の探索に渡す候補手。candidates の先頭から seed_limit 件"
  }
} */
struct DeliberationResult {
    std::string selected_move;
    double agreement_rate = 0.0;
    double spread_cp = 0.0;
    double spread_confidence = 0.0;
    double confidence = 0.0;
    double uncertainty = 1.0;
    std::vector<CandidateSummary> candidates;
    std::vector<std::string> rare_alternatives;
    std::vector<std::string> search_seeds;
};

/* {
  "責務": {
    "deliberate": "独立サンプルの候補手を集計し、一致度と分散を confidence とし、最終候補を再評価値で選ぶ。多数決だけでは選ばない"
  },
  "処理": [
    "入力と基準値を検証する",
    "候補手ごとに得票数・平均・母標準偏差を集計する",
    "候補手ごとに ReEvaluator で再評価する（有限値でなければ拒否）",
    "再評価値の降順、得票数の降順、候補手名の昇順で並べる",
    "先頭を選択手とし、一致度と分散から confidence を求める",
    "稀な代替と search seeds を抽出する"
  ],
  "引数": {
    "samples": "独立に生成したサンプルの一覧（空不可）",
    "reevaluate": "候補手を再評価する関数（value モデルまたは探索に接続する。呼び出しは候補手ごとに1回）",
    "options": "v1の基準値"
  },
  "戻り値": {
    "result": "選択手、confidence、候補の集計、稀な代替、search seeds"
  },
  "副作用": [],
  "エラー": [
    "サンプルが空、候補手名が空、評価値が有限でない場合は std::invalid_argument",
    "基準値が範囲外の場合は std::invalid_argument",
    "再評価値が有限でない場合は std::invalid_argument"
  ],
  "補足": "再評価を必須とし、再評価関数が空の場合は std::invalid_argument。同じ入力からは常に同じ結果を返す"
} */
DeliberationResult deliberate(std::span<const TrajectorySample> samples, const ReEvaluator& reevaluate,
                              const DeliberationOptions& options = {});

/* {
  "責務": "独立サンプルの一覧を、呼び出し側が与えた SampleDrawer で生成する（#257）。サンプル間の共有状態は持たない",
  "処理": [
    "sample_count が 1 以上で、draw が空でないことを検証する",
    "index 0 から sample_count - 1 まで draw を1回ずつ呼ぶ",
    "返されたサンプルの候補手が空文字でなく、評価値が有限値であることを検証する"
  ],
  "引数": {
    "sample_count": "生成するサンプル数（1以上）",
    "draw": "サンプル1件を生成する関数（空不可）"
  },
  "戻り値": {
    "samples": "生成順に並んだサンプルの一覧（deliberate の入力にそのまま使える）"
  },
  "副作用": [],
  "エラー": [
    "sample_count が 0 または draw が空の場合は std::invalid_argument",
    "生成されたサンプルの候補手が空、または評価値が有限でない場合は std::invalid_argument"
  ],
  "補足": "独立性（乱数源の分離）は保証しない。確率的 policy への接続は未実装（依存先）。同じ draw からは同じ結果を返す"
} */
std::vector<TrajectorySample> draw_independent_samples(std::size_t sample_count, const SampleDrawer& draw);

} /* namespace kadoka::deliberation */
