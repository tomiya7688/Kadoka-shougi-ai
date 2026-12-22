#pragma once

#include "kadoka/position.hpp"

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace kadoka::shogi::doors {

// 入力は盤面の各マスを 29 状態（空 + 14 種 x 2 色）の one-hot で表す（#320 低水準 token の最初の baseline）
inline constexpr std::size_t kSquareStates = 29;
// 持ち駒の種類数（歩・香・桂・銀・金・角・飛）
inline constexpr std::size_t kHandTypes = 7;
// 盤面 81 マス x 29 状態 + 持ち駒 2 色 x 7 種（枚数 / 18）+ 手番 one-hot 2
inline constexpr std::size_t kHandOffset = 81 * kSquareStates;
inline constexpr std::size_t kSideOffset = kHandOffset + 2 * kHandTypes;
inline constexpr std::size_t kInputSize = kSideOffset + 2;
// 盤上の移動は from(81) x to(81) x 成り(2)。駒打ちは種類(7) x 打つ先(81)
inline constexpr std::size_t kBoardMoveCount = 81 * 81 * 2;
inline constexpr std::size_t kDropMoveCount = kHandTypes * 81;
inline constexpr std::size_t kPolicySize = kBoardMoveCount + kDropMoveCount;

/*
{
  "責務": { "encode_position": "局面を低水準の入力ベクトル（盤面 token・持ち駒・手番）へ変換する。意味付きの特徴は作らない" },
  "処理": [
    "盤面の 81 マスについて、空または（色, 駒種）の状態を one-hot で置く",
    "持ち駒は色と種類ごとに枚数を 18 で割った値を置く（18 は歩の最大枚数 18 枚に合わせた除数）",
    "手番は先手と後手の one-hot で置く"
  ],
  "引数": { "position": "入力に変換する局面" },
  "戻り値": { "input": "長さ kInputSize の入力ベクトル" },
  "副作用": { "なし": "局面は変更しない" },
  "補足": ["王の安全・駒得などの意味付き feature は含めない（Issue #320 の Pure 条件）"]
}
*/
[[nodiscard]] std::vector<float> encode_position(const Position& position);

/*
{
  "責務": { "move_index": "合法手を policy 出力の添字（0 以上 kPolicySize 未満）へ写す" },
  "処理": [
    "盤上の手は (from * 81 + to) * 2 + 成りの有無 の添字にする",
    "駒打ちは kBoardMoveCount + (駒種 - 1) * 81 + 打つ先の添字にする"
  ],
  "引数": { "move": "添字に写す手" },
  "戻り値": { "index": "policy 出力の添字" },
  "エラー": { "std::invalid_argument": "打つ駒種が持ち駒の範囲（歩から飛まで）に無い" }
}
*/
[[nodiscard]] std::size_t move_index(const Move& move);

/*
{
  "責務": { "DenseLayer": "全結合層の重みとバイアスを保持する" },
  "フィールド": {
    "in": "入力の次元数",
    "out": "出力の次元数",
    "weight": "out 行 in 列の行優先の重み（長さ in * out）",
    "bias": "出力ごとのバイアス（長さ out）"
  }
}
*/
struct DenseLayer {
    std::size_t in{0};
    std::size_t out{0};
    std::vector<float> weight{};
    std::vector<float> bias{};
};

/*
{
  "責務": { "NetworkOutput": "1 回の順伝播の結果（方策の logit と局面の価値）を保持する" },
  "フィールド": {
    "policy_logits": "kPolicySize 個の方策 logit（手の添字で引く。合法 mask は呼び出し側で掛ける）",
    "value": "手番側から見た勝率の推定。[-1,1]"
  }
}
*/
struct NetworkOutput {
    std::vector<float> policy_logits{};
    float value{0.0f};
};

/*
{
  "責務": { "DoorsNetwork": "全結合層だけで作る Policy / Value 網の順伝播と、重みの生成・読み書きを担う" },
  "処理": [
    "隠れ層は ReLU、方策 head は線形、価値 head は tanh で [-1,1] にする",
    "重みは seed から決まる一様乱数で初期化するか、重みファイルから読む",
    "重みファイルは人が差し替える入口であり、この型は自動では更新しない"
  ],
  "フィールド": { "layers_": "隠れ層、方策 head、価値 head の順の層列" },
  "補足": [
    "学習（自己対局・データセット）はこの型に含めない（後続の実装で扱う。Issue #320）",
    "層の並びは 隠れ層 1 以上 + 方策 + 価値 とする"
  ]
}
*/
class DoorsNetwork {
  public:
    /*
    {
      "責務": { "DoorsNetwork": "層列を受けて網を作り、形状を検査する" },
      "処理": [
        "層数は隠れ層 1 以上 + 方策 + 価値の 3 以上であること",
        "先頭層の入力は kInputSize、隣接層の次元は一致すること",
        "方策の出力は kPolicySize、価値の出力は 1 であること"
      ],
      "引数": { "layers": "隠れ層、方策 head、価値 head の順の層列" },
      "エラー": { "std::invalid_argument": "層の形状・重み数・バイアス数が仕様と一致しない" }
    }
    */
    explicit DoorsNetwork(std::vector<DenseLayer> layers);

    /*
    {
      "責務": { "seeded": "seed から決まる一様乱数で重みを初期化した網を作る" },
      "処理": [
        "splitmix64 で乱数列を作り、各重みを [-1/sqrt(in), 1/sqrt(in)) の値にする",
        "バイアスは 0 にする"
      ],
      "引数": {
        "hidden_sizes": "隠れ層の幅の列（空は不可）",
        "seed": "乱数の種。同じ種なら同じ重み"
      },
      "戻り値": { "network": "初期化された網" },
      "エラー": { "std::invalid_argument": "hidden_sizes が空、または幅に 0 を含む" }
    }
    */
    [[nodiscard]] static DoorsNetwork seeded(const std::vector<std::size_t>& hidden_sizes, std::uint64_t seed);

    /*
    {
      "責務": { "load": "重みファイルを読んで網を作る（人が差し替えた重みを使う入口）" },
      "処理": [
        "先頭の見出し DOORS_WEIGHTS_V1 と層数を読む",
        "各層の in と out を読み、重み・バイアスの個数を検査する"
      ],
      "引数": { "path": "重みファイルのパス" },
      "戻り値": { "network": "読み込んだ網" },
      "エラー": { "std::runtime_error": "ファイルが開けない、見出しが違う、形状が仕様と違う、数値が欠けている" }
    }
    */
    [[nodiscard]] static DoorsNetwork load(const std::string& path);

    /*
    {
      "責務": { "save": "重みを人が読める text 形式でファイルへ書く" },
      "処理": [
        "見出し DOORS_WEIGHTS_V1 と層数を書く",
        "各層の in と out の行の後に、重みとバイアスを空白区切りで書く"
      ],
      "引数": { "path": "書き出し先のパス" },
      "副作用": { "ファイル": "path を上書きする" },
      "エラー": { "std::runtime_error": "書き出し先を開けない" }
    }
    */
    void save(const std::string& path) const;

    /*
    {
      "責務": { "forward": "入力ベクトルから方策 logit と価値を計算する" },
      "処理": [
        "隠れ層を順に、重み行列積・バイアス加算・ReLU で進める",
        "方策 head は線形の logit を返す",
        "価値 head は線形の出力に tanh を掛けて返す"
      ],
      "引数": { "input": "encode_position で作った長さ kInputSize の入力" },
      "戻り値": { "output": "方策 logit と価値" },
      "副作用": { "なし": "網の状態は変更しない" },
      "エラー": { "std::invalid_argument": "入力の長さが kInputSize と違う" }
    }
    */
    [[nodiscard]] NetworkOutput forward(const std::vector<float>& input) const;

    /*
    {
      "責務": { "hidden_sizes": "隠れ層の幅の列を返す（報告と構成の確認に使う）" },
      "戻り値": { "sizes": "隠れ層ごとの幅" }
    }
    */
    [[nodiscard]] std::vector<std::size_t> hidden_sizes() const;

    /*
    {
      "責務": { "parameter_count": "全層の重みとバイアスの総数を返す（計測の parameters に使う）" },
      "戻り値": { "count": "パラメータ数" }
    }
    */
    [[nodiscard]] std::uint64_t parameter_count() const;

    /*
    {
      "責務": { "flops_per_forward": "1 回の順伝播の積和演算数の 2 倍（乗算と加算）を返す（計測の FLOPs に使う）" },
      "戻り値": { "flops": "順伝播 1 回の演算数" }
    }
    */
    [[nodiscard]] std::uint64_t flops_per_forward() const;

  private:
    std::vector<DenseLayer> layers_;
};

} // namespace kadoka::shogi::doors
