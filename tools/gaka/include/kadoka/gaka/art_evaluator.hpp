#pragma once

/* {
  "責務": "Gaka の第1版ルール基準 ArtEvaluator（構図・余白・対比・左右対称・焦点・リズム・複雑さの特徴から絵の点数 ArtScore を求める）を提供する",
  "依存": ["kadoka_shogi_core（Position）", "gaka の board_art_renderer（ArtImage）"]
} */

#include "kadoka/gaka/board_art_renderer.hpp"

#include <string>

namespace kadoka::gaka {

// 絵評価器の版（同じ版・同じ設定・同じ画像なら同じ点数になる）
inline constexpr int kArtEvaluatorVersion = 1;

/* {
  "責務": "ArtFeatures: 画像から求めた視覚特徴（各値は [0,1]）を保持する",
  "フィールド": ["balance: 質量の重心が盤の中心に近いほど1", "negative_space: 空のマスの割合", "density: 駒のあるマスの割合（1 - negative_space）", "contrast: 濃さの標準偏差を2倍し1で頭打ちにした値", "symmetry: 筋 f と 10-f の差の少なさ（左右対称なほど1）", "focal: 3x3の窓の最大質量の全体に占める割合", "rhythm: 段ごとの質量の均等さ（1/(1+変動係数)）", "complexity: 濃さの段階数（0.1刻み）を6段階で頭打ちにした値"],
  "副作用": "なし",
  "エラー": "なし"
} */
struct ArtFeatures {
    double balance{0.0};
    double negative_space{0.0};
    double density{0.0};
    double contrast{0.0};
    double symmetry{0.0};
    double focal{0.0};
    double rhythm{0.0};
    double complexity{0.0};
};

/* {
  "責務": "ArtEvaluatorWeights: ArtScore の各特徴の重みを保持する（設定化。既定値は初期値であり実測で見直す）",
  "フィールド": "[balance][negative_space][contrast][symmetry][focal][rhythm][complexity]（いずれも0以上）",
  "副作用": "なし",
  "エラー": "合計が0以下なら ArtEvaluatorConfig の検査で invalid_argument"
} */
struct ArtEvaluatorWeights {
    double balance{0.20};
    double negative_space{0.15};
    double contrast{0.15};
    double symmetry{0.05};
    double focal{0.15};
    double rhythm{0.10};
    double complexity{0.20};
};

/* {
  "責務": "ArtEvaluatorConfig: 絵評価器の設定（重みと版）を保持する",
  "フィールド": ["weights: 特徴の重み", "negative_space_target: 余白の理想割合（この値で negative_space 特徴が1）既定0.5"],
  "副作用": "なし",
  "エラー": "validate_art_evaluator_config で検査する"
} */
struct ArtEvaluatorConfig {
    ArtEvaluatorWeights weights{};
    double negative_space_target{0.5};
};

/* {
  "責務": "ArtScoreResult: 1画像の評価結果（点数・特徴・空盤フラグ）を保持する",
  "フィールド": ["score: 0..1 の点数（重みつき平均）", "features: 特徴の内訳", "empty: 駒が1つもない（点数は0）"],
  "副作用": "なし",
  "エラー": "なし"
} */
struct ArtScoreResult {
    double score{0.0};
    ArtFeatures features{};
    bool empty{true};
};

/* {
  "責務": "validate_art_evaluator_config: 設定の重みと目標値を検査する",
  "処理": ["1: 重みが有限かつ0以上か確かめる", "2: 合計が正か確かめる", "3: 余白目標が0..1か確かめる"],
  "引数": "config: 検査する設定",
  "戻り値": "なし（違反時は例外）",
  "副作用": "なし",
  "エラー": "違反は std::invalid_argument"
} */
void validate_art_evaluator_config(const ArtEvaluatorConfig& config);

/* {
  "責務": "extract_art_features: 画像から視覚特徴を求める",
  "処理": ["1: 質量と重心と空の割合を求める", "2: 濃さの分布から対比と対称と焦点を求める", "3: 段ごとの質量からリズムを求める"],
  "引数": "image: 評価する画像",
  "戻り値": "ArtFeatures: 各特徴（空盤では全て0）",
  "副作用": "なし",
  "エラー": "なし"
} */
[[nodiscard]] ArtFeatures extract_art_features(const ArtImage& image);

/* {
  "責務": "evaluate_art: 画像の ArtScore（重みつき平均）を求める（決定的）",
  "処理": ["1: 設定を検査する", "2: 特徴を求める", "3: 空盤なら点数0 にする", "4: 重みつき平均で点数を求める"],
  "引数": ["image: 評価する画像", "config: 絵評価器の設定"],
  "戻り値": "ArtScoreResult: 点数・特徴・空盤フラグ",
  "副作用": "なし",
  "エラー": "設定が不正なら std::invalid_argument"
} */
[[nodiscard]] ArtScoreResult evaluate_art(const ArtImage& image, const ArtEvaluatorConfig& config);

/* {
  "責務": "art_score_of_position: 局面を preset で描いて ArtScore を求める（1局面の便宜関数）",
  "処理": ["1: render_board_art で画像にする", "2: evaluate_art で点数を求める"],
  "引数": ["position: 局面", "preset: 描画の preset", "config: 絵評価器の設定"],
  "戻り値": "ArtScoreResult",
  "副作用": "なし",
  "エラー": "設定が不正なら std::invalid_argument"
} */
[[nodiscard]] ArtScoreResult art_score_of_position(const shogi::Position& position, RenderPreset preset,
                                                   const ArtEvaluatorConfig& config);

} // namespace kadoka::gaka
