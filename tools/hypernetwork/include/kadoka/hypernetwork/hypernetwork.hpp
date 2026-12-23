#pragma once

/* {
  "責務": "Issue #273（Hypernetwork / Adapter生成）の純粋部分を提供する。局面・相手・スタイルの条件ベクトルから、小型の線形専門家（重みとバイアスの組）を線形写像で生成し、その専門家で入力から出力を計算する。実際の学習とCore接続は後続",
  "依存": [
    "標準ライブラリのみ"
  ]
} */

#include <cstddef>
#include <span>
#include <vector>

namespace kadoka::hypernetwork {

/* {
  "責務": {
    "AdapterShape": "小型専門家（線形層）の入力次元と出力次元を表す"
  },
  "処理": [
    "入力次元と出力次元が1以上かを検査する",
    "パラメータ数（出力×入力の重み＋出力のバイアス）を返す"
  ],
  "フィールド": {
    "input_dim": "入力ベクトルの次元（1以上）",
    "output_dim": "出力ベクトルの次元（1以上）"
  }
} */
struct AdapterShape {
    std::size_t input_dim = 1;
    std::size_t output_dim = 1;

    /* {
      "責務": {
        "parameter_count": "専門家が持つパラメータ数を返す（メモリ比較の入口）"
      },
      "処理": [
        "出力次元×入力次元の重みと出力次元のバイアスを足す"
      ],
      "引数": [],
      "戻り値": {
        "count": "パラメータ数"
      },
      "エラー": [
        "std::invalid_argument: 入力次元または出力次元が0の場合"
      ]
    } */
    [[nodiscard]] std::size_t parameter_count() const;
};

/* {
  "責務": {
    "AdapterLayer": "生成された小型の線形層。重み（出力×入力、行優先）とバイアスで入力から出力を計算する"
  },
  "処理": [
    "重みとバイアスの個数が形と一致することを検査する",
    "入力の次元を検査してから W x + b を計算する"
  ],
  "フィールド": {
    "shape_": "入力次元と出力次元",
    "weight_": "出力×入力の重み（行優先）",
    "bias_": "出力次元のバイアス"
  }
} */
class AdapterLayer {
  public:
    /* {
      "責務": {
        "AdapterLayer": "形と重み・バイアスを受け取り、検査して線形層を作る"
      },
      "処理": [
        "形を検査する",
        "重みの個数が出力×入力、バイアスの個数が出力と一致するかを検査する",
        "重みとバイアスが全て有限値かを検査する"
      ],
      "引数": {
        "shape": "入力次元と出力次元",
        "weight": "出力×入力の重み（行優先）",
        "bias": "出力次元のバイアス"
      },
      "戻り値": {
        "layer": "計算に使える線形層"
      },
      "エラー": [
        "std::invalid_argument: 形が0、個数が一致しない、値が有限でない場合"
      ]
    } */
    AdapterLayer(AdapterShape shape, std::vector<double> weight, std::vector<double> bias);

    /* {
      "責務": {
        "forward": "入力から出力 W x + b を計算する"
      },
      "処理": [
        "入力の個数が入力次元と一致するかを検査する",
        "入力が全て有限値かを検査する",
        "行ごとに重みと入力の内積を取り、バイアスを足す"
      ],
      "引数": {
        "input": "入力次元の入力ベクトル"
      },
      "戻り値": {
        "output": "出力次元の出力ベクトル"
      },
      "副作用": "なし",
      "エラー": [
        "std::invalid_argument: 入力の個数が違う、または有限でない場合"
      ]
    } */
    [[nodiscard]] std::vector<double> forward(std::span<const double> input) const;

    /* {
      "責務": {
        "shape": "入力次元と出力次元を返す"
      },
      "処理": [
        "保持している形を返す"
      ],
      "引数": [],
      "戻り値": {
        "shape": "形"
      },
      "副作用": "なし",
      "エラー": []
    } */
    [[nodiscard]] const AdapterShape& shape() const noexcept;

    /* {
      "責務": {
        "weight": "重みを返す（出力×入力、行優先）"
      },
      "処理": [
        "保持している重みを参照で返す"
      ],
      "引数": [],
      "戻り値": {
        "weight": "重みの参照"
      },
      "副作用": "なし",
      "エラー": []
    } */
    [[nodiscard]] const std::vector<double>& weight() const noexcept;

    /* {
      "責務": {
        "bias": "バイアスを返す"
      },
      "処理": [
        "保持しているバイアスを参照で返す"
      ],
      "引数": [],
      "戻り値": {
        "bias": "バイアスの参照"
      },
      "副作用": "なし",
      "エラー": []
    } */
    [[nodiscard]] const std::vector<double>& bias() const noexcept;

  private:
    AdapterShape shape_{};
    std::vector<double> weight_{};
    std::vector<double> bias_{};
};

/* {
  "責務": {
    "HypernetworkGenerator": "条件ベクトルから小型線形層の重みとバイアスを作る線形写像を保持する。生成先の専門家の形は固定する"
  },
  "処理": [
    "生成行列（パラメータ数×条件次元、行優先）と生成バイアス（パラメータ数）を検査して保持する",
    "条件ベクトルに生成行列を掛けてバイアスを足し、パラメータ列を作る",
    "パラメータ列を重み（出力×入力）とバイアス（出力）に分けて AdapterLayer を作る"
  ],
  "フィールド": {
    "shape_": "生成する専門家の入力次元と出力次元",
    "condition_dim_": "条件ベクトルの次元",
    "generator_matrix_": "パラメータ数×条件次元の生成行列（行優先）",
    "generator_bias_": "パラメータ数の生成バイアス"
  }
} */
class HypernetworkGenerator {
  public:
    /* {
      "責務": {
        "HypernetworkGenerator": "生成する専門家の形と線形写像を受け取り、検査して生成器を作る"
      },
      "処理": [
        "専門家の形と条件次元が1以上かを検査する",
        "生成行列の個数がパラメータ数×条件次元と一致するかを検査する",
        "生成バイアスの個数がパラメータ数と一致するかを検査する",
        "生成行列と生成バイアスが全て有限値かを検査する"
      ],
      "引数": {
        "shape": "生成する専門家の入力次元と出力次元",
        "condition_dim": "条件ベクトルの次元",
        "generator_matrix": "パラメータ数×条件次元の生成行列（行優先）",
        "generator_bias": "パラメータ数の生成バイアス"
      },
      "戻り値": {
        "generator": "条件から専門家を作れる生成器"
      },
      "エラー": [
        "std::invalid_argument: 次元が0、個数が一致しない、値が有限でない場合"
      ]
    } */
    HypernetworkGenerator(AdapterShape shape, std::size_t condition_dim, std::vector<double> generator_matrix,
                          std::vector<double> generator_bias);

    /* {
      "責務": {
        "generate": "条件ベクトルから小型の専門家（線形層）を生成する"
      },
      "処理": [
        "条件の個数が条件次元と一致するかを検査する",
        "条件が全て有限値かを検査する",
        "生成行列と条件の積にバイアスを足してパラメータ列を作る",
        "先頭の出力×入力個を重み、残りの出力個をバイアスとして AdapterLayer を作る"
      ],
      "引数": {
        "condition": "局面・相手・スタイルなどを並べた条件ベクトル"
      },
      "戻り値": {
        "layer": "条件に応じた重みを持つ小型の線形層"
      },
      "副作用": "なし",
      "エラー": [
        "std::invalid_argument: 条件の個数が違う、または有限でない場合"
      ]
    } */
    [[nodiscard]] AdapterLayer generate(std::span<const double> condition) const;

    /* {
      "責務": {
        "condition_dim": "条件ベクトルの次元を返す"
      },
      "処理": [
        "保持している条件次元を返す"
      ],
      "引数": [],
      "戻り値": {
        "condition_dim": "条件次元"
      },
      "副作用": "なし",
      "エラー": []
    } */
    [[nodiscard]] std::size_t condition_dim() const noexcept;

    /* {
      "責務": {
        "shape": "生成する専門家の形を返す"
      },
      "処理": [
        "保持している形を返す"
      ],
      "引数": [],
      "戻り値": {
        "shape": "生成する専門家の形"
      },
      "副作用": "なし",
      "エラー": []
    } */
    [[nodiscard]] const AdapterShape& shape() const noexcept;

  private:
    AdapterShape shape_{};
    std::size_t condition_dim_ = 1;
    std::vector<double> generator_matrix_{};
    std::vector<double> generator_bias_{};
};

} // namespace kadoka::hypernetwork
