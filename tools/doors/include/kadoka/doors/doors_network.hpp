#pragma once

#include "kadoka/doors/doors_input.hpp"
#include "kadoka/types.hpp"

#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>
#include <vector>

namespace kadoka::shogi::doors {

// 方策の次元。盤上の移動（通常・成り）が 81×81 ずつ、駒打ちが 7 種 × 81 マス。
inline constexpr std::size_t kPolicyDim = 2 * 81 * 81 + 7 * 81;

/*
{
  "責務": { "DoorsPreset": "Doors の規模の候補を表す。Tiny から Experimental まで 5 段階" },
  "補足": [
    "各規模の隠れ層幅と深さは暫定値（#320）。実測の結果を見て設計書の表を更新する",
    "GTX1080 級で動く Standard を必ず用意する方針（#320）。GPU 実装は未着手（#320）"
  ]
}
*/
enum class DoorsPreset : std::uint8_t {
    Tiny,
    Small,
    Standard,
    Large,
    Experimental,
};

/*
{
  "責務": { "DoorsNetworkConfig": "ネットワークの幅・深さ・初期化の乱数の種を保持する" },
  "フィールド": {
    "hidden_width": "隠れ層の幅（ユニット数）",
    "trunk_depth": "隠れ層の数。1 以上",
    "seed": "重みの初期化に使う乱数の種。同じ種・設定なら同じ重みになる"
  }
}
*/
struct DoorsNetworkConfig {
    std::size_t hidden_width{32};
    std::size_t trunk_depth{1};
    std::uint64_t seed{1};
};

/*
{
  "責務": { "preset_config": "規模の名前から幅と深さを決める（暫定値、#320）" },
  "引数": { "preset": "規模の名前" },
  "戻り値": { "config": "幅と深さ。seed は既定の 1" },
  "補足": ["Tiny 32×1、Small 64×2、Standard 128×3、Large 256×4、Experimental 512×6（#320 の暫定値）"]
}
*/
[[nodiscard]] DoorsNetworkConfig preset_config(DoorsPreset preset);

/*
{
  "責務": { "preset_name": "規模の名前を保存用の固定名にする" },
  "引数": { "preset": "規模" },
  "戻り値": { "name": "tiny・small・standard・large・experimental のいずれか" }
}
*/
[[nodiscard]] std::string_view preset_name(DoorsPreset preset);

/*
{
  "責務": { "policy_index": "合法手を方策ベクトルの添字へ写す" },
  "処理": [
    "通常の移動は from × 81 + to の添字にする",
    "成りの移動は通常の添字に kPolicyDim の前半（81×81）を加えた添字にする",
    "駒打ちは 81×81×2 の後ろに、駒種（歩 0 から飛 6）× 81 + to を置く"
  ],
  "引数": { "move": "添字にする合法手" },
  "戻り値": { "index": "0 以上 kPolicyDim 未満の添字" },
  "エラー": { "std::invalid_argument": "駒打ちの駒種が持ち駒の 7 種以外、または座標が盤外" },
  "補足": ["合法手の集合は Core の generate_legal_moves から得る（合法手判定を NN 化しない）"]
}
*/
[[nodiscard]] std::size_t policy_index(const Move& move);

/*
{
  "責務": { "DoorsNetwork": "低水準入力から方策と価値を出す全結合のネットワーク（Direct Policy 用の baseline）" },
  "処理": [
    "入力を隠れ層（幅 hidden_width、ReLU）へ trunk_depth 回通す",
    "方策ヘッドは線形で kPolicyDim の logit を出す",
    "価値ヘッドは線形の後に tanh で [-1, 1] を出す（手番側から見た値）"
  ],
  "フィールド": {
    "config_": "設定",
    "trunk_": "隠れ層の全結合",
    "policy_": "方策ヘッド",
    "value_": "価値ヘッド"
  },
  "補足": [
    "重みは seed から決定的に初期化する。学習は未実装（#320）のため、初期状態は未学習である",
    "GPU は未実装（#320）。CPU の単精度で計算する"
  ]
}
*/
class DoorsNetwork {
  public:
    /*
    {
      "責務": { "Dense": "1 層の全結合の重みとバイアスを保持する" },
      "フィールド": {
        "in": "入力次元",
        "out": "出力次元",
        "weight": "out × in の行優先の重み",
        "bias": "出力次元のバイアス"
      }
    }
    */
    struct Dense {
        std::size_t in{0};
        std::size_t out{0};
        std::vector<float> weight;
        std::vector<float> bias;
    };

    /*
    {
      "責務": { "Output": "1 回の順伝播の結果を保持する" },
      "フィールド": {
        "policy_logits": "方策の logit。次元 kPolicyDim",
        "value": "手番側から見た価値。[-1, 1]"
      }
    }
    */
    struct Output {
        std::vector<float> policy_logits;
        float value{0.0F};
    };

    /*
    {
      "責務": { "DoorsNetwork": "設定に従い重みを決定的に初期化してネットワークを作る" },
      "引数": { "config": "幅・深さ・乱数の種。depth は 1 以上、width は 1 以上" },
      "エラー": { "std::invalid_argument": "幅または深さが 0" }
    }
    */
    explicit DoorsNetwork(DoorsNetworkConfig config);

    /*
    {
      "責務": { "forward": "方策と価値を両方計算する" },
      "引数": { "features": "encode_low_level_input の出力。次元 kDoorsInputDim" },
      "戻り値": { "output": "方策 logit と価値" },
      "エラー": { "std::invalid_argument": "入力の次元が kDoorsInputDim と違う" }
    }
    */
    [[nodiscard]] Output forward(std::span<const float> features) const;

    /*
    {
      "責務": { "forward_value": "価値だけを計算する（方策ヘッドを省く。探索の子局面の評価に使う）" },
      "引数": { "features": "encode_low_level_input の出力。次元 kDoorsInputDim" },
      "戻り値": { "value": "手番側から見た価値。[-1, 1]" },
      "エラー": { "std::invalid_argument": "入力の次元が kDoorsInputDim と違う" }
    }
    */
    [[nodiscard]] float forward_value(std::span<const float> features) const;

    /*
    {
      "責務": { "parameter_count": "学習可能なパラメータの総数を返す" },
      "戻り値": { "count": "重みとバイアスの総数" }
    }
    */
    [[nodiscard]] std::size_t parameter_count() const;

    /*
    {
      "責務": { "flops_per_forward": "方策と価値を計算する 1 回の順伝播の演算量（積和を 2 回と数える）を返す" },
      "戻り値": { "flops": "演算量。活性化関数は数えない" }
    }
    */
    [[nodiscard]] std::size_t flops_per_forward() const;

    /*
    {
      "責務": { "flops_per_value": "価値だけを計算する 1 回の順伝播の演算量を返す" },
      "戻り値": { "flops": "演算量。活性化関数は数えない" }
    }
    */
    [[nodiscard]] std::size_t flops_per_value() const;

    /*
    {
      "責務": { "config": "作成時の設定を返す" },
      "戻り値": { "config": "幅・深さ・seed" }
    }
    */
    [[nodiscard]] const DoorsNetworkConfig& config() const noexcept;

  private:
    /*
    {
      "責務": { "trunk_forward": "隠れ層を順に通した表現を返す" },
      "引数": { "features": "入力。次元 kDoorsInputDim" },
      "戻り値": { "hidden": "最後の隠れ層の出力（ReLU 適用後）" },
      "エラー": { "std::invalid_argument": "入力の次元が kDoorsInputDim と違う" }
    }
    */
    [[nodiscard]] std::vector<float> trunk_forward(std::span<const float> features) const;

    DoorsNetworkConfig config_{};
    std::vector<Dense> trunk_{};
    Dense policy_{};
    Dense value_{};
};

/*
{
  "責務": { "LatencyReport": "順伝播の実測結果と、サイズの指標を保持する" },
  "フィールド": {
    "iterations": "計測に使った順伝播の回数",
    "mean_ms": "1 回あたりの平均時間（ミリ秒）",
    "min_ms": "1 回あたりの最短時間（ミリ秒）",
    "parameters": "パラメータ数",
    "parameter_bytes": "重みの保持に要するバイト数（単精度）。CPU のため VRAM の代わりに記録する",
    "flops": "1 回の順伝播の演算量"
  },
  "補足": ["GPU の VRAM と GPU 時間は未計測（#320）"]
}
*/
struct LatencyReport {
    std::size_t iterations{0};
    double mean_ms{0.0};
    double min_ms{0.0};
    std::size_t parameters{0};
    std::size_t parameter_bytes{0};
    std::size_t flops{0};
};

/*
{
  "責務": { "measure_forward_latency": "局面 1 つを入力にして順伝播の時間とサイズを計測する" },
  "処理": [
    "開始局面の入力を 1 つ作る",
    "iterations 回の forward を時間計測し、平均と最短を求める",
    "パラメータ数・バイト数・演算量を添える"
  ],
  "引数": {
    "network": "計測するネットワーク",
    "iterations": "計測回数。1 以上"
  },
  "戻り値": { "report": "計測結果" },
  "エラー": { "std::invalid_argument": "iterations が 0" },
  "補足": ["時間は実行環境に依存するため、再現性の比較には同じ機械で測る"]
}
*/
[[nodiscard]] LatencyReport measure_forward_latency(const DoorsNetwork& network, std::size_t iterations);

/*
{
  "責務": { "ScalingRow": "規模 1 段分のサイズ指標（時間は含まない）を保持する" },
  "フィールド": {
    "preset": "規模の名前",
    "width": "隠れ層の幅",
    "depth": "隠れ層の数",
    "parameters": "パラメータ数",
    "parameter_bytes": "重みの保持に要するバイト数（単精度）",
    "flops_per_forward": "方策と価値を計算する 1 回の順伝播の演算量",
    "flops_per_value": "価値だけを計算する 1 回の順伝播の演算量"
  },
  "補足": ["時間（遅延）は実行環境に依存するため含めない。GPU の VRAM は未計測（#320）"]
}
*/
struct ScalingRow {
    DoorsPreset preset{DoorsPreset::Tiny};
    std::size_t width{0};
    std::size_t depth{0};
    std::size_t parameters{0};
    std::size_t parameter_bytes{0};
    std::size_t flops_per_forward{0};
    std::size_t flops_per_value{0};
};

/*
{
  "責務": { "scaling_table": "全規模の寸法と演算量を Tiny から Experimental の順に並べる（時間は測らない、#320）" },
  "処理": [
    "各規模の設定から DoorsNetwork を決定的に作る",
    "パラメータ数・バイト数・演算量を読み、規模の順に行を作る"
  ],
  "戻り値": { "rows": "規模 5 段分の行。順序は DoorsPreset の宣言順" },
  "補足": ["同じ設定なら同じ値を返すため、規模間の比較の基準として使う。遅延は measure_forward_latency で別に測る"]
}
*/
[[nodiscard]] std::vector<ScalingRow> scaling_table();

} // namespace kadoka::shogi::doors
