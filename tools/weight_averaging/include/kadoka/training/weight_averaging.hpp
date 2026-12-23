#ifndef KADOKA_TRAINING_WEIGHT_AVERAGING_HPP
#define KADOKA_TRAINING_WEIGHT_AVERAGING_HPP

#include <cstdint>
#include <span>
#include <vector>

namespace kadoka::training {

// EMA の既定の減衰率。既存の類似実装がないため、一般的な値 0.999 を初期値とする。実データでの調整は #252 で行う。
inline constexpr double kDefaultEmaDecay = 0.999;

/*
{
  "責務": {
    "SwaAverage": "確率的重み平均（SWA）の累積平均と、取り込んだ回数を保持する"
  },
  "フィールド": {
    "count": "取り込んだ重みの回数。0のときweightsは空",
    "weights": "これまでの重みの算術平均"
  },
  "補足": [
    "count と weights は swa_add だけで更新する",
    "本構造体は推論用成果物ではなく、保存先・再開状態との分離は #252 の学習基盤との接続で定める"
  ]
}
*/
struct SwaAverage {
    std::uint64_t count = 0;
    std::vector<double> weights;
};

/*
{
  "責務": {
    "WeightDifference": "2つの重みベクトルの差の要約を保持する"
  },
  "フィールド": {
    "max_abs": "成分ごとの差の絶対値の最大",
    "l2": "差ベクトルのL2ノルム"
  }
}
*/
struct WeightDifference {
    double max_abs = 0.0;
    double l2 = 0.0;
};

/*
{
  "責務": {
    "ema_update": "指数移動平均（EMA）の重みを1ステップ更新する"
  },
  "処理": [
    "emaが空なら、currentをそのままemaへ複写して初期化する",
    "emaが空でなければ、サイズ一致と decay の範囲と有限性を検査する",
    "ema[i] = decay * ema[i] + (1 - decay) * current[i] を計算する",
    "検査と計算が成功した後にだけemaを書き換える"
  ],
  "引数": {
    "ema": "更新する指数移動平均の重み。空なら初期化される",
    "current": "今回の学習後の重み。空にできない",
    "decay": "減衰率。0以上1未満"
  },
  "戻り値": {
    "void": "返さない。結果はemaに反映される"
  },
  "副作用": {
    "ema": "成功時に値を更新する。失敗時は変更しない"
  },
  "エラー": {
    "invalid_argument": "currentが空、decayが範囲外、値が有限でない、サイズが一致しない場合"
  },
  "補足": [
    "decayが大きいほど過去の重みを長く残す。既定値は kDefaultEmaDecay"
  ]
}
*/
void ema_update(std::vector<double>& ema, std::span<const double> current, double decay);

/*
{
  "責務": {
    "swa_add": "確率的重み平均（SWA）の累積平均へ、1つの重みを取り込む"
  },
  "処理": [
    "current が空、または値が有限でない場合はエラーにする",
    "count が 0 なら current を複写して初期化する",
    "count が 1 以上なら、サイズ一致を検査し、weights[i] += (current[i] - weights[i]) / (count + 1) で更新する",
    "成功した後にだけ weights と count を書き換える"
  ],
  "引数": {
    "average": "更新する累積平均",
    "current": "取り込む重み。空にできない"
  },
  "戻り値": {
    "void": "返さない。結果は average に反映される"
  },
  "副作用": {
    "average": "成功時に weights と count を更新する。失敗時は変更しない"
  },
  "エラー": {
    "invalid_argument": "currentが空、値が有限でない、サイズが一致しない場合"
  },
  "補足": [
    "取り込んだ回数ごとの算術平均になるため、重みを順に与えた結果は単純平均と一致する"
  ]
}
*/
void swa_add(SwaAverage& average, std::span<const double> current);

/*
{
  "責務": {
    "weight_difference": "2つの重みベクトルの成分差の最大絶対値とL2ノルムを求める"
  },
  "処理": [
    "両方が空でなく、サイズが一致し、値が有限であることを検査する",
    "成分差の絶対値の最大と、差ベクトルのL2ノルムを計算する",
    "差が有限でなければエラーにする"
  ],
  "引数": {
    "lhs": "比較する重み（例: EMA の重み）",
    "rhs": "比較する重み（例: SWA の重み、または latest の重み）"
  },
  "戻り値": {
    "WeightDifference": "成分差の最大絶対値 max_abs と L2 ノルム l2"
  },
  "副作用": {
    "なし": "引数を変更しない"
  },
  "エラー": {
    "invalid_argument": "どちらかが空、サイズが一致しない、値が有限でない、差が有限でない場合"
  }
}
*/
WeightDifference weight_difference(std::span<const double> lhs, std::span<const double> rhs);

} // namespace kadoka::training

#endif // KADOKA_TRAINING_WEIGHT_AVERAGING_HPP
