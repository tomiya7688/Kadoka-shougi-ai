#include "kadoka/hypernetwork/hypernetwork.hpp"

#include <cmath>
#include <iostream>
#include <limits>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using kadoka::hypernetwork::AdapterLayer;
using kadoka::hypernetwork::AdapterShape;
using kadoka::hypernetwork::HypernetworkGenerator;

/* {
  "責務": {
    "require": "Releaseでも条件を評価し、失敗理由を報告する"
  },
  "処理": [
    "条件が偽なら例外を送出する"
  ],
  "引数": {
    "condition": "期待条件",
    "message": "失敗理由"
  },
  "戻り値": [],
  "エラー": [
    "期待条件が偽ならruntime_error"
  ]
} */
void require(bool condition, const std::string& message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

/* {
  "責務": {
    "near": "2つの実数がほぼ等しいかを判定する"
  },
  "処理": [
    "差の絶対値が1e-9以下なら等しいとみなす"
  ],
  "引数": {
    "left": "左辺",
    "right": "右辺"
  },
  "戻り値": {
    "equal": "ほぼ等しければtrue"
  },
  "副作用": "なし",
  "エラー": []
} */
bool near(double left, double right) {
    return std::fabs(left - right) <= 1e-9;
}

/* {
  "責務": {
    "make_example_generator": "検査用の生成器を作る（入力2・出力1の専門家、条件次元2）"
  },
  "処理": [
    "パラメータ数は出力×入力＋出力で3",
    "生成行列は3×2、生成バイアスの先頭だけ0.5とする"
  ],
  "引数": [],
  "戻り値": {
    "generator": "検査用の生成器"
  },
  "副作用": "なし",
  "エラー": []
} */
HypernetworkGenerator make_example_generator() {
    AdapterShape shape{2, 1};
    std::vector<double> matrix{1.0, 0.0, 0.0, 1.0, 1.0, 1.0};
    std::vector<double> bias{0.5, 0.0, 0.0};
    return HypernetworkGenerator(shape, 2, matrix, bias);
}

/* {
  "責務": {
    "check_parameter_count": "形からパラメータ数を求める"
  },
  "処理": [
    "出力×入力＋出力の値と一致するかを検査する",
    "次元0は拒否されることを検査する"
  ],
  "引数": [],
  "戻り値": [],
  "副作用": "なし",
  "エラー": [
    "期待と違う場合はruntime_error"
  ]
} */
void check_parameter_count() {
    require(AdapterShape{2, 1}.parameter_count() == 3, "2 inputs and 1 output must have 3 parameters");
    require(AdapterShape{4, 3}.parameter_count() == 15, "4 inputs and 3 outputs must have 15 parameters");
    bool rejected = false;
    try {
        (void)AdapterShape{0, 1}.parameter_count();
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "zero input_dim must be rejected");
}

/* {
  "責務": {
    "check_generate_values": "条件から作る重みとバイアス、そこからの出力を検査する"
  },
  "処理": [
    "条件(2,3)から重み(2.5,3)、バイアス5を作ることを確かめる",
    "入力(1,2)に対して 2.5+6+5=13.5 を返すことを確かめる"
  ],
  "引数": [],
  "戻り値": [],
  "副作用": "なし",
  "エラー": [
    "期待と違う場合はruntime_error"
  ]
} */
void check_generate_values() {
    HypernetworkGenerator generator = make_example_generator();
    std::vector<double> condition{2.0, 3.0};
    AdapterLayer layer = generator.generate(condition);

    require(layer.weight().size() == 2, "weight must have input_dim * output_dim entries");
    require(near(layer.weight()[0], 2.5), "first weight must be 0.5 + 2");
    require(near(layer.weight()[1], 3.0), "second weight must be 3");
    require(layer.bias().size() == 1 && near(layer.bias()[0], 5.0), "bias must be 2 + 3");

    std::vector<double> input{1.0, 2.0};
    std::vector<double> output = layer.forward(input);
    require(output.size() == 1 && near(output[0], 13.5), "output must be W x + b = 13.5");
}

/* {
  "責務": {
    "check_conditions_change_behavior": "条件が違うと専門家の出力が変わることを検査する"
  },
  "処理": [
    "2つの条件から作った専門家に同じ入力を与え、出力が違うことを確かめる"
  ],
  "引数": [],
  "戻り値": [],
  "副作用": "なし",
  "エラー": [
    "期待と違う場合はruntime_error"
  ]
} */
void check_conditions_change_behavior() {
    HypernetworkGenerator generator = make_example_generator();
    std::vector<double> input{1.0, 2.0};
    std::vector<double> first_condition{1.0, 0.0};
    std::vector<double> second_condition{0.0, 1.0};
    const double first = generator.generate(first_condition).forward(input)[0];
    const double second = generator.generate(second_condition).forward(input)[0];
    require(!near(first, second), "different conditions must give different specialists");
}

/* {
  "責務": {
    "check_invalid_inputs_are_rejected": "形・個数・有限性の不正を拒否することを検査する"
  },
  "処理": [
    "生成行列の個数違い、生成バイアスの個数違い、条件次元の違い、NaNの条件、入力次元の違い、重みの個数違い、無限大の入力を拒否する"
  ],
  "引数": [],
  "戻り値": [],
  "副作用": "なし",
  "エラー": [
    "拒否されない場合はruntime_error"
  ]
} */
void check_invalid_inputs_are_rejected() {
    const double nan = std::numeric_limits<double>::quiet_NaN();
    const double inf = std::numeric_limits<double>::infinity();
    const AdapterShape shape{2, 1};

    bool rejected = false;
    try {
        (void)HypernetworkGenerator(shape, 2, std::vector<double>(5, 0.0), std::vector<double>(3, 0.0));
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "generator matrix with a wrong size must be rejected");

    rejected = false;
    try {
        (void)HypernetworkGenerator(shape, 2, std::vector<double>(6, 0.0), std::vector<double>(2, 0.0));
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "generator bias with a wrong size must be rejected");

    rejected = false;
    try {
        (void)HypernetworkGenerator(shape, 2, std::vector<double>(6, nan), std::vector<double>(3, 0.0));
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "NaN in the generator matrix must be rejected");

    HypernetworkGenerator generator = make_example_generator();
    rejected = false;
    try {
        std::vector<double> wrong_condition{1.0};
        (void)generator.generate(wrong_condition);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "a condition with the wrong dimension must be rejected");

    rejected = false;
    try {
        std::vector<double> nan_condition{nan, 1.0};
        (void)generator.generate(nan_condition);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "NaN in the condition must be rejected");

    AdapterLayer layer = generator.generate(std::vector<double>{1.0, 1.0});
    rejected = false;
    try {
        std::vector<double> wrong_input{1.0, 2.0, 3.0};
        (void)layer.forward(wrong_input);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "an input with the wrong dimension must be rejected");

    rejected = false;
    try {
        std::vector<double> infinite_input{inf, 1.0};
        (void)layer.forward(infinite_input);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "infinite input must be rejected");

    rejected = false;
    try {
        (void)AdapterLayer(shape, std::vector<double>(1, 0.0), std::vector<double>(1, 0.0));
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "a weight with the wrong size must be rejected");
}

} // namespace

int main() {
    try {
        check_parameter_count();
        check_generate_values();
        check_conditions_change_behavior();
        check_invalid_inputs_are_rejected();
    } catch (const std::exception& error) {
        std::cerr << "kadoka_hypernetwork_test failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "kadoka_hypernetwork_test passed\n";
    return 0;
}
