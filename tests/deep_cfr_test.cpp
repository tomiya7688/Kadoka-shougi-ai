#include "kadoka/deep_cfr/mlp_approximator.hpp"
#include "kadoka/deep_cfr/regret_matching.hpp"
#include "kadoka/deep_cfr/reservoir_buffer.hpp"

#include <cmath>
#include <cstddef>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using kadoka::deep_cfr::MlpApproximator;
using kadoka::deep_cfr::regret_matching;
using kadoka::deep_cfr::ReservoirBuffer;
using kadoka::deep_cfr::TrainingSample;

/* {
  "責務": {
    "require": "Releaseでも回帰条件を評価し、失敗理由を報告する"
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
void require(const bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

/* {
  "責務": {
    "near": "2つの浮動小数が許容誤差内で等しいかを判定する"
  },
  "処理": [
    "差の絶対値を許容誤差と比べる"
  ],
  "引数": {
    "lhs": "比較値",
    "rhs": "比較値",
    "tolerance": "許容誤差"
  },
  "戻り値": {
    "same": "許容誤差内ならtrue"
  }
} */
bool near(const double lhs, const double rhs, const double tolerance) {
    return std::abs(lhs - rhs) <= tolerance;
}

/* {
  "責務": {
    "test_regret_matching": "advantage の正の部分の正規化、合法性、全非正時の一様分布、不正入力を検証する"
  },
  "処理": [
    "正の部分を総和で割った値になることを確かめる",
    "非合法な正の値を無視することを確かめる",
    "全て非正なら合法手へ一様に割り振ることを確かめる",
    "不正入力で例外になることを確かめる"
  ],
  "引数": [],
  "戻り値": [],
  "エラー": [
    "期待と異なれば runtime_error"
  ]
} */
void test_regret_matching() {
    const auto mixed = regret_matching(std::vector<double>{2.0, -1.0, 1.0, 0.0}, {true, true, true, true});
    require(near(mixed[0], 2.0 / 3.0, 1e-12), "regret_matching: 正の部分の正規化が違います");
    require(mixed[1] == 0.0 && mixed[3] == 0.0, "regret_matching: 非正の行動は確率0であるべきです");
    require(near(mixed[2], 1.0 / 3.0, 1e-12), "regret_matching: 2番目の正の行動の確率が違います");

    const auto illegal = regret_matching(std::vector<double>{5.0, 1.0}, {false, true});
    require(illegal[0] == 0.0 && near(illegal[1], 1.0, 1e-12), "regret_matching: 非合法な行動を無視できていません");

    const auto uniform = regret_matching(std::vector<double>{-1.0, -2.0, -3.0}, {true, false, true});
    require(near(uniform[0], 0.5, 1e-12) && uniform[1] == 0.0 && near(uniform[2], 0.5, 1e-12),
            "regret_matching: 全て非正の時は合法手へ一様に割り振るべきです");

    bool thrown = false;
    try {
        regret_matching(std::vector<double>{1.0}, {true, true});
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    require(thrown, "regret_matching: 長さ不一致で例外になるべきです");

    thrown = false;
    try {
        regret_matching(std::vector<double>{1.0}, {false});
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    require(thrown, "regret_matching: 合法手が無い時に例外になるべきです");

    thrown = false;
    try {
        regret_matching(std::vector<double>{std::nan("")}, {true});
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    require(thrown, "regret_matching: NaN で例外になるべきです");
}

/* {
  "責務": {
    "test_reservoir": "容量上限・総件数・小さい時の全保持・seed による再現性・復元抽出・空の抽出の例外を検証する"
  },
  "処理": [
    "容量を超えても保持件数が容量以下に保たれることを確かめる",
    "容量以下の間は全件を保持することを確かめる",
    "同じseedと同じ追加列で保持内容が一致することを確かめる",
    "空のバッファからの抽出で例外になることを確かめる"
  ],
  "引数": [],
  "戻り値": [],
  "エラー": [
    "期待と異なれば runtime_error"
  ]
} */
void test_reservoir() {
    ReservoirBuffer<int> buffer(3, 7);
    for (int i = 0; i < 10; ++i)
        buffer.add(i);
    require(buffer.size() == 3 && buffer.seen() == 10 && buffer.capacity() == 3,
            "reservoir: 容量超過後の件数または総件数が違います");
    for (int v : buffer.items())
        require(v >= 0 && v < 10, "reservoir: 保持内容が追加された値の範囲外です");

    ReservoirBuffer<int> small(5, 1);
    small.add(4);
    small.add(8);
    small.add(9);
    require(small.size() == 3 && small.items()[0] == 4 && small.items()[2] == 9,
            "reservoir: 容量以下の間は全件を順に保持するべきです");

    ReservoirBuffer<int> first(4, 99);
    ReservoirBuffer<int> second(4, 99);
    for (int i = 0; i < 50; ++i) {
        first.add(i);
        second.add(i);
    }
    require(first.items() == second.items(), "reservoir: 同じseedで保持内容が一致するべきです");

    require(first.sample(0).empty(), "reservoir: 0件の抽出は空であるべきです");
    require(first.sample(10).size() == 10, "reservoir: 復元抽出は要求件数を返すべきです");

    ReservoirBuffer<int> empty(2, 1);
    bool thrown = false;
    try {
        empty.sample(1);
    } catch (const std::logic_error&) {
        thrown = true;
    }
    require(thrown, "reservoir: 空のバッファからの抽出で例外になるべきです");
}

/* {
  "責務": {
    "test_mlp_fits_linear_target": "重み付き学習で線形の教師を近似でき、同じseedなら結果が一致することを検証する"
  },
  "処理": [
    "2次元入力の格子を教師 0.5*x0 - 0.25*x1 + 0.1 で作る",
    "一定epochs学習し、最後の誤差が小さいことを確かめる",
    "未学習の点の予測が教師に近いことを確かめる",
    "同じseedで学習した2つのモデルの予測が一致することを確かめる"
  ],
  "引数": [],
  "戻り値": [],
  "エラー": [
    "期待と異なれば runtime_error"
  ]
} */
void test_mlp_fits_linear_target() {
    std::vector<TrainingSample> batch;
    const std::vector<double> grid{-1.0, -0.5, 0.0, 0.5, 1.0};
    for (double x0 : grid) {
        for (double x1 : grid) {
            batch.push_back(TrainingSample{{x0, x1}, {0.5 * x0 - 0.25 * x1 + 0.1}, 1.0});
        }
    }

    MlpApproximator model(2, 16, 1, 0.05, 3);
    const double loss = model.train(batch, 400);
    require(loss < 1e-3, "mlp: 学習後の加重平均誤差が大きすぎます");

    const double expected = 0.5 * 0.25 - 0.25 * (-0.5) + 0.1;
    const double predicted = model.predict(std::vector<double>{0.25, -0.5})[0];
    require(near(predicted, expected, 0.05), "mlp: 未学習の点の予測が教師から離れています");

    MlpApproximator again(2, 16, 1, 0.05, 3);
    again.train(batch, 400);
    require(again.predict(std::vector<double>{0.25, -0.5})[0] == predicted, "mlp: 同じseedで予測が一致するべきです");
}

/* {
  "責務": {
    "test_mlp_validation": "次元・重み・入力の不正を例外として扱うことを検証する"
  },
  "処理": [
    "予測の入力次元の不一致で例外になることを確かめる",
    "空の学習データで例外になることを確かめる",
    "重みの合計が0の時に例外になることを確かめる"
  ],
  "引数": [],
  "戻り値": [],
  "エラー": [
    "期待と異なれば runtime_error"
  ]
} */
void test_mlp_validation() {
    MlpApproximator model(2, 4, 1, 0.01, 1);

    bool thrown = false;
    try {
        model.predict(std::vector<double>{1.0});
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    require(thrown, "mlp: 入力次元の不一致で例外になるべきです");

    thrown = false;
    try {
        model.train(std::vector<TrainingSample>{}, 1);
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    require(thrown, "mlp: 空の学習データで例外になるべきです");

    thrown = false;
    try {
        model.train(std::vector<TrainingSample>{TrainingSample{{0.0, 1.0}, {0.0}, 0.0}}, 1);
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    require(thrown, "mlp: 重みの合計が0で例外になるべきです");
}

}

int main() {
    try {
        test_regret_matching();
        test_reservoir();
        test_mlp_fits_linear_target();
        test_mlp_validation();
    } catch (const std::exception& error) {
        std::cerr << "kadoka_deep_cfr_test failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "kadoka_deep_cfr_test passed\n";
    return 0;
}
