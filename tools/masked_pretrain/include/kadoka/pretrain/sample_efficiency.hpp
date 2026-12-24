#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>

namespace kadoka::pretrain {

/* {
  "責務": {"CurvePoint": "学習曲線の1点。使った学習サンプル数と、その時点の評価スコアを保持する"},
  "フィールド": {
    "samples": "学習に使った累積サンプル数",
    "score": "評価スコア。有限であること（対局評価の値は依存先が決める）"
  },
  "副作用": {"なし": "値の型であり、外部状態を変更しない"}
} */
struct CurvePoint {
    std::uint64_t samples = 0;
    double score = 0.0;
};

/* {
  "責務": {"PretrainComparison": "scratch と pretrained の学習曲線を、サンプル効率と最終強さの差として保持する"},
  "フィールド": {
    "scratch_samples": "scratch が目標スコアに初めて届いたサンプル数。届かなければ無し",
    "pretrained_samples": "pretrained が目標スコアに初めて届いたサンプル数。届かなければ無し",
    "sample_ratio": "scratch_samples を pretrained_samples で割った値。両方が届き、pretrained_samples が0より大きい時だけ有り",
    "mean_score_gain": "pretrained の平均スコアから scratch の平均スコアを引いた値",
    "final_score_gain": "pretrained の最後のスコアから scratch の最後のスコアを引いた値"
  },
  "副作用": {"なし": "値の型であり、外部状態を変更しない"}
} */
struct PretrainComparison {
    std::optional<std::uint64_t> scratch_samples;
    std::optional<std::uint64_t> pretrained_samples;
    std::optional<double> sample_ratio;
    double mean_score_gain = 0.0;
    double final_score_gain = 0.0;
};

/* {
  "責務": {"samples_to_reach": "学習曲線で、スコアが目標以上になった最初の点のサンプル数を求める"},
  "処理": [
    "1: 曲線が空でなく、サンプル数が狭義に増加し、スコアが有限であることを検証する",
    "2: 先頭から順に、スコアが target 以上の最初の点を探す",
    "3: 見つかった点のサンプル数を返す。見つからなければ無しを返す"
  ],
  "引数": {
    "curve": "学習曲線。サンプル数の昇順に並んでいること",
    "target": "目標スコア。有限であること"
  },
  "戻り値": {"samples": "目標に初めて届いた点のサンプル数。届かなければ無し"},
  "エラー": {
    "invalid_argument": "曲線が空、サンプル数が増加しない、スコアや目標が有限でない場合"
  },
  "副作用": {"なし": "曲線を変更しない"},
  "補足": ["点と点の間は補間しない。届いた時点の観測点をそのまま使い、観測していない途中の値を推測しないため"]
} */
[[nodiscard]] std::optional<std::uint64_t> samples_to_reach(std::span<const CurvePoint> curve, double target);

/* {
  "責務": {"mean_score": "学習曲線を、サンプル数の軸で重み付けした平均スコアに要約する"},
  "処理": [
    "1: 曲線の検証（空でない、2点以上、サンプル数が狭義に増加、スコアが有限）を行う",
    "2: 隣り合う2点ごとに台形の面積を求め、合計する",
    "3: 合計をサンプル数の範囲（最後の点 - 最初の点）で割って返す"
  ],
  "引数": {"curve": "学習曲線。サンプル数の昇順に並び、2点以上であること"},
  "戻り値": {"score": "サンプル数で重み付けした平均スコア"},
  "エラー": {
    "invalid_argument": "曲線が空または1点だけ、サンプル数が増加しない、スコアが有限でない場合"
  },
  "副作用": {"なし": "曲線を変更しない"},
  "補足": ["サンプル数の範囲は、点の間隔が広い曲線ほど大きく重みづけされる。学習の進みを一様に比べるための定義（既定の定義、理由は設計書を参照）"]
} */
[[nodiscard]] double mean_score(std::span<const CurvePoint> curve);

/* {
  "責務": {"compare_pretraining": "scratch と pretrained の学習曲線から、サンプル効率と最終強さの差を求める"},
  "処理": [
    "1: 両方の曲線について samples_to_reach と mean_score を求める（検証は各関数に従う）",
    "2: 両方が目標に届き、pretrained_samples が0より大きい時だけ sample_ratio を求める",
    "3: 平均スコアの差と最後のスコアの差を求める"
  ],
  "引数": {
    "scratch": "pretrained を使わず学習した曲線。2点以上であること",
    "pretrained": "事前学習を経て学習した曲線。2点以上であること",
    "target": "サンプル効率を測る目標スコア"
  },
  "戻り値": {"result": "比較結果"},
  "エラー": {"invalid_argument": "いずれかの曲線が不正な場合（各関数の条件に従う）"},
  "副作用": {"なし": "入力を変更しない"},
  "補足": ["スコアは呼び出し側が与える。対局評価による強さの測定は依存先（対局評価、学習基盤）で行い、この関数は数値の比較だけを行う"]
} */
[[nodiscard]] PretrainComparison compare_pretraining(std::span<const CurvePoint> scratch,
                                                     std::span<const CurvePoint> pretrained, double target);

} // namespace kadoka::pretrain
