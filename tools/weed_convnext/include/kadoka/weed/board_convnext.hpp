#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace kadoka::weed {

/*
{
  "責務": {
    "kBoardSide": "将棋盤の1辺の升数を表す",
    "kBoardSquares": "将棋盤の升の総数を表す",
    "kWdlClasses": "Value の WDL の分類数（勝ち・引き分け・負け）を表す"
  },
  "処理": [
    "1: 盤面の大きさを定数として公開する"
  ],
  "引数": {},
  "戻り値": []
}
*/
inline constexpr uint32_t kBoardSide = 9;
inline constexpr uint32_t kBoardSquares = kBoardSide * kBoardSide;
inline constexpr uint32_t kWdlClasses = 3;

/*
{
  "責務": {
    "DownsampleMode": "trunk 内の盤面の縮小方式を表す。v0 は NONE（縮小なし）のみ対応する"
  },
  "処理": [
    "1: 縮小なしだけを列挙する（late 5x5 や多解像度は研究用で、#398 の後続単位）"
  ],
  "引数": {},
  "戻り値": []
}
*/
enum class DownsampleMode {
    kNone,
};

/*
{
  "責務": {
    "BoardConvNeXtSpec": "BoardConvNeXt の構成（channels・blocks・kernel・expansion・GRN・LayerScale・縮小方式・入出力の大きさ）を保持する"
  },
  "処理": [
    "1: 構成値を保持する",
    "2: validate_spec で妥当性を検査する"
  ],
  "引数": {},
  "戻り値": [],
  "フィールド": {
    "input_planes": "入力の盤面 planes の数（#397 の feature schema が未確定のため #398 で確定する）",
    "channels": "trunk のチャネル数 C",
    "blocks": "BoardConvNeXt block の数",
    "kernel_size": "depthwise conv の一辺（3・5・7 のいずれか）",
    "expansion_ratio": "pointwise 展開の倍率 r（展開後は rC）",
    "use_grn": "GRN を入れるか（ConvNeXt V2 の ablation）",
    "use_layer_scale": "LayerScale を入れるか",
    "downsample": "盤面の縮小方式（v0 は NONE のみ）",
    "policy_size": "Policy の logits の数（#397 の action encoding が未確定のため #398 で確定する）"
  },
  "副作用": "なし",
  "エラー": "validate_spec が std::invalid_argument を投げる",
  "補足": "既定の数値は仮の値（#398）。kernel の既定値 5、expansion_ratio の既定値 4 は kernel と expansion の比較で確定する"
}
*/
struct BoardConvNeXtSpec {
    uint32_t input_planes = 1;
    uint32_t channels = 8;
    uint32_t blocks = 2;
    uint32_t kernel_size = 5;     // 仮の値 #398
    uint32_t expansion_ratio = 4; // 仮の値 #398
    bool use_grn = false;
    bool use_layer_scale = true;
    DownsampleMode downsample = DownsampleMode::kNone;
    uint32_t policy_size = 1;
};

/*
{
  "責務": {
    "WeedScale": "Issue #398 の初期グリッドの規模（S・M・L・XL）を表す"
  },
  "処理": [
    "1: 規模の名前を列挙する"
  ],
  "引数": {},
  "戻り値": []
}
*/
enum class WeedScale {
    kS,
    kM,
    kL,
    kXL,
};

/*
{
  "責務": {
    "depthwise_same_conv": "チャネルごとに k x k のカーネルを zero padding（same）で畳み込む"
  },
  "処理": [
    "1: 各チャネルの各升について、k x k の範囲のうち盤内の升だけを重みと掛けて足す",
    "2: バイアスを足す"
  ],
  "引数": {
    "input": "入力（C x 81、CHW）",
    "weight": "重み（[C][k*k]）",
    "bias": "バイアス（[C]）",
    "channels": "チャネル数 C",
    "kernel_size": "カーネルの一辺 k（奇数）"
  },
  "戻り値": "出力（C x 81、CHW）"
}
*/
std::vector<float> depthwise_same_conv(const std::vector<float>& input, const std::vector<float>& weight,
                                       const std::vector<float>& bias, std::size_t channels, std::size_t kernel_size);

/*
{
  "責務": {
    "make_weed_spec": "規模（S・M・L・XL）から BoardConvNeXtSpec を作る。channels と blocks は Issue #398 の初期グリッドに従う"
  },
  "処理": [
    "1: 規模に応じて channels と blocks を設定する",
    "2: 入力 planes と Policy の数を設定する",
    "3: kernel 5・expansion 4・GRN なし・LayerScale ありを既定にする（仮の値 #398）"
  ],
  "引数": {
    "scale": "規模",
    "input_planes": "入力の盤面 planes の数",
    "policy_size": "Policy の logits の数"
  },
  "戻り値": "規模に対応する構成"
}
*/
BoardConvNeXtSpec make_weed_spec(WeedScale scale, uint32_t input_planes, uint32_t policy_size);

/*
{
  "責務": {
    "validate_spec": "構成の値が v0 で扱える範囲か検査する"
  },
  "処理": [
    "1: input_planes・channels・blocks・expansion_ratio・policy_size が 0 でないことを確認する",
    "2: kernel_size が 3・5・7 のいずれかであることを確認する",
    "3: downsample が NONE であることを確認する",
    "4: 違反があれば std::invalid_argument を投げる"
  ],
  "引数": {
    "spec": "検査する構成"
  },
  "戻り値": "なし（違反時は例外）"
}
*/
void validate_spec(const BoardConvNeXtSpec& spec);

/*
{
  "責務": {
    "count_parameters": "構成から、モデルの学習パラメータ数を解析的に求める"
  },
  "処理": [
    "1: stem の 3x3 conv の重みとバイアスを数える",
    "2: block ごとに depthwise・LayerNorm・pointwise 2 本・GRN・LayerScale を数える",
    "3: Policy head（1x1 conv と全結合）と Value head（全結合）を数える"
  ],
  "引数": {
    "spec": "検査済みの構成"
  },
  "戻り値": "学習パラメータの総数"
}
*/
std::size_t count_parameters(const BoardConvNeXtSpec& spec);

/*
{
  "責務": {
    "estimate_inference_macs": "構成から、1局面の推論の積和演算数を求める。FLOPs の代わりの比較指標であり、GPU 実測の代わりにはしない"
  },
  "処理": [
    "1: stem と各 block の 9x9 上の積和数を数える",
    "2: Policy head と Value head の積和数を加える"
  ],
  "引数": {
    "spec": "検査済みの構成"
  },
  "戻り値": "積和演算の総数"
}
*/
std::size_t estimate_inference_macs(const BoardConvNeXtSpec& spec);

/*
{
  "責務": {
    "find_channels_for_param_budget": "基の構成（blocks・kernel・expansion_ratio 等）を保ったまま、学習パラメータ数が目標値に最も近くなる channels を探す。泉との matched-param 比較の入口であり、目標値そのものは決めない"
  },
  "処理": [
    "1: 基の構成を検査し、目標値が 1 以上であることを確認する",
    "2: channels を 1 から探索上限（1024、仮の値 #398）まで変えて count_parameters を求める",
    "3: 目標値との差が最も小さい channels を選ぶ（同点なら小さい方）",
    "4: 最良の値が探索上限に当たり、かつ目標値に届かない場合は例外にする"
  ],
  "引数": {
    "base": "検査済みの基の構成（channels は無視される）",
    "target_params": "目標の学習パラメータ数（1 以上）"
  },
  "戻り値": "目標値に最も近いパラメータ数になる channels",
  "エラー": "target_params が 0 のとき、または探索上限内で目標値に届かないときは std::invalid_argument を投げる",
  "補足": "パラメータ数は channels に対して単調増加のため、探索結果は目標値の両側の近い値になる。泉側の目標値は #397 の確定後に与える"
}
*/
std::uint32_t find_channels_for_param_budget(const BoardConvNeXtSpec& base, std::size_t target_params);

/*
{
  "責務": {
    "BlockParams": "1 つの BoardConvNeXt block の重みを保持する"
  },
  "処理": [
    "1: 各配列を row-major で保持する"
  ],
  "引数": {},
  "戻り値": [],
  "フィールド": {
    "dw_weight": "depthwise の重み [C][k*k]",
    "dw_bias": "depthwise のバイアス [C]",
    "ln_gamma": "LayerNorm の利得 [C]",
    "ln_beta": "LayerNorm のバイアス [C]",
    "pw1_weight": "pointwise 展開の重み [rC][C]",
    "pw1_bias": "pointwise 展開のバイアス [rC]",
    "grn_gamma": "GRN の利得 [rC]（use_grn のときだけ使う）",
    "grn_beta": "GRN のバイアス [rC]（use_grn のときだけ使う）",
    "pw2_weight": "pointwise 射影の重み [C][rC]",
    "pw2_bias": "pointwise 射影のバイアス [C]",
    "layer_scale": "LayerScale の係数 [C]（use_layer_scale のときだけ使う）"
  },
  "副作用": "なし",
  "エラー": "なし",
  "補足": "配列の大きさは spec から決まる"
}
*/
struct BlockParams {
    std::vector<float> dw_weight;
    std::vector<float> dw_bias;
    std::vector<float> ln_gamma;
    std::vector<float> ln_beta;
    std::vector<float> pw1_weight;
    std::vector<float> pw1_bias;
    std::vector<float> grn_gamma;
    std::vector<float> grn_beta;
    std::vector<float> pw2_weight;
    std::vector<float> pw2_bias;
    std::vector<float> layer_scale;
};

/*
{
  "責務": {
    "PolicyHead": "Policy の head を保持する。1x1 conv は凍結し、全結合層だけを学習対象にする"
  },
  "処理": [
    "1: trunk の出力に 1x1 conv と GELU を当て、81 升 x 2 の特徴を作る",
    "2: 特徴を全結合で Policy の logits にする"
  ],
  "引数": {},
  "戻り値": [],
  "フィールド": {
    "conv_weight": "1x1 conv の重み [2][C]（凍結）",
    "conv_bias": "1x1 conv のバイアス [2]（凍結）",
    "fc_weight": "全結合の重み [policy_size][2*81]（学習対象）",
    "fc_bias": "全結合のバイアス [policy_size]（学習対象）"
  },
  "副作用": "なし",
  "エラー": "なし",
  "補足": "81 升の位置を全結合で直接使うため、盤面の縮小はしない"
}
*/
struct PolicyHead {
    std::vector<float> conv_weight;
    std::vector<float> conv_bias;
    std::vector<float> fc_weight;
    std::vector<float> fc_bias;
};

/*
{
  "責務": {
    "ValueHead": "Value の head を保持する。盤面の平均プーリングのあと全結合で WDL の logits を作る"
  },
  "処理": [
    "1: trunk の出力を升の方向に平均する",
    "2: 平均のチャネルを全結合で WDL の logits にする"
  ],
  "引数": {},
  "戻り値": [],
  "フィールド": {
    "fc_weight": "全結合の重み [3][C]（学習対象）",
    "fc_bias": "全結合のバイアス [3]（学習対象）"
  },
  "副作用": "なし",
  "エラー": "なし",
  "補足": "WDL は勝ち・引き分け・負けの順"
}
*/
struct ValueHead {
    std::vector<float> fc_weight;
    std::vector<float> fc_bias;
};

/*
{
  "責務": {
    "PolicyValueOutput": "1局面の推論結果（Policy の logits と WDL の logits・確率）を保持する"
  },
  "処理": [
    "1: infer の結果を格納する"
  ],
  "引数": {},
  "戻り値": [],
  "フィールド": {
    "policy_logits": "Policy の logits（policy_size 個）",
    "wdl_logits": "WDL の logits（勝ち・引き分け・負けの順）",
    "wdl_probs": "WDL の確率（和は 1）"
  },
  "副作用": "なし",
  "エラー": "なし",
  "補足": "合法手の確率は legal_policy_probabilities で求める"
}
*/
struct PolicyValueOutput {
    std::vector<float> policy_logits;
    std::array<float, kWdlClasses> wdl_logits{};
    std::array<float, kWdlClasses> wdl_probs{};
};

/*
{
  "責務": {
    "BoardConvNeXtModel": "BoardConvNeXt の trunk・Policy head・Value head を持ち、局面から Policy と WDL を推論する。学習は head_trainer が行う"
  },
  "処理": [
    "1: 構成を検査し、seed から重みを決定的に初期化する",
    "2: trunk は stem の 3x3 conv と block の列で 9x9 のまま計算する",
    "3: Policy と Value は trunk の出力から head で求める"
  ],
  "引数": {
    "spec": "モデルの構成（検査してから使う）",
    "seed": "重みの初期化の乱数の種"
  },
  "戻り値": "なし（コンストラクタ）",
  "副作用": "なし",
  "エラー": "構成が不正なら std::invalid_argument",
  "補足": "planes は CHW の順（input_planes x 81）の float 配列とする"
}
*/
class BoardConvNeXtModel {
  public:
    BoardConvNeXtModel(const BoardConvNeXtSpec& spec, uint32_t seed);

    /*
    {
      "責務": {
        "trunk": "入力 planes から trunk の出力（C x 81）を求める"
      },
      "処理": [
        "1: stem の 3x3 conv を当てる",
        "2: 各 block を順に当てる"
      ],
      "引数": {
        "planes": "入力 planes（input_planes x 81、CHW）"
      },
      "戻り値": "trunk の出力（C x 81、CHW）"
    }
    */
    std::vector<float> trunk(const std::vector<float>& planes) const;

    /*
    {
      "責務": {
        "policy_features": "trunk の出力から Policy の全結合への入力（2 x 81）を求める"
      },
      "処理": [
        "1: 1x1 conv を当てる",
        "2: GELU を当てる"
      ],
      "引数": {
        "trunk_out": "trunk の出力（C x 81）"
      },
      "戻り値": "Policy の全結合への入力（2 x 81）"
    }
    */
    std::vector<float> policy_features(const std::vector<float>& trunk_out) const;

    /*
    {
      "責務": {
        "value_pooled": "trunk の出力から Value の全結合への入力（C）を求める"
      },
      "処理": [
        "1: 各チャネルの81升の平均を取る"
      ],
      "引数": {
        "trunk_out": "trunk の出力（C x 81）"
      },
      "戻り値": "Value の全結合への入力（C）"
    }
    */
    std::vector<float> value_pooled(const std::vector<float>& trunk_out) const;

    /*
    {
      "責務": {
        "infer": "1局面の Policy の logits と WDL を求める"
      },
      "処理": [
        "1: trunk を求める",
        "2: Policy head と Value head を当てる",
        "3: WDL の logits から確率を作る"
      ],
      "引数": {
        "planes": "入力 planes（input_planes x 81、CHW）"
      },
      "戻り値": "推論結果"
    }
    */
    PolicyValueOutput infer(const std::vector<float>& planes) const;

    /*
    {
      "責務": {
        "blocks": "BoardConvNeXt block の重みを返す（試験と検査で重みを直接確認・設定するため）"
      },
      "処理": [
        "1: block の配列への参照を返す"
      ],
      "引数": {},
      "戻り値": "block の重みの配列への参照"
    }
    */
    std::vector<BlockParams>& blocks();

    /*
    {
      "責務": {
        "blocks_const": "BoardConvNeXt block の重みを読み取り専用で返す"
      },
      "処理": [
        "1: block の配列への const 参照を返す"
      ],
      "引数": {},
      "戻り値": "block の重みの配列への const 参照"
    }
    */
    const std::vector<BlockParams>& blocks() const;

    /*
    {
      "責務": {
        "parameter_count": "保持している学習パラメータの総数を返す"
      },
      "処理": [
        "1: stem・block・head の配列の大きさを合計する"
      ],
      "引数": {},
      "戻り値": "学習パラメータの総数"
    }
    */
    std::size_t parameter_count() const;

    /*
    {
      "責務": {
        "spec": "構成を返す"
      },
      "処理": [
        "1: 保持している構成を返す"
      ],
      "引数": {},
      "戻り値": "構成"
    }
    */
    const BoardConvNeXtSpec& spec() const;

    /*
    {
      "責務": {
        "policy_head": "Policy head を返す（学習で全結合層を更新するため）"
      },
      "処理": [
        "1: Policy head への参照を返す"
      ],
      "引数": {},
      "戻り値": "Policy head への参照"
    }
    */
    PolicyHead& policy_head();

    /*
    {
      "責務": {
        "value_head": "Value head を返す（学習で全結合層を更新するため）"
      },
      "処理": [
        "1: Value head への参照を返す"
      ],
      "引数": {},
      "戻り値": "Value head への参照"
    }
    */
    ValueHead& value_head();

    /*
    {
      "責務": {
        "policy_head_const": "Policy head を読み取り専用で返す"
      },
      "処理": [
        "1: Policy head への const 参照を返す"
      ],
      "引数": {},
      "戻り値": "Policy head への const 参照"
    }
    */
    const PolicyHead& policy_head() const;

    /*
    {
      "責務": {
        "value_head_const": "Value head を読み取り専用で返す"
      },
      "処理": [
        "1: Value head への const 参照を返す"
      ],
      "引数": {},
      "戻り値": "Value head への const 参照"
    }
    */
    const ValueHead& value_head() const;

    /*
    {
      "責務": {
        "trunk_weights": "trunk（stem と block）の重みを読み取り専用で比較できるように返す"
      },
      "処理": [
        "1: stem の重みと各 block の全重みを連結して返す"
      ],
      "引数": {},
      "戻り値": "trunk の重みの連結（凍結の検査に使う）"
    }
    */
    std::vector<float> trunk_weights() const;

  private:
    BoardConvNeXtSpec spec_;
    std::vector<float> stem_weight_; // [C][input_planes][3][3]
    std::vector<float> stem_bias_;   // [C]
    std::vector<BlockParams> blocks_;
    PolicyHead policy_;
    ValueHead value_;
};

/*
{
  "責務": {
    "legal_policy_probabilities": "Policy の logits を合法手の集合だけに制限した softmax の確率を求める"
  },
  "処理": [
    "1: 合法手の logits の最大値を引いて指数を取る",
    "2: 合法手の中だけで正規化する"
  ],
  "引数": {
    "output": "推論結果",
    "legal_moves": "合法手の Policy index の一覧（空は不可、範囲内であること）"
  },
  "戻り値": "合法手の順に並んだ確率（和は 1）"
}
*/
std::vector<float> legal_policy_probabilities(const PolicyValueOutput& output,
                                              const std::vector<uint32_t>& legal_moves);

} // namespace kadoka::weed
