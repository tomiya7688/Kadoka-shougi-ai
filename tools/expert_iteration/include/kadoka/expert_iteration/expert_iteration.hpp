#pragma once

/*
{
  "責務": { "expert_iteration": "Expert Iteration（探索を教師、軽量な方策を生徒とする循環学習）の純粋部分を提供する" },
  "処理": ["探索の訪問回数から方策の目標分布を作る", "生徒の方策の交差エントロピー損失と勾配を計算する", "勾配で生徒のlogitsを1回更新する"],
  "補足": ["NN の学習本体（重み更新・推論・データ収集ループ）は含まない。依存: 学習基盤（未実装）", "標準ライブラリのみに依存する", "乱数は使わない。同じ入力なら同じ結果になる"]
}
*/

#include <cstdint>
#include <span>
#include <vector>

namespace kadoka::expert_iteration {

/*
{
  "責務": { "PolicyUpdate": "生徒の方策1回分の損失と、logitsに対する勾配を保持する" },
  "フィールド": { "loss": "交差エントロピー損失 -sum(target * log(p))（0以上）", "gradient": "logitsに対する勾配 p - target（logitsと同じ長さ）" }
}
*/
struct PolicyUpdate {
    double loss = 0.0;
    std::vector<double> gradient;
};

/*
{
  "責務": { "visits_to_target": "探索の訪問回数から、温度つきの方策の目標分布を作る（教師候補の変換）" },
  "処理": ["入力の空・温度・訪問回数の合計を検証する", "訪問回数nのi要素をn^(1/temperature)の対数で求める", "最大値を引いてから指数に戻し、合計1に正規化する"],
  "引数": { "visits": "子ごとの訪問回数（探索木の子統計のvisits）", "temperature": "温度 τ（0より大きく有限）。1で訪問回数の比、0に近づけると最大訪問の子へ寄る" },
  "戻り値": { "target": "目標分布（visitsと同じ長さ、非負、合計1）" },
  "副作用": { "なし": "入力を変更しない" },
  "エラー": { "invalid_argument": "visitsが空、全て0、またはtemperatureが0以下・非有限" },
  "補足": ["訪問0の子の目標確率は0になる", "Fullの手を絶対正解にせず、訪問比の分布を軟らかい目標として使う（Issue #233）", "temperatureの既定値は置かない。呼び出し側が指定する"]
}
*/
[[nodiscard]] std::vector<double> visits_to_target(std::span<const std::uint32_t> visits, double temperature);

/*
{
  "責務": { "softmax": "logitsを数値的に安定な方法で確率分布に変換する" },
  "処理": ["logitsの最大値を求める", "最大値を引いて指数を取る", "合計で割って正規化する"],
  "引数": { "logits": "未正規化の対数尺度の値（空でなく、全て有限）" },
  "戻り値": { "probabilities": "非負・合計1の確率分布（logitsと同じ長さ）" },
  "副作用": { "なし": "入力を変更しない" },
  "エラー": { "invalid_argument": "logitsが空、または非有限の値を含む" },
  "補足": ["大きなlogitsでも溢れないように最大値を引く"]
}
*/
[[nodiscard]] std::vector<double> softmax(std::span<const double> logits);

/*
{
  "責務": { "student_policy_update": "生徒の方策（logits）に対する交差エントロピー損失と勾配を計算する" },
  "処理": ["入力の長さ・有限性を検証する", "目標分布の合計が1かを確かめる", "log-softmaxで損失を求める", "勾配 p - target を求める"],
  "引数": { "logits": "生徒方策の未正規化の値", "target": "教師の目標分布（logitsと同じ長さ、非負、合計1）" },
  "戻り値": { "update": "損失と勾配（PolicyUpdate）" },
  "副作用": { "なし": "入力を変更しない" },
  "エラー": { "invalid_argument": "長さが違う、空、logitsが非有限、targetが負・非有限・合計が1から1e-6を超えて外れる" },
  "補足": ["target が0の要素は損失に寄与しない", "損失の下限は目標分布のエントロピー（target自身が生徒の場合）"]
}
*/
[[nodiscard]] PolicyUpdate student_policy_update(std::span<const double> logits, std::span<const double> target);

/*
{
  "責務": { "apply_gradient_step": "勾配降下で生徒のlogitsを1回更新する" },
  "処理": ["入力の長さ・有限性と学習率を検証する", "logits - learning_rate * gradient を各要素で計算する"],
  "引数": { "logits": "更新前の生徒の値", "gradient": "student_policy_update が返した勾配", "learning_rate": "学習率（0より大きく有限）" },
  "戻り値": { "logits": "更新後の値（入力と同じ長さ）" },
  "副作用": { "なし": "入力を変更しない" },
  "エラー": { "invalid_argument": "長さが違う、空、非有限の値を含む、または学習率が0以下・非有限" },
  "補足": ["学習率の既定値は置かない。学習本体（#233 の依存: 学習基盤）が決める"]
}
*/
[[nodiscard]] std::vector<double> apply_gradient_step(std::span<const double> logits, std::span<const double> gradient,
                                                      double learning_rate);

} // namespace kadoka::expert_iteration
