#pragma once

// {
//   責務: [小さいNNUE風のvalue関数（CPU・float）と、それをPriorProviderとして統合するNnueValuePriorを提供する（Issue #16）],
//   依存: [kadoka_shogi_core（Position/Move）] [merry_slime_engine.hpp（PriorProvider）],
//   補足: [学習は行わない。重みの読込と評価だけを実装する。Expert・Novelty・Scout の実体は main に無く、Issue #16 の後続段階（依存先Issue未起票）で扱う]
// }

#include "kadoka/merry_slime/merry_slime_engine.hpp"

#include <cstddef>
#include <iosfwd>
#include <string>
#include <vector>

namespace kadoka::merry_slime {

// {
//   責務: [NnueWeights: 小さいNNUE風ネットワークの重みを保持する],
//   フィールド: [hidden: 隠れ層の幅（1以上）] [feature_weights: 特徴量(盤2*14*81+持ち駒2*7)×hidden の重み（特徴量優先）]
//   [hidden_bias: 隠れ層のバイアス] [output_weights: 出力重み（hidden個）] [output_bias: 出力バイアス]
// }
struct NnueWeights {
    std::size_t hidden = 0;
    std::vector<float> feature_weights;
    std::vector<float> hidden_bias;
    std::vector<float> output_weights;
    float output_bias = 0.0F;

    // {
    //   責務: [board_feature_count: 盤上の特徴量数を返す],
    //   戻り値: [count: 2色×14駒種×81マス]
    // }
    [[nodiscard]] static constexpr std::size_t board_feature_count() noexcept {
        return 2U * 14U * 81U;
    }

    // {
    //   責務: [feature_count: 盤と持ち駒を合わせた特徴量数を返す],
    //   戻り値: [count: 盤特徴量+2色×7種の持ち駒]
    // }
    [[nodiscard]] static constexpr std::size_t feature_count() noexcept {
        return board_feature_count() + 2U * 7U;
    }

    // {
    //   責務: [load: テキスト形式の重みを読み込む],
    //   処理: [1: 先頭行 "KMNNUE1 <hidden>" を検証する] [2: hidden_bias・feature_weights・output_weights・output_bias を順に読む] [3: 個数と有限性を検証する],
    //   引数: [in: 入力ストリーム],
    //   戻り値: [weights: 読み込んだ重み],
    //   エラー: [std::runtime_error: 形式不正・個数不足・非有限値・余剰データの場合]
    // }
    [[nodiscard]] static NnueWeights load(std::istream& in);

    // {
    //   責務: [load_file: ファイルから重みを読み込む],
    //   引数: [path: 重みファイルのパス],
    //   戻り値: [weights: 読み込んだ重み],
    //   エラー: [std::runtime_error: 開けない場合、またはloadのエラー]
    // }
    [[nodiscard]] static NnueWeights load_file(const std::string& path);

    // {
    //   責務: [save: loadで読める形式で重みを書き出す],
    //   引数: [out: 出力ストリーム],
    //   エラー: [std::invalid_argument: 重みの個数が不整合の場合]
    // }
    void save(std::ostream& out) const;

    // {
    //   責務: [validate: 個数と有限性を検証する],
    //   エラー: [std::invalid_argument: 不整合の場合]
    // }
    void validate() const;
};

// {
//   責務: [NnueValue: 重みから局面を手番側視点のcp相当で評価する（clipped ReLU・単層）],
//   処理: [1: 手番側視点の疎特徴量を足してhiddenを作る] [2: 0..1にclampする] [3: 出力重みで内積する],
//   補足: [加算順が固定のため同一build・同一入力で同一値になる]
// }
class NnueValue {
  public:
    // {
    //   責務: [NnueValue: 重みを検証して保持する],
    //   引数: [weights: 重み],
    //   エラー: [std::invalid_argument: 重みが不正な場合]
    // }
    explicit NnueValue(NnueWeights weights);

    // {
    //   責務: [evaluate: 局面を手番側視点で評価する],
    //   引数: [position: 評価する局面],
    //   戻り値: [value: 手番側視点のスコア（大きいほど手番側有利）]
    // }
    [[nodiscard]] float evaluate(const shogi::Position& position) const;

  private:
    NnueWeights weights_;
};

// {
//   責務: [NnueValuePrior: NnueValueで着手後の局面を評価し、根視点のprior入力にするPriorProvider],
//   フィールド: [value_: 評価関数] [scale_: cp相当へ正規化する除数] [weight_: 統合の重み] [confidence_: 確信度]
// }
class NnueValuePrior final : public PriorProvider {
  public:
    // {
    //   責務: [NnueValuePrior: 評価関数・scale・重み・確信度を指定して作る],
    //   引数: [value: 評価関数] [scale: 正の有限値] [weight: 0以上の有限値] [confidence: 0以上1以下],
    //   エラー: [std::invalid_argument: 範囲外の場合]
    // }
    NnueValuePrior(NnueValue value, double scale, double weight, double confidence);

    // {
    //   責務: [name: 部品名を返す],
    //   戻り値: [name: "nnue_value_prior"]
    // }
    [[nodiscard]] std::string name() const override;

    // {
    //   責務: [prior: 着手後の局面を評価して根視点の値にする],
    //   引数: [position: 根の局面] [move: 候補手],
    //   戻り値: [input: 根視点の値（子局面の手番側評価の符号反転）とscale・weight・confidence],
    //   副作用: [なし]
    // }
    [[nodiscard]] score_fusion::FusionInput prior(const shogi::Position& position,
                                                  const shogi::Move& move) const override;

  private:
    NnueValue value_;
    double scale_;
    double weight_;
    double confidence_;
};

} // namespace kadoka::merry_slime
