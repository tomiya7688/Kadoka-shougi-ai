#include "kadoka/pareto_selection/usage_profile.hpp"

#include <algorithm>
#include <cmath>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using kadoka::pareto_selection::Axis;
using kadoka::pareto_selection::axis_direction;
using kadoka::pareto_selection::Direction;
using kadoka::pareto_selection::kAxisCount;
using kadoka::pareto_selection::Profile;
using kadoka::pareto_selection::profile_axes;
using kadoka::pareto_selection::profile_front;

/* {
  "責務": "require: Releaseでも回帰条件を評価し、失敗理由を報告する",
  "処理": "1: 条件が偽なら例外を送出する",
  "引数": "condition: 期待条件 / message: 失敗理由",
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "期待条件が偽なら runtime_error"
} */
void require(const bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

/* {
  "責務": "test_axis_directions: 既定の評価軸の向きが設計どおりであることを検証する",
  "処理": "1: 強さ・多様性・安定性は最大化であることを確かめる 2: 速度・メモリ・エネルギー・校正誤差は最小化であることを確かめる",
  "引数": "なし",
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "期待と異なれば runtime_error"
} */
void test_axis_directions() {
    require(axis_direction(Axis::Strength) == Direction::Maximize, "strength must be maximized");
    require(axis_direction(Axis::Diversity) == Direction::Maximize, "diversity must be maximized");
    require(axis_direction(Axis::Robustness) == Direction::Maximize, "robustness must be maximized");
    require(axis_direction(Axis::Latency) == Direction::Minimize, "latency must be minimized");
    require(axis_direction(Axis::Memory) == Direction::Minimize, "memory must be minimized");
    require(axis_direction(Axis::Energy) == Direction::Minimize, "energy must be minimized");
    require(axis_direction(Axis::Calibration) == Direction::Minimize, "calibration error must be minimized");
}

/* {
  "責務": "test_profile_axes: 用途ごとの評価軸の割り当てが既定どおりであることを検証する",
  "処理": "1: Fast・Standard・Strong・Research の軸の列を確かめる 2: Research が全軸を含むことを確かめる",
  "引数": "なし",
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "期待と異なれば runtime_error"
} */
void test_profile_axes() {
    require(profile_axes(Profile::Fast) == std::vector<Axis>{Axis::Strength, Axis::Latency, Axis::Memory, Axis::Energy},
            "Fast must use strength, latency, memory and energy");
    require(profile_axes(Profile::Standard) ==
                std::vector<Axis>{Axis::Strength, Axis::Latency, Axis::Memory, Axis::Energy, Axis::Robustness},
            "Standard must add robustness to the Fast axes");
    require(profile_axes(Profile::Strong) == std::vector<Axis>{Axis::Strength, Axis::Calibration, Axis::Robustness},
            "Strong must use strength, calibration and robustness");
    require(profile_axes(Profile::Research).size() == kAxisCount, "Research must keep all seven axes");
}

/* {
  "責務": "make_candidate: 全7軸の値を、軸の宣言順で作る",
  "処理": "1: 軸の数の値を並べたベクトルを返す",
  "引数": "strength: 強さ / latency: 応答時間 / memory: メモリ / energy: エネルギー / calibration: 校正誤差 / diversity: 多様性 / robustness: 安定性",
  "戻り値": "全7軸の値",
  "副作用": "なし",
  "エラー": "なし"
} */
std::vector<double> make_candidate(double strength, double latency, double memory, double energy, double calibration,
                                   double diversity, double robustness) {
    return {strength, latency, memory, energy, calibration, diversity, robustness};
}

/* {
  "責務": "test_fast_keeps_cheap_weak_candidate: 弱いが非常に安い候補が Fast の前線に残ることを検証する",
  "処理": "1: 強いが遅い候補、弱いが非常に安い候補、両方に劣る候補を用意する 2: Fast の前線に安い候補が残り、劣る候補が落ちることを確かめる",
  "引数": "なし",
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "期待と異なれば runtime_error"
} */
void test_fast_keeps_cheap_weak_candidate() {
    const std::vector<std::vector<double>> candidates{
        make_candidate(10.0, 100.0, 50.0, 80.0, 0.1, 0.5, 0.5), // 0: 強いが遅い
        make_candidate(2.0, 5.0, 5.0, 5.0, 0.5, 0.1, 0.1),      // 1: 弱いが非常に安い
        make_candidate(1.0, 200.0, 60.0, 90.0, 0.9, 0.1, 0.1),  // 2: 0 と 1 に両方劣る
    };
    const std::vector<std::size_t> front = profile_front(candidates, Profile::Fast);
    require(front == std::vector<std::size_t>({0, 1}),
            "Fast front must keep the strong slow and weak cheap candidates");
}

/* {
  "責務": "test_strong_ignores_cost_axes: Strong が速度・メモリ・エネルギーを見ないことを検証する",
  "処理": "1: 強さ・校正・安定性は同じで、コストだけ違う2候補を用意する 2: Strong では同じ値として両方が前線に残ることを確かめる",
  "引数": "なし",
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "期待と異なれば runtime_error"
} */
void test_strong_ignores_cost_axes() {
    const std::vector<std::vector<double>> candidates{
        make_candidate(5.0, 1.0, 1.0, 1.0, 0.2, 0.0, 0.7),
        make_candidate(5.0, 900.0, 900.0, 900.0, 0.2, 0.0, 0.7),
    };
    require(profile_front(candidates, Profile::Strong) == std::vector<std::size_t>({0, 1}),
            "Strong must not compare latency, memory or energy");
    require(profile_front(candidates, Profile::Fast) == std::vector<std::size_t>({0}),
            "Fast must prefer the cheaper of two otherwise equal candidates");
}

/* {
  "責務": "test_research_keeps_diversity: Research が多様性を含む全軸で前線を求めることを検証する",
  "処理": "1: 他の軸で劣るが多様性だけ優る候補を用意する 2: Research では両方が残り、Fast では多様性を見ないため落ちることを確かめる",
  "引数": "なし",
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "期待と異なれば runtime_error"
} */
void test_research_keeps_diversity() {
    const std::vector<std::vector<double>> candidates{
        make_candidate(5.0, 10.0, 10.0, 10.0, 0.2, 0.1, 0.5),
        make_candidate(5.0, 10.0, 10.0, 10.0, 0.2, 0.9, 0.5),
    };
    require(profile_front(candidates, Profile::Research) == std::vector<std::size_t>({1}),
            "Research must prefer the more diverse candidate when all other axes tie");
    require(profile_front(candidates, Profile::Fast) == std::vector<std::size_t>({0, 1}),
            "Fast must not compare diversity");
}

/* {
  "責務": "test_empty_and_invalid_inputs: 空の候補と軸数の不一致・非有限値の扱いを検証する",
  "処理": "1: 空の候補は空の前線を返すことを確かめる 2: 軸数の不一致と非有限値は invalid_argument で拒否することを確かめる",
  "引数": "なし",
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "期待と異なれば runtime_error"
} */
void test_empty_and_invalid_inputs() {
    require(profile_front(std::vector<std::vector<double>>{}, Profile::Standard).empty(),
            "empty candidates must give an empty front");

    bool thrown = false;
    try {
        static_cast<void>(profile_front(std::vector<std::vector<double>>{{1.0, 2.0}}, Profile::Fast));
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    require(thrown, "a candidate without one value per axis must be rejected");

    thrown = false;
    const std::vector<std::vector<double>> with_nan{
        make_candidate(1.0, 1.0, 1.0, 1.0, 0.0, 0.0, std::numeric_limits<double>::quiet_NaN()),
    };
    try {
        static_cast<void>(profile_front(with_nan, Profile::Research));
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    require(thrown, "a non-finite value on a used axis must be rejected");
}

} // namespace

int main() {
    try {
        test_axis_directions();
        test_profile_axes();
        test_fast_keeps_cheap_weak_candidate();
        test_strong_ignores_cost_axes();
        test_research_keeps_diversity();
        test_empty_and_invalid_inputs();
    } catch (const std::exception& error) {
        std::cerr << "pareto_usage_profile_test failed: " << error.what() << '\n';
        return 1;
    }
    return 0;
}
