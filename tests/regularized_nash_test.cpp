#include "kadoka/regularized_nash/regularized_nash.hpp"

#include <cmath>
#include <cstddef>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using kadoka::regularized_nash::exploitability;
using kadoka::regularized_nash::MatrixGame;
using kadoka::regularized_nash::regularized_logit_update;
using kadoka::regularized_nash::RegularizedNashConfig;
using kadoka::regularized_nash::RegularizedNashResult;
using kadoka::regularized_nash::softmax;
using kadoka::regularized_nash::solve_regularized_nash;

int failures = 0;

/* {
  "責務": {
    "require": "条件が偽なら失敗を数えて理由を表示する（Release でも評価する）"
  },
  "処理": [
    "条件が偽なら失敗件数を増やし、理由を標準エラーへ出す"
  ],
  "引数": {
    "condition": "検証する条件",
    "message": "失敗時の理由"
  },
  "戻り値": [],
  "副作用": [
    "失敗時に failures を増やし標準エラーへ出力する"
  ],
  "エラー": []
} */
void require(bool condition, const std::string& message) {
    if (!condition) {
        ++failures;
        std::cerr << "FAILED: " << message << '\n';
    }
}

/* {
  "責務": {
    "near": "2つの値が許容差以内かを判定する"
  },
  "処理": [
    "差の絶対値を許容差と比べる"
  ],
  "引数": {
    "a": "比較する値",
    "b": "比較する値",
    "tolerance": "許容差"
  },
  "戻り値": {
    "near": "許容差以内なら true"
  },
  "副作用": [],
  "エラー": []
} */
bool near(double a, double b, double tolerance) {
    return std::fabs(a - b) <= tolerance;
}

/* {
  "責務": {
    "expect_throw": "関数が std::invalid_argument を投げることを確認する"
  },
  "処理": [
    "関数を呼び、invalid_argument が出れば成功、出なければ失敗を数える"
  ],
  "引数": {
    "label": "確認項目の名前",
    "body": "例外を期待する処理"
  },
  "戻り値": [],
  "副作用": [
    "失敗時に failures を増やす"
  ],
  "エラー": []
} */
template <typename Body> void expect_invalid(const std::string& label, Body body) {
    try {
        body();
    } catch (const std::invalid_argument&) {
        return;
    } catch (...) {
        require(false, label + ": 想定外の例外");
        return;
    }
    require(false, label + ": invalid_argument が投げられていない");
}

/* {
  "責務": {
    "test_update_keeps_fixed_point": "参照方策と現在方策が一致し価値が一様なら、更新で方策が変わらないことを確認する"
  },
  "処理": [
    "一様な価値と同じロジットで更新し、softmax が変わらないことを確認する"
  ],
  "引数": [],
  "戻り値": [],
  "副作用": [],
  "エラー": []
} */
void test_update_keeps_fixed_point() {
    const std::vector<double> logits = {0.3, -0.2, 0.1};
    const std::vector<double> values = {0.5, 0.5, 0.5};
    const auto next = regularized_logit_update(logits, logits, values, 0.1, 0.2);
    const auto before = softmax(logits);
    const auto after = softmax(next);
    for (std::size_t i = 0; i < before.size(); ++i) {
        require(near(before[i], after[i], 1e-12), "一様な価値では方策が変わらない");
    }
}

/* {
  "責務": {
    "test_update_moves_toward_better_action": "価値が高い手の確率が更新で増えることを確認する"
  },
  "処理": [
    "一様な方策から価値の高い手を持つ更新をし、その手の確率が増えることを確認する"
  ],
  "引数": [],
  "戻り値": [],
  "副作用": [],
  "エラー": []
} */
void test_update_moves_toward_better_action() {
    const std::vector<double> logits = {0.0, 0.0};
    const std::vector<double> reference = {0.0, 0.0};
    const std::vector<double> values = {1.0, 0.0};
    const auto next = regularized_logit_update(logits, reference, values, 0.1, 0.1);
    const auto policy = softmax(next);
    require(policy[0] > 0.5, "価値の高い手の確率が増える");
}

/* {
  "責務": {
    "test_exploitability_values": "搾取可能性の既知の値（純粋な悪手・ナッシュ）を確認する"
  },
  "処理": [
    "RPS で row が岩に固定し col が一様なら搾取可能性が1になることを確認する",
    "RPS の一様同士は搾取可能性0になることを確認する"
  ],
  "引数": [],
  "戻り値": [],
  "副作用": [],
  "エラー": []
} */
void test_exploitability_values() {
    const MatrixGame rps(3, 3, {0, -1, 1, 1, 0, -1, -1, 1, 0});
    const std::vector<double> uniform = {1.0 / 3, 1.0 / 3, 1.0 / 3};
    const std::vector<double> pure_rock = {1.0, 0.0, 0.0};
    require(near(exploitability(rps, uniform, uniform), 0.0, 1e-12), "RPS の一様同士はナッシュで搾取可能性0");
    require(near(exploitability(rps, pure_rock, uniform), 1.0, 1e-12), "RPS で岩に固定した row の搾取可能性は1");
}

/* {
  "責務": {
    "test_rock_paper_scissors": "RPS の一様方策が収束判定で即時に収束することを確認する"
  },
  "処理": [
    "既定設定で解き、収束・一様方策・平均方策の搾取可能性0を確認する"
  ],
  "引数": [],
  "戻り値": [],
  "副作用": [],
  "エラー": []
} */
void test_rock_paper_scissors() {
    const MatrixGame rps(3, 3, {0, -1, 1, 1, 0, -1, -1, 1, 0});
    const auto result = solve_regularized_nash(rps, RegularizedNashConfig{});
    require(result.converged, "RPS は収束する");
    for (double p : result.row_policy) {
        require(near(p, 1.0 / 3, 1e-6), "RPS の row 方策は一様");
    }
    require(near(result.average_exploitability, 0.0, 1e-9), "RPS の平均方策も搾取されない");
}

/* {
  "責務": {
    "test_asymmetric_2x2_equilibrium": "非対称な2x2ゲームの既知のナッシュ（row=(0.25,0.75), col=(0.5,0.5)）に収束することを確認する"
  },
  "処理": [
    "一様から出発して解き、既知のナッシュ方策に近いことを確認する",
    "最終方策の搾取可能性が許容以下であることを確認する"
  ],
  "引数": [],
  "戻り値": [],
  "副作用": [],
  "エラー": []
} */
void test_asymmetric_2x2_equilibrium() {
    const MatrixGame game(2, 2, {3, 0, 1, 2});
    const auto result = solve_regularized_nash(game, RegularizedNashConfig{});
    require(result.converged, "2x2 非対称ゲームは収束する");
    require(near(result.row_policy[0], 0.25, 1e-3), "row のナッシュ確率 0.25 に近い");
    require(near(result.col_policy[0], 0.5, 1e-3), "col のナッシュ確率 0.5 に近い");
}

/* {
  "責務": {
    "test_general_3x3_convergence": "非自明な一般ゲームで、最終方策が収束し搾取可能性が初期値より小さくなることを確認する"
  },
  "処理": [
    "初期の一様方策の搾取可能性を求める",
    "既定設定で解き、最終方策の収束と搾取可能性の減少を確認する",
    "平均方策の搾取可能性も初期値より小さいことを確認する"
  ],
  "引数": [],
  "戻り値": [],
  "副作用": [],
  "エラー": []
} */
void test_general_3x3_convergence() {
    const MatrixGame game(3, 3, {1, -1, 0.5, -0.5, 1, -1, 0.2, 0.3, 0.1});
    const std::vector<double> uniform = {1.0 / 3, 1.0 / 3, 1.0 / 3};
    const double initial = exploitability(game, uniform, uniform);
    const auto result = solve_regularized_nash(game, RegularizedNashConfig{});
    require(result.converged, "一般 3x3 ゲームは既定設定で収束する");
    require(result.exploitability <= 1e-4, "最終方策の搾取可能性が許容以下");
    require(result.exploitability < initial, "最終方策は初期より搾取されにくい");
    require(result.average_exploitability < initial, "平均方策は初期より搾取されにくい");
    require(result.iterations > 0, "1回以上の更新が行われる");
}

/* {
  "責務": {
    "test_determinism_and_iteration_limit": "同じ入力で結果が一致し、反復上限で止まると converged が false になることを確認する"
  },
  "処理": [
    "同じ設定で2回解いて結果の一致を確認する",
    "反復上限1で解き、未収束と反復回数1を確認する"
  ],
  "引数": [],
  "戻り値": [],
  "副作用": [],
  "エラー": []
} */
void test_determinism_and_iteration_limit() {
    const MatrixGame game(3, 3, {1, -1, 0.5, -0.5, 1, -1, 0.2, 0.3, 0.1});
    const auto first = solve_regularized_nash(game, RegularizedNashConfig{});
    const auto second = solve_regularized_nash(game, RegularizedNashConfig{});
    require(first.row_policy == second.row_policy, "同じ入力で結果が一致する");
    require(first.iterations == second.iterations, "反復回数が一致する");

    RegularizedNashConfig limited;
    limited.max_iterations = 1;
    const auto capped = solve_regularized_nash(game, limited);
    require(!capped.converged, "反復上限では未収束になる");
    require(capped.iterations == 1, "反復上限の回数で止まる");
}

/* {
  "責務": {
    "test_invalid_inputs": "不正な行列・設定・方策が invalid_argument で拒否されることを確認する"
  },
  "処理": [
    "行列の要素数不一致、非有限な利得、α・η の積1以上、反復上限0、方策の長さ不一致を確認する"
  ],
  "引数": [],
  "戻り値": [],
  "副作用": [],
  "エラー": []
} */
void test_invalid_inputs() {
    expect_invalid("要素数不一致", [] { MatrixGame(2, 2, {1, 2, 3}); });
    expect_invalid("非有限な利得", [] { MatrixGame(1, 1, {std::nan("")}); });
    expect_invalid("空の行列", [] { MatrixGame(0, 1, {}); });

    const MatrixGame game(2, 2, {1, 0, 0, 1});
    RegularizedNashConfig big_product;
    big_product.step_size = 2.0;
    big_product.regularization = 0.6;
    expect_invalid("αη>=1", [&] { solve_regularized_nash(game, big_product); });

    RegularizedNashConfig no_iterations;
    no_iterations.max_iterations = 0;
    expect_invalid("反復上限0", [&] { solve_regularized_nash(game, no_iterations); });

    const std::vector<double> wrong_length = {1.0};
    expect_invalid("方策の長さ不一致", [&] { game.row_action_values(wrong_length); });
    expect_invalid("ロジットと参照の長さ不一致", [&] {
        const std::vector<double> two = {0.0, 0.0};
        const std::vector<double> one = {0.0};
        regularized_logit_update(two, one, two, 0.1, 0.1);
    });
}

} // namespace

int main() {
    test_update_keeps_fixed_point();
    test_update_moves_toward_better_action();
    test_exploitability_values();
    test_rock_paper_scissors();
    test_asymmetric_2x2_equilibrium();
    test_general_3x3_convergence();
    test_determinism_and_iteration_limit();
    test_invalid_inputs();
    if (failures != 0) {
        std::cerr << failures << " 件の検証に失敗しました\n";
        return 1;
    }
    std::cout << "regularized_nash_test: OK\n";
    return 0;
}
