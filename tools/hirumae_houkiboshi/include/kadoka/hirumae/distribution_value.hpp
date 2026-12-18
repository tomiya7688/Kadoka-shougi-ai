#pragma once

// {
//   責務: [真昼のほうき星（#308）の線形分布 Value: 局面から勝敗の離散分布（9 支持点）を予測する推論部品を提供する],
//   依存: [kadoka_shogi_core（局面）] [kadoka_shogi_json（チェックポイントの読込）]
// }

#include "kadoka/position.hpp"

#include <array>
#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

namespace kadoka::hirumae {

// 支持点の数（Python の learner.SUPPORT_SIZE と一致させる）。
inline constexpr std::size_t kSupportSize = 9;
// 特徴量の次元（Python の game_replay.FEATURE_DIM と一致させる。#308）。
inline constexpr std::size_t kFeatureDim = 34;
// 手数を正規化する分母（Python の game_replay.PLY_SCALE と一致させる）。
inline constexpr double kPlyScale = 200.0;
// 駒得を正規化する分母（Python の game_replay.MATERIAL_SCALE と一致させる）。
inline constexpr double kMaterialScale = 1000.0;
// 玉安全の点数（Python の game_replay.KING_GUARD_POINTS と一致させる）。
inline constexpr double kKingGuardPoints = 30.0;

// 支持点 linspace(-1, 1, 9) の値（手番側の視点、大きいほど手番側に有利）。
[[nodiscard]] std::array<double, kSupportSize> support_points();

// {
//   責務: [state_features: 局面から線形モデルの入力（32 次元）を作る。Python の game_replay.state_features と同じ並び],
//   処理: [1: 手番側の盤上の駒数（P L N S G B R）・持ち駒数・成り駒数を数える] [2: 相手側の同じ数を続ける] [3: 手数（開始局面を 0）÷ 200、駒得 ÷ 1000、玉安全の差 ÷ 30、定数 1 を足す],
//   引数: [position: 特徴量を作る局面（変更しない）],
//   戻り値: [features: kFeatureDim 個の値],
//   副作用: [なし],
//   エラー: [なし]
// }
[[nodiscard]] std::vector<double> state_features(const shogi::Position& position);

// {
//   責務: [DistValueModel: 学習済みの線形分布 Value（カテゴリ分布）の重みと標準化の統計量を保持し、局面の分布を予測する],
//   処理: [1: チェックポイントの JSON から重みを読む] [2: 特徴量を標準化する] [3: 線形の値に softmax を掛けて支持点の確率にする],
//   フィールド: [feature_dim_: 特徴量の次元] [mean_・scale_: 標準化の平均と標準偏差] [w_cat_・b_cat_: カテゴリ分布の重みと切片]
//   [model_version_: 予測の版] [calibration_identity_: 校正（Platt）が恒等写像か]
// }
class DistValueModel {
  public:
    // {
    //   責務: [from_checkpoint_text: チェックポイントの JSON 文字列からモデルを作る],
    //   処理: [1: JSON を解析する] [2: 次元・配列の長さ・支持点を検査する] [3: 校正が恒等写像でなければ拒否する],
    //   引数: [text: チェックポイントの JSON 文字列（checkpoints/*.json の形式）],
    //   戻り値: [model: 読み込んだモデル],
    //   副作用: [なし],
    //   エラー: [std::invalid_argument: 形式が違う、次元が一致しない、校正が恒等写像でない時に送出する]
    // }
    [[nodiscard]] static DistValueModel from_checkpoint_text(std::string_view text);

    // {
    //   責務: [predict_probs: 局面の手番側から見た支持点の確率（9 個、合計 1）を求める],
    //   処理: [1: state_features で特徴量を作る] [2: 標準化する] [3: w_cat_ と b_cat_ で線形の値を求める] [4: softmax で確率にする],
    //   引数: [position: 予測する局面（変更しない）],
    //   戻り値: [probs: 支持点ごとの確率（手番側の視点）],
    //   副作用: [なし],
    //   エラー: [なし]
    // }
    [[nodiscard]] std::array<double, kSupportSize> predict_probs(const shogi::Position& position) const;

    // {
    //   責務: [model_version: 予測の版の文字列を返す],
    //   引数: [なし],
    //   戻り値: [version: チェックポイントの model_version],
    //   副作用: [なし],
    //   エラー: [なし]
    // }
    [[nodiscard]] const std::string& model_version() const noexcept {
        return model_version_;
    }

  private:
    std::size_t feature_dim_ = 0;
    std::vector<double> mean_{};
    std::vector<double> scale_{};
    std::vector<double> w_cat_{};
    std::vector<double> b_cat_{};
    std::string model_version_{};
    bool calibration_identity_ = false;
};

} // namespace kadoka::hirumae
