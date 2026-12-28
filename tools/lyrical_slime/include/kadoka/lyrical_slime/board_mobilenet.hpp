#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

namespace kadoka::lyrical_slime {

// 盤面の一辺の大きさ。Board-MobileNet は 9x9 の解像度を trunk 中で縮小しない。
inline constexpr int kBoardSide = 9;
// 盤面のマス数（9x9）。
inline constexpr int kBoardArea = kBoardSide * kBoardSide;

/*
{
  "責務": {
    "LyricalScale": "Lyrical-XS / S / M / L の4段階の規模を表す"
  },
  "補足": [
    "幅は基準幅 32 に 0.5 / 0.75 / 1.0 / 1.25 を掛けた値になる（Issue #400）",
    "段数と幅の具体値は仮の値で、実測後に定める（Issue #400）"
  ]
}
*/
enum class LyricalScale : std::uint8_t {
    XS,
    S,
    M,
    L,
};

/*
{
  "責務": {
    "BlockActivation": "trunk と stem で使う活性化関数の種類を表す（V2 は ReLU6、V3 風は h-swish）"
  },
  "補足": [
    "ReLU6 は min(max(x, 0), 6)、h-swish は x × ReLU6(x + 3) / 6 と定義する（Issue #400）",
    "どちらを使うかは ablation として比較する。既定は ReLU6（Issue #400）"
  ]
}
*/
enum class BlockActivation : std::uint8_t {
    ReLU6,
    HSwish,
};

// { "責務": { "QuantizationMode": "重みの丸め方（FP32 は無変換、FP16、INT8）を表す" } }
enum class QuantizationMode : std::uint8_t {
    FP32,
    FP16,
    INT8,
};

/*
{
  "責務": {
    "BoardMobileNetConfig": "Board-MobileNet の入力・幅・段数・ヘッドの大きさと、V3 風の SE・活性化の選択を保持する"
  },
  "フィールド": {
    "input_channels": "入力特徴面の枚数（盤面 9x9 の面が何枚か）",
    "width": "trunk のチャンネル数。段をまたいで一定",
    "block_count": "inverted residual の段数",
    "expansion": "inverted residual の拡張倍率（depthwise の前に幅を増やす）",
    "policy_channels": "Policy Head の出力チャンネル数。logit 数は 81 × この値",
    "value_hidden": "Value Head の中間層の幅",
    "activation": "stem と各段の拡張・depthwise の後で使う活性化関数",
    "use_se": "true なら各段の depthwise の後に Squeeze-and-Excitation を入れる",
    "se_reduction": "SE の縮小率。SE の中間幅は拡張後のチャンネル数を この値で割った値（1 以上、0 以下は拒否）"
  },
  "補足": [
    "すべての既定値は仮の値で、実測後に定める（Issue #400）",
    "既定は ReLU6 かつ SE なし（V2 の baseline）。SE と h-swish は ablation で切り替える",
    "値の検証は BoardMobileNet の構築時に行い、0 以下は拒否する"
  ]
}
*/
struct BoardMobileNetConfig {
    int input_channels = 32;                             // 仮の値 #400
    int width = 32;                                      // 仮の値 #400
    int block_count = 4;                                 // 仮の値 #400
    int expansion = 4;                                   // 仮の値 #400
    int policy_channels = 8;                             // 仮の値 #400
    int value_hidden = 32;                               // 仮の値 #400
    BlockActivation activation = BlockActivation::ReLU6; // ablation の既定（Issue #400）
    bool use_se = false;                                 // ablation の既定（Issue #400）
    int se_reduction = 4;                                // 仮の値 #400
};

/*
{
  "責務": {
    "PolicyValueOutput": "1回の順伝播の結果（Policy の logit 列と Value のスカラー）を保持する"
  },
  "フィールド": {
    "policy_logits": "81 × policy_channels 個の logit。並びは channel 優先、その中で行優先",
    "value": "局面の評価値。-1 から 1 の範囲の tanh 出力"
  },
  "補足": [
    "Policy の意味（着手との対応）は本層の責務ではない。着手変換は Core adapter 側で行う"
  ]
}
*/
struct PolicyValueOutput {
    std::vector<float> policy_logits;
    float value = 0.0f;
};

/*
{
  "責務": {
    "preset_config": "規模の列挙値から既定の幅と段数を入れた設定を作る"
  },
  "引数": {
    "scale": "作る規模（XS / S / M / L）",
    "input_channels": "入力特徴面の枚数"
  },
  "戻り値": "規模に対応する設定値。値の妥当性は BoardMobileNet の構築時に検査する",
  "補足": [
    "幅は 16 / 24 / 32 / 40、段数は 2 / 3 / 4 / 5 を仮に使う（Issue #400）"
  ]
}
*/
BoardMobileNetConfig preset_config(LyricalScale scale, int input_channels);

/*
{
  "責務": {
    "activate": "1 つの値に指定の活性化関数を掛ける（ReLU6 または h-swish）"
  },
  "引数": {
    "value": "入力値",
    "kind": "使う活性化関数"
  },
  "戻り値": "活性化後の値",
  "副作用": "なし",
  "補足": [
    "h-swish は x × ReLU6(x + 3) / 6 で、x が -3 以下なら 0、3 以上なら x を返す（Issue #400）"
  ]
}
*/
float activate(float value, BlockActivation kind);

/*
{
  "責務": {
    "conv_same": "同じ大きさを保つ通常の畳み込み（kernel は奇数、パディングは kernel/2）を計算する"
  },
  "引数": {
    "input": "CHW 順の入力。大きさは in_channels × 81",
    "in_channels": "入力チャンネル数",
    "out_channels": "出力チャンネル数",
    "kernel": "正方カーネルの一辺（奇数）",
    "weight": "形状 [out][in][kernel][kernel] の重み",
    "bias": "出力チャンネルごとのバイアス"
  },
  "戻り値": "CHW 順の出力。大きさは out_channels × 81",
  "エラー": "引数の大きさや kernel が不正なら std::invalid_argument を投げる",
  "補足": [
    "活性化関数は掛けない。呼び出し側が ReLU6 などを掛ける"
  ]
}
*/
std::vector<float> conv_same(const std::vector<float>& input, int in_channels, int out_channels, int kernel,
                             const std::vector<float>& weight, const std::vector<float>& bias);

/*
{
  "責務": {
    "depthwise_conv_same": "チャンネルごとに独立した同じ大きさの畳み込み（depthwise）を計算する"
  },
  "引数": {
    "input": "CHW 順の入力。大きさは channels × 81",
    "channels": "チャンネル数（入力と出力で同じ）",
    "kernel": "正方カーネルの一辺（奇数）",
    "weight": "形状 [channel][kernel][kernel] の重み",
    "bias": "チャンネルごとのバイアス"
  },
  "戻り値": "CHW 順の出力。大きさは channels × 81",
  "エラー": "引数の大きさや kernel が不正なら std::invalid_argument を投げる",
  "補足": [
    "depthwise の計算量は FLOPs ではなく実機の速度で評価する（Issue #400 の失敗モード DepthwiseSlowPath）"
  ]
}
*/
std::vector<float> depthwise_conv_same(const std::vector<float>& input, int channels, int kernel,
                                       const std::vector<float>& weight, const std::vector<float>& bias);

/*
{
  "責務": {
    "BoardMobileNet": "Board-MobileNet（inverted residual の trunk と共通の Policy/Value Head）を、決定的な初期値で構築し順伝播する"
  },
  "処理": [
    "stem は 3x3 畳み込みと活性化（既定 ReLU6）",
    "各段は 1x1 拡張、活性化、3x3 depthwise、活性化、（任意で SE）、1x1 射影（線形）、入力と同じ形なら残差加算",
    "Policy Head は 1x1 畳み込みの線形出力を平坦化する",
    "Value Head は全マスの平均、全結合、ReLU、全結合、tanh",
    "config.use_se が true なら depthwise の後に SE（平均、全結合、ReLU、全結合、hard-sigmoid で各チャンネルに倍率を掛ける）を入れる",
    "活性化は config.activation で ReLU6 か h-swish を選ぶ"
  ],
  "補足": [
    "初期値は seed から決定的に作る（同じ seed と設定なら同じ出力）。SE なしの場合は乱数の列が変わらない",
    "学習は本層に含めない。重みの更新は別層（Issue #400 の後続）で扱う"
  ]
}
*/
class BoardMobileNet {
  public:
    /*
    {
      "責務": {
        "BoardMobileNet": "設定を検査し、seed から決定的に重みを作る"
      },
      "引数": {
        "config": "モデルの設定",
        "seed": "初期値の乱数種"
      },
      "エラー": "設定値が 0 以下などの不正なら std::invalid_argument を投げる"
    }
    */
    BoardMobileNet(BoardMobileNetConfig config, std::uint64_t seed);

    /*
    {
      "責務": {
        "forward": "特徴面から Policy の logit 列と Value を計算する"
      },
      "引数": {
        "planes": "CHW 順の入力特徴面。大きさは input_channels × 81"
      },
      "戻り値": "Policy の logit 列と Value",
      "エラー": "入力の大きさが合わなければ std::invalid_argument を投げる",
      "副作用": "なし（重みと内部状態を変えない）"
    }
    */
    PolicyValueOutput forward(const std::vector<float>& planes) const;

    /*
    {
      "責務": {
        "parameter_count": "全重みとバイアスの総数を返す。規模の比較に使う"
      },
      "戻り値": "パラメータの総数"
    }
    */
    std::size_t parameter_count() const;

    /*
    {
      "責務": {
        "config": "構築時の設定を読み取り専用で返す"
      },
      "戻り値": "設定値への参照"
    }
    */
    const BoardMobileNetConfig& config() const;

    /*
    {
      "責務": { "trunk_features": "stem と全段を通した特徴面（Head の直前）を返す。蒸留で特徴を再利用する" },
      "引数": { "planes": "CHW 順の入力特徴面。大きさは input_channels × 81" },
      "戻り値": "width × 81 の特徴面",
      "エラー": "入力の大きさが合わなければ std::invalid_argument を投げる"
    }
    */
    std::vector<float> trunk_features(const std::vector<float>& planes) const;

    /*
    {
      "責務": { "train_heads": "trunk を固定し、Policy Head と Value Head を1標本だけ勾配降下で更新する（蒸留用、Issue #400）" },
      "引数": {
        "features": "trunk_features の結果",
        "policy_indices": "学習対象の logit の添字（合法手に対応する添字）",
        "policy_target": "policy_indices と同じ順の教師確率（合計1）",
        "value_target": "教師の評価値（-1 から 1）",
        "learning_rate": "学習率（0 より大きい有限値）"
      },
      "戻り値": "更新前の損失（方策の交差エントロピー + 評価値の二乗誤差）",
      "エラー": "大きさや添字、学習率が不正なら std::invalid_argument を投げる",
      "副作用": "Policy Head と Value Head の重みを更新する"
    }
    */
    float train_heads(const std::vector<float>& features, const std::vector<std::size_t>& policy_indices,
                      const std::vector<float>& policy_target, float value_target, float learning_rate);

    /*
    {
      "責務": { "quantized": "全ての重みとバイアスを指定の精度へ丸めたモデルの複製を返す（量子化の研究用、Issue #400）" },
      "引数": { "mode": "丸め方（FP16 は仮数10bit、INT8 はテンソルごとの対称量子化。Issue #400）" },
      "戻り値": "丸めた重みを持つモデル。計算は FP32 のままなので速度は変わらない",
      "副作用": "なし"
    }
    */
    BoardMobileNet quantized(QuantizationMode mode) const;

  private:
    // 1つの層の重みとバイアス。形状は呼び出し側が設定から決める。
    struct Layer {
        std::vector<float> weight;
        std::vector<float> bias;
    };

    // inverted residual の1段。拡張・depthwise・射影の3層と、use_se の時だけ使う SE の2層からなる。
    // SE を使わない時は se_reduce と se_expand の重みは空になる。
    struct InvertedResidual {
        Layer expand;
        Layer depthwise;
        Layer project;
        Layer se_reduce;
        Layer se_expand;
    };

    BoardMobileNetConfig config_;
    Layer stem_;
    std::vector<InvertedResidual> blocks_;
    Layer policy_;
    Layer value_fc1_;
    Layer value_fc2_;
};

} // namespace kadoka::lyrical_slime
