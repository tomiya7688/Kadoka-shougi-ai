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
  "責務": { "GhostFeatureKind": "出力チャンネル 1 本が intrinsic（primary conv の出力）か ghost（cheap op の出力）かを区別する（#401）" },
  "値": {
    "Intrinsic": "primary conv（1x1）が直接作る特徴。intrinsic-only の評価ではこれだけを使う",
    "Ghost": "intrinsic 特徴から depthwise の cheap op で作る特徴"
  },
  "補足": ["intrinsic の本数は ghost_module_cost の intrinsic_channels と一致する（#401）"]
}
*/
enum class GhostFeatureKind : std::uint8_t {
    Intrinsic,
    Ghost,
};

/*
{
  "責務": { "GhostFeatureSlot": "Ghost Module の出力チャンネル 1 本が、どの intrinsic 特徴から生成されるかを表す（#401）" },
  "フィールド": {
    "kind": "intrinsic か ghost か",
    "source_intrinsic": "この出力の元になる intrinsic 特徴の番号（0 から intrinsic_channels - 1）。intrinsic のときは自分自身の番号",
    "ghost_ordinal": "ghost のときの cheap op 出力の番号（0 から ghost_channels - 1）。intrinsic のときは 0"
  },
  "補足": ["出力チャンネルの並びは、先頭に intrinsic、続けて ghost の順（#401 の v0）"]
}
*/
struct GhostFeatureSlot {
    GhostFeatureKind kind{GhostFeatureKind::Intrinsic};
    std::uint32_t source_intrinsic{0};
    std::uint32_t ghost_ordinal{0};
};

/*
{
  "責務": { "ghost_feature_plan": "Ghost Module の各出力チャンネルが、どの intrinsic 特徴から生成されるかの規則を返す（学習なし、#401）" },
  "処理": [
    "ghost_module_spec_error で形状を検査し、違反なら std::invalid_argument を投げる",
    "出力の先頭 intrinsic_channels 本を Intrinsic とし、source_intrinsic を自分の番号にする",
    "残りの ghost_channels 本を Ghost とし、ghost_ordinal を 0 から順に振る",
    "Ghost の source_intrinsic を ghost_ordinal / (ratio - 1) で求める（intrinsic 1 本から ratio - 1 本の ghost を作る規則）"
  ],
  "引数": { "spec": "規則を求める Ghost Module の形状" },
  "戻り値": { "slots": "出力チャンネル順の GhostFeatureSlot の列。長さは out_channels" },
  "補足": [
    "ratio 1 では ghost が無く、全て Intrinsic になる（#401）",
    "ghost_channels <= intrinsic_channels * (ratio - 1) が常に成り立つため、source_intrinsic は intrinsic の範囲に収まる（ceil の切り上げ分は末尾で切り詰める）",
    "何が ghost かを手で決めず、規則は本数と対応だけを定める。cheap op の重みは学習で決める前提（#401）"
  ]
}
*/
[[nodiscard]] std::vector<GhostFeatureSlot> ghost_feature_plan(const GhostModuleSpec& spec);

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
  "補足": ["値が大きいほど似た特徴が並ぶ（冗長）。effective rank など他の指標は未実装（#401）"]
}
*/
[[nodiscard]] double mean_abs_channel_correlation(const std::vector<std::vector<double>>& activations);

/*
{
  "責務": { "effective_rank": "チャンネル活性の実効ランク（特異値分布のエントロピー指数）を返し、特徴の次元の広がりを測る" },
  "処理": [
    "チャンネルごとにサンプル方向の平均を引いて中心化する",
    "チャンネル間の Gram 行列（C x C）を作り、Jacobi 法で固有値を求める",
    "固有値の平方根を特異値 sigma_i とし、p_i = sigma_i / sum(sigma) のエントロピー H = -sum(p_i log p_i) を求める",
    "exp(H) を返す"
  ],
  "引数": { "activations": "activations[channel][sample] の活性。全チャンネルのサンプル数は同じであること" },
  "戻り値": { "effective_rank": "[1, チャンネル数] の実数。全チャンネルが定数（分散 0）なら 0" },
  "補足": [
    "全チャンネルが互いに独立で同じ大きさなら値はチャンネル数に近づく。1 本に潰れていれば 1 に近づく",
    "チャンネルが 1 未満かサンプルが 2 未満なら 0 を返す",
    "固有値分解は固定回数の sweep を上限とし、収束判定で打ち切る（Jacobi の既定上限、#401）"
  ]
}
*/
[[nodiscard]] double effective_rank(const std::vector<std::vector<double>>& activations);

/*
{
  "責務": { "GhostBottleneckSpec": "Ghost Bottleneck 1 段の形状を保持する。expand と project の 2 つの Ghost Module からなる（v0、#401）" },
  "フィールド": {
    "in_channels": "入力チャンネル数。1 以上",
    "mid_channels": "expand の出力であり project の入力になるチャンネル数。1 以上",
    "out_channels": "project の出力チャンネル数。1 以上。in_channels と等しいときだけ residual を持つ",
    "ratio": "expand と project で共通の ghost ratio。1, 2, 3, 4 のいずれか（既定 2、#401 の暫定値）",
    "cheap_kernel": "expand と project で共通の cheap op カーネル。3 か 5（既定 3、#401 の暫定値）"
  },
  "補足": [
    "盤面は 9x9 のまま保持し、stride は持たない（stride 1 固定、no-downsample）",
    "optional な spatial depthwise と SE は未定義（仕様不足、#401）のため v0 に含めない"
  ]
}
*/
struct GhostBottleneckSpec {
    std::uint32_t in_channels{1};
    std::uint32_t mid_channels{1};
    std::uint32_t out_channels{1};
    std::uint32_t ratio{2};
    std::uint32_t cheap_kernel{3};
};

/*
{
  "責務": { "GhostBottleneckCost": "Ghost Bottleneck 1 段のパラメータ数と 9x9 盤面 1 局面あたりの積和数を保持する" },
  "フィールド": {
    "residual": "残差接続があるか。in_channels と out_channels が等しければ true",
    "expand": "expand 側 Ghost Module（in_channels から mid_channels）のコスト",
    "project": "project 側 Ghost Module（mid_channels から out_channels）のコスト",
    "total_params": "expand と project の重み数の合計（primary と cheap の合計）",
    "total_macs": "expand と project の 9x9 盤面 1 局面あたりの積和数の合計（primary と cheap の合計）"
  },
  "補足": ["残差加算はチャンネル単位の加算のみで、積和数には含めない"]
}
*/
struct GhostBottleneckCost {
    bool residual{false};
    GhostModuleCost expand{};
    GhostModuleCost project{};
    std::uint64_t total_params{0};
    std::uint64_t total_macs{0};
};

/*
{
  "責務": { "ghost_bottleneck_spec_error": "Ghost Bottleneck の形状が仕様内か検査し、違反の理由を返す" },
  "処理": [
    "mid_channels, out_channels が 1 以上かを確かめる",
    "expand と project の形状（in_channels -> mid_channels、mid_channels -> out_channels）を ghost_module_spec_error で検査する"
  ],
  "引数": { "spec": "検査する Ghost Bottleneck の形状" },
  "戻り値": { "error": "違反が無ければ空。違反があれば最初の理由を日本語で返す" },
  "補足": ["例外を投げず、呼び出し側が判断できるよう理由を返す"]
}
*/
[[nodiscard]] std::optional<std::string> ghost_bottleneck_spec_error(const GhostBottleneckSpec& spec);

/*
{
  "責務": { "ghost_bottleneck_cost": "Ghost Bottleneck の expand と project のコストを合わせて計算する" },
  "処理": [
    "ghost_bottleneck_spec_error で形状を検査し、違反なら std::invalid_argument を投げる",
    "ghost_module_cost を expand と project のそれぞれに適用する",
    "in_channels と out_channels が等しければ residual を true にする",
    "重み数と積和数を expand と project で足し合わせる"
  ],
  "引数": { "spec": "計算する Ghost Bottleneck の形状" },
  "戻り値": { "cost": "residual の有無、2 つの Ghost Module のコスト、合計の重み数と積和数を入れた GhostBottleneckCost" },
  "補足": ["検査は ghost_module_spec_error と同じ規則に従う。wall-clock は benchmark で測る（未実装、#401）"]
}
*/
[[nodiscard]] GhostBottleneckCost ghost_bottleneck_cost(const GhostBottleneckSpec& spec);

/*
{
  "責務": { "BoardGhostChainSpec": "Board-GhostNet の stem 出力から Ghost Bottleneck 群までの連結形状を保持する（依存なしの純粋な形状、#401）" },
  "フィールド": {
    "stem_channels": "stem の出力チャンネル数。最初の段の in_channels と一致しなければならない。1 以上",
    "board_size": "盤面の一辺。9 でなければならない（9x9 を維持する）",
    "stride": "段の stride。1 でなければならない（downsample なし、#401 の v0）",
    "stages": "Ghost Bottleneck の列。前段の out_channels が次段の in_channels と一致すること。1 段以上"
  },
  "補足": ["学習や Trainer には依存しない。BoardGhostNet 本体は学習基盤の整備後に作る（#401）"]
}
*/
struct BoardGhostChainSpec {
    std::uint32_t stem_channels{1};
    std::uint32_t board_size{9};
    std::uint32_t stride{1};
    std::vector<GhostBottleneckSpec> stages{};
};

/*
{
  "責務": { "board_ghost_chain_spec_error": "Board-GhostNet の連結形状が仕様内か検査し、違反の理由を返す" },
  "処理": [
    "stages が 1 段以上かを確かめる",
    "board_size が 9 か、stride が 1 かを確かめる（9x9 維持と downsample なし）",
    "stem_channels が 1 以上かを確かめる",
    "各段を ghost_bottleneck_spec_error で検査する",
    "先頭段の in_channels が stem_channels と一致するかを確かめる",
    "各段の out_channels が次段の in_channels と一致するかを確かめる"
  ],
  "引数": { "spec": "検査する連結形状" },
  "戻り値": { "error": "違反が無ければ空。違反があれば最初の理由を日本語で返す（段の違反は stage 番号つき）" },
  "補足": ["例外を投げず、呼び出し側が判断できるよう理由を返す"]
}
*/
[[nodiscard]] std::optional<std::string> board_ghost_chain_spec_error(const BoardGhostChainSpec& spec);

/*
{
  "責務": { "GhostModuleWeights": "Ghost Module の primary conv と cheap op の重みを保持する（#401）" },
  "フィールド": {
    "primary": "1x1 primary conv の重み。primary[intrinsic * in_channels + c] の flat 配列",
    "cheap": "cheap op（depthwise）の重み。cheap[g * k * k + kr * k + kc] の flat 配列",
    "primary_bias": "intrinsic ごとのバイアス。空ならバイアスなし",
    "cheap_bias": "ghost ごとのバイアス。空ならバイアスなし"
  },
  "補足": ["ghost g の元の intrinsic は ghost_feature_plan の規則（g / (ratio - 1)）に従う（#401）"]
}
*/
struct GhostModuleWeights {
    std::vector<float> primary;
    std::vector<float> cheap;
    std::vector<float> primary_bias{};
    std::vector<float> cheap_bias{};
};

/*
{
  "責務": { "ghost_module_forward": "9x9 盤面の入力に primary conv・cheap op・連結を行い、Ghost Module の出力を計算する（#401）" },
  "処理": [
    "形状と重み・入力の長さを検査する",
    "1x1 primary conv で intrinsic 特徴を作り、relu が真なら ReLU を掛ける",
    "ghost g を intrinsic (g / (ratio - 1)) の depthwise（ゼロ詰め、stride 1）で作り、relu が真なら ReLU を掛ける",
    "intrinsic の後ろに ghost を連結する。intrinsic_only なら ghost の位置は 0 のままにする"
  ],
  "引数": {
    "spec": "Ghost Module の形状",
    "weights": "primary と cheap の重みとバイアス",
    "input": "input[c * 81 + sq] の flat 配列（sq は行 * 9 + 列）。長さは in_channels * 81",
    "intrinsic_only": "真なら ghost を切った推論",
    "relu": "真なら intrinsic と ghost の両方に ReLU を掛ける（expand 用）。偽なら線形（project 用）"
  },
  "戻り値": { "output": "output[c * 81 + sq] の flat 配列。長さは out_channels * 81" },
  "エラー": "形状・長さが合わなければ std::invalid_argument を投げる"
}
*/
[[nodiscard]] std::vector<float> ghost_module_forward(const GhostModuleSpec& spec, const GhostModuleWeights& weights,
                                                      const std::vector<float>& input, bool intrinsic_only,
                                                      bool relu = false);

} // namespace kadoka::shogi::ghost
