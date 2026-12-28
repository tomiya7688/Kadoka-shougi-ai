#pragma once

#include "kadoka/ghost/ghost_module.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace kadoka::shogi::ghost {

/*
{
  "責務": { "BoardGhostNetConfig": "Board-GhostNet の入力・幅・段数・Ghost・SE・ヘッドの大きさを保持する（#401）" },
  "フィールド": {
    "version": "設定の版名。重みと結果を対応づける",
    "input_channels": "入力特徴面の枚数（特徴 schema は呼び出し側が決める）",
    "width": "stem と各段の入出力チャンネル数",
    "expand_channels": "各段の expand 後のチャンネル数",
    "blocks": "GhostBottleneck の段数",
    "ratio": "ghost ratio（1 から 4。1 は ghost なしの対照）",
    "cheap_kernel": "cheap op の一辺（3 か 5）",
    "spatial_kernel": "expand と project の間の depthwise の一辺（0 はなし、3 か 5）",
    "se_reduction": "SE の中間幅を expand の何分の1にするか（0 は SE なし）",
    "policy_channels": "Policy の出力チャンネル数。logit 数は 81 倍",
    "value_hidden": "Value Head の中間幅"
  },
  "補足": ["既定値はすべて実測前の仮の値（#401）。盤面は 9x9 のまま downsample しない"]
}
*/
struct BoardGhostNetConfig {
    std::string version{"yuyuru-s-v1"};
    std::uint32_t input_channels{32};  // 仮の値 #401
    std::uint32_t width{24};           // 仮の値 #401
    std::uint32_t expand_channels{48}; // 仮の値 #401
    std::uint32_t blocks{3};           // 仮の値 #401
    std::uint32_t ratio{2};            // 仮の値 #401
    std::uint32_t cheap_kernel{3};     // 仮の値 #401
    std::uint32_t spatial_kernel{0};   // 仮の値 #401
    std::uint32_t se_reduction{0};     // 仮の値 #401
    std::uint32_t policy_channels{8};  // 仮の値 #401
    std::uint32_t value_hidden{32};    // 仮の値 #401
};

/*
{
  "責務": { "YuyuruScale": "Yuyuru-XS / S / M / L の規模を表す（#401）" },
  "補足": ["幅と段数は Lyrical の規模と揃え、matched 比較をしやすくする（仮の値 #401）"]
}
*/
enum class YuyuruScale : std::uint8_t { XS, S, M, L };

/*
{
  "責務": { "yuyuru_config": "規模ごとの版つき設定を作る（#401）" },
  "引数": { "scale": "規模", "input_channels": "入力特徴面の枚数" },
  "戻り値": { "config": "XS/S は SE なし、M/L は SE（縮約 4）ありの設定" }
}
*/
[[nodiscard]] BoardGhostNetConfig yuyuru_config(YuyuruScale scale, std::uint32_t input_channels);

/*
{
  "責務": { "board_ghost_net_config_error": "設定が仕様内かを検査し、最初の違反理由を返す（#401）" },
  "処理": ["各大きさが 1 以上かを確かめる", "spatial_kernel と se_reduction の範囲を確かめる", "連結形状を board_ghost_chain_spec_error で検査する"],
  "引数": { "config": "検査する設定" },
  "戻り値": { "error": "違反が無ければ空" }
}
*/
[[nodiscard]] std::optional<std::string> board_ghost_net_config_error(const BoardGhostNetConfig& config);

/*
{
  "責務": { "GhostForwardOptions": "推論時の ghost の切り方と診断の記録先を指定する（#401）" },
  "フィールド": {
    "intrinsic_only": "真なら全 Ghost Module の ghost を切る（IntrinsicOnly）",
    "ablate_module": "指定した番号の Ghost Module だけ ghost を切る（段 b の expand は 2b、project は 2b+1）",
    "capture": "真なら各 Ghost Module の出力活性を結果へ記録する"
  }
}
*/
struct GhostForwardOptions {
    bool intrinsic_only{false};
    std::optional<std::size_t> ablate_module{};
    bool capture{false};
};

/*
{
  "責務": { "GhostActivation": "1 つの Ghost Module の出力活性を保持する（#401）" },
  "フィールド": {
    "intrinsic_channels": "先頭の intrinsic の本数",
    "channels": "出力の本数",
    "values": "channels * 81 の活性"
  }
}
*/
struct GhostActivation {
    std::uint32_t intrinsic_channels{0};
    std::uint32_t channels{0};
    std::vector<float> values;
};

/*
{
  "責務": { "BoardGhostOutput": "共通の Policy / WDL Value の出力を保持する（#401）" },
  "フィールド": {
    "policy_logits": "81 * policy_channels の logit（channel 優先、行優先）",
    "wdl": "手番側の勝ち・引き分け・負けの確率",
    "value": "wdl の勝ち - 負け（-1 から 1）",
    "activations": "capture 指定時の Ghost Module ごとの活性"
  }
}
*/
struct BoardGhostOutput {
    std::vector<float> policy_logits;
    std::array<float, 3> wdl{};
    float value{0.0f};
    std::vector<GhostActivation> activations;
};

/*
{
  "責務": { "BoardGhostNet": "stem、GhostBottleneck の列、Policy/WDL Value Head を CPU で順伝播する（#401）" },
  "処理": [
    "stem は 3x3 畳み込みと ReLU",
    "各段は expand の Ghost Module（ReLU）、任意の depthwise、任意の SE、project の Ghost Module（線形）、残差加算",
    "Policy は 1x1 畳み込み、Value は全マス平均、全結合、ReLU、全結合 3、softmax"
  ],
  "補足": [
    "初期値は seed から決定的に作る。学習済み重みは load_parameters で読み込む",
    "正規化層は持たない。学習側の BatchNorm は export 時に重みとバイアスへ畳み込む（#401）"
  ]
}
*/
class BoardGhostNet {
  public:
    /*
    {
      "責務": { "BoardGhostNet": "設定を検査し、seed から重みを決定的に作る" },
      "引数": { "config": "設定", "seed": "乱数の種" },
      "エラー": "不正な設定は std::invalid_argument"
    }
    */
    BoardGhostNet(BoardGhostNetConfig config, std::uint64_t seed);

    /*
    {
      "責務": { "forward": "特徴面から Policy と WDL Value を計算する" },
      "引数": { "planes": "input_channels * 81 の特徴面", "options": "ghost の切り方と記録" },
      "戻り値": { "output": "Policy logit、WDL、value、任意の活性" },
      "エラー": "入力の長さが違えば std::invalid_argument"
    }
    */
    [[nodiscard]] BoardGhostOutput forward(const std::vector<float>& planes,
                                           const GhostForwardOptions& options = {}) const;

    /*
    {
      "責務": { "parameters": "全重みを固定の順（stem、段ごと、policy、value。各層は weight の次に bias）で 1 列にする" },
      "戻り値": { "values": "重みの列。torch 側の export と同じ順" }
    }
    */
    [[nodiscard]] std::vector<float> parameters() const;

    /*
    {
      "責務": { "load_parameters": "parameters と同じ順の重み列を読み込む（学習側との接続口）" },
      "引数": { "values": "重みの列" },
      "副作用": "重みを置き換える",
      "エラー": "長さが違えば std::invalid_argument（重みは変えない）"
    }
    */
    void load_parameters(const std::vector<float>& values);

    /*
    {
      "責務": { "multiply_accumulates": "1 局面あたりの積和数（バイアスと加算は数えない）を返す" },
      "戻り値": { "macs": "積和数" }
    }
    */
    [[nodiscard]] std::uint64_t multiply_accumulates() const;

    /*
    {
      "責務": { "config": "構築時の設定を返す" },
      "戻り値": { "config": "設定への参照" }
    }
    */
    [[nodiscard]] const BoardGhostNetConfig& config() const noexcept {
        return config_;
    }

  private:
    // 重みとバイアスの組
    struct Layer {
        std::vector<float> weight;
        std::vector<float> bias;
    };
    // GhostBottleneck 1 段の重み。使わない層は空のまま
    struct Block {
        GhostModuleWeights expand;
        Layer spatial;
        Layer se_reduce;
        Layer se_expand;
        GhostModuleWeights project;
    };

    /*
    {
      "責務": { "tensors": "全重み列への参照を固定の順で返す（parameters と load_parameters の共通部）" },
      "戻り値": { "tensors": "重み列のポインタの並び" }
    }
    */
    std::vector<std::vector<float>*> tensors();

    BoardGhostNetConfig config_;
    Layer stem_;
    std::vector<Block> blocks_;
    Layer policy_;
    Layer value_fc1_;
    Layer value_fc2_;
};

/*
{
  "責務": { "GhostRedundancyReport": "局面群に対する冗長性と ghost の寄与の診断値を保持する（#401）" },
  "フィールド": {
    "modules": "Ghost Module ごとの診断（相関、実効ランク、intrinsic と ghost の RMS、ablation 感度）",
    "policy_contribution": "full と intrinsic-only の policy 分布の全変動距離の平均",
    "value_contribution": "full と intrinsic-only の value の差の絶対値の平均"
  },
  "補足": ["ablation 感度は、その Module だけ ghost を切った時の policy 全変動距離と value 差の和"]
}
*/
struct GhostRedundancyReport {
    struct Module {
        double channel_correlation{0.0};
        double effective_rank{0.0};
        double intrinsic_rms{0.0};
        double ghost_rms{0.0};
        double ablation_sensitivity{0.0};
    };
    std::vector<Module> modules;
    double policy_contribution{0.0};
    double value_contribution{0.0};
};

/*
{
  "責務": { "ghost_redundancy_diagnostics": "局面群で相関・実効ランク・活性の大きさ・ghost の寄与・ablation 感度を測る（#401）" },
  "処理": ["各局面を full で推論して活性を集める", "intrinsic-only と Module 単位の ablation を推論して差を平均する", "Module ごとに指標を計算する"],
  "引数": { "net": "診断するモデル", "positions": "特徴面の列（1 件以上）" },
  "戻り値": { "report": "診断値" },
  "エラー": "局面が空なら std::invalid_argument",
  "補足": ["棋力の差（GhostUtility）は対局結果を ghost_utility に渡して求める。本関数は出力の差だけを測る"]
}
*/
[[nodiscard]] GhostRedundancyReport ghost_redundancy_diagnostics(const BoardGhostNet& net,
                                                                 const std::vector<std::vector<float>>& positions);

/*
{
  "責務": { "GhostReferenceVariant": "Pure / Reference の 1 件の定義を保持する（#317、#401）" },
  "フィールド": {
    "id": "参加者 ID",
    "uses_policy": "Policy を着手選択に使う",
    "uses_value": "子局面の Value を着手選択に使う",
    "intrinsic_only": "ghost を切る",
    "search": "αβ探索を使う",
    "module_only": "Ghost Module 単体の参照（着手選択をしない）"
  }
}
*/
struct GhostReferenceVariant {
    std::string_view id;
    bool uses_policy;
    bool uses_value;
    bool intrinsic_only;
    bool search;
    bool module_only;
};

// Issue #401 の Pure / Reference 一覧
inline constexpr std::array<GhostReferenceVariant, 6> kGhostReferenceVariants{{
    {"pure_ghostnet_policy_v1", true, false, false, false, false},
    {"pure_ghostnet_value_v1", false, true, false, false, false},
    {"pure_board_ghostnet_v1", true, true, false, false, false},
    {"pure_ghost_module_v1", false, false, false, false, true},
    {"pure_ghost_intrinsic_only_v1", true, true, true, false, false},
    {"pure_ghostnet_guided_search_v1", false, true, false, true, false},
}};

} // namespace kadoka::shogi::ghost
