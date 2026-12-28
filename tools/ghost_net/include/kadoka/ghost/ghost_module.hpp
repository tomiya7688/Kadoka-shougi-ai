#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace kadoka::shogi::ghost {

/*
{
  "責務": { "GhostModuleSpec": "Ghost Module 1 段の形状（入出力チャンネル、ghost ratio、cheap op のカーネル）を保持する" },
  "フィールド": {
    "in_channels": "入力チャンネル数。1 以上",
    "out_channels": "出力チャンネル数（intrinsic と ghost の合計）。1 以上",
    "ratio": "ghost ratio。out_channels / intrinsic_channels の目安。1, 2, 3, 4 のいずれか（既定 2、#401 の暫定値）",
    "cheap_kernel": "cheap op（depthwise）のカーネル一辺。3 か 5 のいずれか（既定 3、#401 の暫定値）"
  },
  "補足": [
    "ratio 1 は ghost を作らない基準（通常の 1x1 conv と同じ形）",
    "盤面は 9x9 で保持し、ダウンサンプリングは行わない（no-downsample の v0）"
  ]
}
*/
struct GhostModuleSpec {
    std::uint32_t in_channels{1};
    std::uint32_t out_channels{1};
    std::uint32_t ratio{2};
    std::uint32_t cheap_kernel{3};
};

/*
{
  "責務": { "GhostModuleCost": "Ghost Module の intrinsic / ghost の本数と、dense 基準との積和（パラメータ数・1 局面あたりの MAC 数）を保持する" },
  "フィールド": {
    "intrinsic_channels": "primary conv（1x1）が作る intrinsic 特徴の本数。ceil(out_channels / ratio)",
    "ghost_channels": "cheap op が作る ghost 特徴の本数。out_channels - intrinsic_channels",
    "primary_params": "primary conv の重み数。in_channels * intrinsic_channels",
    "cheap_params": "cheap op の重み数。ghost_channels * cheap_kernel * cheap_kernel",
    "dense_params": "同じ入出力の通常 1x1 conv の重み数。in_channels * out_channels",
    "primary_macs": "9x9 盤面 1 局面あたりの primary conv の積和数",
    "cheap_macs": "9x9 盤面 1 局面あたりの cheap op の積和数。ghost_channels * k * k * 81",
    "dense_macs": "9x9 盤面 1 局面あたりの通常 1x1 conv の積和数。in_channels * out_channels * 81"
  },
  "補足": ["intrinsic と ghost の合計は out_channels と一致する", "wall-clock 時間は別途 benchmark で測る（FLOPs だけで軽量性を判定しない）"]
}
*/
struct GhostModuleCost {
    std::uint32_t intrinsic_channels{0};
    std::uint32_t ghost_channels{0};
    std::uint64_t primary_params{0};
    std::uint64_t cheap_params{0};
    std::uint64_t dense_params{0};
    std::uint64_t primary_macs{0};
    std::uint64_t cheap_macs{0};
    std::uint64_t dense_macs{0};
};

/*
{
  "責務": { "ghost_module_spec_error": "Ghost Module の形状が仕様内か検査し、違反の理由を返す" },
  "処理": [
    "in_channels と out_channels が 1 以上かを確かめる",
    "ratio が 1, 2, 3, 4 のいずれかかを確かめる",
    "cheap_kernel が 3 か 5 かを確かめる"
  ],
  "引数": { "spec": "検査する Ghost Module の形状" },
  "戻り値": { "error": "違反が無ければ空。違反があれば最初の理由を日本語で返す" },
  "補足": ["例外を投げず、呼び出し側が判断できるよう理由を返す"]
}
*/
[[nodiscard]] std::optional<std::string> ghost_module_spec_error(const GhostModuleSpec& spec);

/*
{
  "責務": { "ghost_module_cost": "仕様から intrinsic / ghost の本数と dense 基準との積和を計算する" },
  "処理": [
    "ghost_module_spec_error で形状を検査し、違反なら std::invalid_argument を投げる",
    "intrinsic_channels を ceil(out_channels / ratio) で求め、残りを ghost_channels とする",
    "primary conv、cheap op、dense 1x1 conv のパラメータ数と 9x9 盤面 1 局面あたりの積和数を求める"
  ],
  "引数": { "spec": "計算する Ghost Module の形状（検査済みであること）" },
  "戻り値": { "cost": "本数・パラメータ数・積和数を入れた GhostModuleCost" },
  "補足": ["ratio 1 では ghost_channels が 0 になり、cheap_params と cheap_macs も 0 になる"]
}
*/
[[nodiscard]] GhostModuleCost ghost_module_cost(const GhostModuleSpec& spec);

/*
{
  "責務": { "ghost_utility": "ghost 特徴が棋力へ寄与する量 GhostUtility を、full と intrinsic-only の評価の差として返す" },
  "処理": ["full_score から intrinsic_only_score を引いた値を返す"],
  "引数": {
    "full_score": "ghost を含む通常推論の評価値（勝率や Elo など、同じ単位）",
    "intrinsic_only_score": "推論時に ghost を切った intrinsic-only の評価値（同じ単位）"
  },
  "戻り値": { "utility": "正なら ghost が寄与している。0 以下なら寄与が無い" },
  "補足": ["単位は呼び出し側が揃える。この関数は差を取るだけで、有意性の判定は行わない"]
}
*/
[[nodiscard]] double ghost_utility(double full_score, double intrinsic_only_score);

/*
{
  "責務": { "mean_abs_channel_correlation": "チャンネル間の活性の相関の絶対値の平均を返し、冗長性の指標にする" },
  "処理": [
    "チャンネルの組ごとに、サンプル方向の Pearson 相関係数の絶対値を求める",
    "分散が 0 のチャンネルを含む組の相関は 0 として扱う",
    "組の平均を返す"
  ],
  "引数": { "activations": "activations[channel][sample] の活性。全チャンネルのサンプル数は同じであること" },
  "戻り値": { "mean_abs_correlation": "[0,1] の平均。チャンネルが 2 未満かサンプルが 2 未満なら 0" },
  "補足": ["値が大きいほど似た特徴が並ぶ（冗長）。effective_rank も併せて見る（#401）"]
}
*/
[[nodiscard]] double mean_abs_channel_correlation(const std::vector<std::vector<double>>& activations);

/*
{
  "責務": { "effective_rank": "チャンネル共分散行列の固有値分布から effective rank（Roy & Vetterli 2007 の定義）を返し、特徴の実効的な自由度を冗長性の指標にする" },
  "処理": [
    "サンプル方向の共分散行列（チャンネル x チャンネル、標本分散の分母 S - 1）を作る",
    "Jacobi 法（巡回回転）で対称行列の固有値を求める。収束は非対角成分の二乗和が 1e-24 以下、または 100 掃引まで",
    "負に丸まった固有値（数値誤差）は 0 とし、固有値の総和で正規化した確率 p_i を作る",
    "exp(-sum p_i ln p_i) を返す（p_i が 0 の項は 0 とみなす）"
  ],
  "引数": { "activations": "activations[channel][sample] の活性。全チャンネルのサンプル数は同じであること" },
  "戻り値": { "effective_rank": "1 以上 C 以下の値。全チャンネルが独立で等分散なら C に近づき、全てが同一方向なら 1 に近づく。チャンネルが 0 か、サンプルが 2 未満か、総分散が 0 なら 0" },
  "補足": ["mean_abs_channel_correlation と違い、3 チャンネル以上の線形従属（相関は低いが張る空間が狭い場合）も検出できる", "分散 0 の全チャンネルは 0 を返す（相関指標の 0 とは意味が異なる）"]
}
*/
[[nodiscard]] double effective_rank(const std::vector<std::vector<double>>& activations);

/*
{
  "責務": { "GhostModuleWeights": "Ghost Module の primary conv と cheap op の重みを保持する。学習は行わず、呼び出し側が与えた値を使う" },
  "フィールド": {
    "primary": "1x1 primary conv の重み。primary[intrinsic * in_channels + c] の flat 配列（intrinsic 本 x 入力 c 本）",
    "cheap": "cheap op（depthwise）の重み。cheap[g * k * k + kr * k + kc] の flat 配列（ghost 本 x k x k）。k は cheap_kernel"
  },
  "補足": ["ghost g は intrinsic チャンネル (g mod intrinsic_channels) から作る", "重みの長さが形状と合わない場合は ghost_module_forward が std::invalid_argument を投げる"]
}
*/
struct GhostModuleWeights {
    std::vector<float> primary;
    std::vector<float> cheap;
};

/*
{
  "責務": { "ghost_module_forward": "9x9 盤面の入力に対し、primary conv・cheap op・連結を行って Ghost Module の出力を計算する" },
  "処理": [
    "ghost_module_spec_error と ghost_module_cost で形状を検査し、違反なら std::invalid_argument を投げる",
    "重みと入力の長さが形状と合わなければ std::invalid_argument を投げる",
    "1x1 primary conv で intrinsic 特徴を作る（活性化関数は掛けない）",
    "ghost g は intrinsic (g mod intrinsic_channels) に cheap_kernel の depthwise（ゼロ詰め、盤面と同じ 9x9）を掛けて作る",
    "intrinsic の後ろに ghost を連結して out_channels 本を返す。intrinsic_only が真なら ghost の部分を 0 にする"
  ],
  "引数": {
    "spec": "Ghost Module の形状",
    "weights": "primary と cheap の重み",
    "input": "input[c * 81 + sq] の flat 配列（sq は行 r * 9 + 列 c）。長さは in_channels * 81",
    "intrinsic_only": "真なら ghost を切った intrinsic-only の推論（ablation 用）"
  },
  "戻り値": { "output": "output[c * 81 + sq] の flat 配列。長さは out_channels * 81" },
  "補足": ["ghost の数は ratio で決まり、ratio 1 では cheap op を使わない", "intrinsic-only は ghost の位置をゼロで埋めるため、形状は full と同じになる（#401 の GhostUtility 用）"]
}
*/
[[nodiscard]] std::vector<float> ghost_module_forward(const GhostModuleSpec& spec, const GhostModuleWeights& weights,
                                                      const std::vector<float>& input, bool intrinsic_only);

} // namespace kadoka::shogi::ghost
