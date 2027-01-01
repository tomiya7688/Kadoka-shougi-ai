#pragma once

/* {"責務": "Deep CFR の advantage network・strategy network に使う1隠れ層の多層パーセプトロンを提供する。重み付き二乗誤差をSGDで学習する", "依存": ["標準ライブラリのみ"]} */

#include <cstddef>
#include <cstdint>
#include <random>
#include <span>
#include <vector>

namespace kadoka::deep_cfr {

/* {"責務": "TrainingSample: 学習1件の入力・教師・重みを保持する", "フィールド": {"features": "入力特徴（長さは入力次元と一致）", "target": "教師値（長さは出力次元と一致）", "weight": "重み（0以上の有限値）。Deep CFR では反復番号 t を入れて線形 CFR の重み付けを表す"}} */
struct TrainingSample {
    std::vector<double> features;
    std::vector<double> target;
    double weight = 1.0;
};

/* {"責務": "MlpApproximator: 入力→ReLU隠れ層→線形出力の関数近似器。advantage の近似と方策の近似の両方に使う", "フィールド": {"input_dim_": "入力次元", "hidden_dim_": "隠れ層の次元", "output_dim_": "出力次元", "learning_rate_": "SGDの学習率（正の有限値）", "w1_": "隠れ層の重み（hidden_dim × input_dim、行優先）", "b1_": "隠れ層のバイアス", "w2_": "出力層の重み（output_dim × hidden_dim、行優先）", "b2_": "出力層のバイアス", "rng_": "重みの初期化と学習順のシャッフルに使う乱数生成器"}, "補足": ["重みは Xavier の一様分布で初期化する", "seed が同じなら初期化と学習結果は同じになる"]} */
class MlpApproximator {
  public:
    /* {"責務": "次元・学習率・seedを設定し、重みを初期化する", "処理": ["次元が0、学習率が正の有限値でない場合は例外を送出する", "乱数生成器を seed で初期化する", "Xavier の一様分布で重みを、0 でバイアスを初期化する"], "引数": {"input_dim": "入力次元（1以上）", "hidden_dim": "隠れ層の次元（1以上）", "output_dim": "出力次元（1以上）", "learning_rate": "SGDの学習率（正の有限値）", "seed": "乱数seed"}, "戻り値": {"model": "初期化済みのモデル"}, "エラー": {"invalid_argument": "次元が0、または学習率が正の有限値でない"}} */
    MlpApproximator(std::size_t input_dim, std::size_t hidden_dim, std::size_t output_dim, double learning_rate,
                    std::uint64_t seed);

    /* {"責務": "入力特徴から出力（advantage または方策の未正規化値）を計算する", "処理": ["入力次元を確かめる", "隠れ層を ReLU で計算する", "出力層を線形に計算する"], "引数": {"features": "入力特徴（長さは入力次元と一致）"}, "戻り値": {"output": "出力次元の値"}, "エラー": {"invalid_argument": "入力の長さが入力次元と一致しない、または値が有限値でない"}} */
    std::vector<double> predict(std::span<const double> features) const;

    /* {"責務": "重み付き二乗誤差をSGDで epochs 回学習し、最後の epoch の加重平均誤差を返す", "処理": ["batch と epochs を確かめる", "batch の平均重みを求め、各サンプルの学習率を重み÷平均重みで調整する", "epoch ごとに学習順をシャッフルし、1件ずつ誤差逆伝播で重みを更新する", "更新前の出力から誤差を測り、最後の epoch の加重平均を返す"], "引数": {"batch": "学習データ", "epochs": "学習を回す回数（1以上）"}, "戻り値": {"loss": "最後の epoch の加重平均二乗誤差（更新前の値）"}, "副作用": {"w1_, b1_, w2_, b2_": "学習により更新される", "rng_": "学習順のシャッフルで進む"}, "エラー": {"invalid_argument": "batch が空、epochs が0、サンプルの次元・重みが不正、平均重みが0"}, "補足": ["重みが0のサンプルは更新に寄与しない"]} */
    double train(std::span<const TrainingSample> batch, std::size_t epochs);

  private:
    /* {"責務": "1サンプルの出力を計算し、隠れ層の活性化も返す", "処理": ["隠れ層を ReLU で計算し hidden に入れる", "出力層を線形に計算する"], "引数": {"features": "入力特徴", "hidden": "隠れ層の活性化の出力先"}, "戻り値": {"output": "出力次元の値"}, "副作用": {"hidden": "隠れ層の活性化で上書きされる"}} */
    std::vector<double> forward(std::span<const double> features, std::vector<double>& hidden) const;

    std::size_t input_dim_;
    std::size_t hidden_dim_;
    std::size_t output_dim_;
    double learning_rate_;
    std::vector<double> w1_;
    std::vector<double> b1_;
    std::vector<double> w2_;
    std::vector<double> b2_;
    std::mt19937_64 rng_;
};

}
