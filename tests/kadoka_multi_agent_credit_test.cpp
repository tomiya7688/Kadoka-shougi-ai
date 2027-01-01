#include "kadoka/credit/multi_agent_credit.hpp"

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdlib>
#include <iostream>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using kadoka::credit::CreditMethod;
using kadoka::credit::FinalPoints;
using kadoka::credit::GameCreditResult;
using kadoka::credit::PlayerCredits;
using kadoka::credit::PlayerDecisionValues;

/* {
  "責務": "条件が偽なら失敗を表示して終了する",
  "処理": ["条件が偽なら失敗理由を標準エラーへ出し、終了コード 1 で終える"],
  "引数": {"condition": "期待する条件", "message": "失敗理由"},
  "戻り値": "なし",
  "副作用": "条件が偽なら標準エラーへ出力して終了する",
  "エラー": "なし",
  "補足": ["Release ビルドでも検査が無効にならないよう assert を使わない"]
} */
void require(bool condition, const std::string& message) {
    if (!condition) {
        std::cerr << "失敗: " << message << '\n';
        std::exit(1);
    }
}

/* {
  "責務": "2つの小数が許容誤差以内で等しいことを確かめる",
  "処理": ["差の絶対値が 1e-9 以下か確かめる"],
  "引数": {"actual": "実際の値", "expected": "期待値", "message": "失敗理由"},
  "戻り値": "なし",
  "副作用": "失敗時は終了する",
  "エラー": "なし",
  "補足": ["許容誤差は kSumTolerance と同じ 1e-9"]
} */
void require_near(double actual, double expected, const std::string& message) {
    require(std::fabs(actual - expected) <= 1e-9, message);
}

/* {
  "責務": "順位が同点を含めて競技順位になることを確かめる",
  "処理": ["30000, 25000, 25000, 20000 の順位を {1, 2, 2, 4} と比べる"],
  "引数": {},
  "戻り値": "なし",
  "副作用": "失敗時は終了する",
  "エラー": "なし",
  "補足": ["同点の次の順位は飛ぶ"]
} */
void test_ranks_with_tie() {
    const auto ranks = kadoka::credit::ranks_from_points(FinalPoints{30000, 25000, 25000, 20000});
    require(ranks == (std::array<int, 4>{1, 2, 2, 4}), "同点を含む順位が競技順位になりません");
}

/* {
  "責務": "順位の差の寄与が手計算の値と合計 0 になることを確かめる",
  "処理": ["順位 {1, 2, 2, 4} の寄与 {1.25, 0.25, 0.25, -1.75} と比べる", "合計が 0 か確かめる"],
  "引数": {},
  "戻り値": "なし",
  "副作用": "失敗時は終了する",
  "エラー": "なし",
  "補足": ["(人数 - 順位) は {3, 2, 2, 0}、平均は 1.75"]
} */
void test_rank_difference_credit() {
    const auto credits = kadoka::credit::rank_difference_credit(FinalPoints{30000, 25000, 25000, 20000});
    require_near(credits[0], 1.25, "席0の順位寄与が違います");
    require_near(credits[1], 0.25, "席1の順位寄与が違います");
    require_near(credits[2], 0.25, "席2の順位寄与が違います");
    require_near(credits[3], -1.75, "席3の順位寄与が違います");
    require_near(credits[0] + credits[1] + credits[2] + credits[3], 0.0, "順位寄与の和が 0 になりません");
}

/* {
  "責務": "点数の差の寄与が平均からの差になることを確かめる",
  "処理": ["点数 {40000, 10000, 30000, 20000} の寄与 {15000, -15000, 5000, -5000} と比べる"],
  "引数": {},
  "戻り値": "なし",
  "副作用": "失敗時は終了する",
  "エラー": "なし",
  "補足": ["平均は 25000"]
} */
void test_score_difference_credit() {
    const auto credits = kadoka::credit::score_difference_credit(FinalPoints{40000, 10000, 30000, 20000});
    require_near(credits[0], 15000.0, "席0の点数寄与が違います");
    require_near(credits[1], -15000.0, "席1の点数寄与が違います");
    require_near(credits[2], 5000.0, "席2の点数寄与が違います");
    require_near(credits[3], -5000.0, "席3の点数寄与が違います");
}

/* {
  "責務": "重みの正規化が非負・合計 1 になり、不正入力を拒否することを確かめる",
  "処理": ["{2, 2, 4} が {0.25, 0.25, 0.5} になることを確かめる", "全部 0 が一様になることを確かめる", "空・負・NaN を拒否することを確かめる"],
  "引数": {},
  "戻り値": "なし",
  "副作用": "失敗時は終了する",
  "エラー": "不正入力は std::invalid_argument を期待する",
  "補足": ["全部 0 の既定は一様（Issue #278 で未定のため）"]
} */
void test_normalize_weights() {
    const std::array<double, 3> raw{2.0, 2.0, 4.0};
    const auto weights = kadoka::credit::normalize_weights(raw);
    require_near(weights[0], 0.25, "正規化の値が違います");
    require_near(weights[1], 0.25, "正規化の値が違います");
    require_near(weights[2], 0.5, "正規化の値が違います");

    const std::array<double, 3> zeros{0.0, 0.0, 0.0};
    const auto uniform = kadoka::credit::normalize_weights(zeros);
    for (const double w : uniform) {
        require_near(w, 1.0 / 3.0, "全部 0 の一様な重みが違います");
    }

    bool empty_rejected = false;
    try {
        (void)kadoka::credit::normalize_weights(std::span<const double>{});
    } catch (const std::invalid_argument&) {
        empty_rejected = true;
    }
    require(empty_rejected, "空の重みを拒否していません");

    const std::array<double, 2> negative{1.0, -0.5};
    bool negative_rejected = false;
    try {
        (void)kadoka::credit::normalize_weights(negative);
    } catch (const std::invalid_argument&) {
        negative_rejected = true;
    }
    require(negative_rejected, "負の重みを拒否していません");

    const std::array<double, 1> nan_value{std::nan("")};
    bool nan_rejected = false;
    try {
        (void)kadoka::credit::normalize_weights(nan_value);
    } catch (const std::invalid_argument&) {
        nan_rejected = true;
    }
    require(nan_rejected, "NaN の重みを拒否していません");
}

/* {
  "責務": "寄与が局所判断へ配分され、席ごとと全体の和が一致することを確かめる",
  "処理": ["席ごとに生の重みを与えて配分する", "席0の配分が {0.625, 0.625} になることを確かめる", "和の検査が通ることを確かめる"],
  "引数": {},
  "戻り値": "なし",
  "副作用": "失敗時は終了する",
  "エラー": "なし",
  "補足": ["寄与 1.25 を重み {1, 1} で割ると 0.625 ずつ"]
} */
void test_allocate_credit() {
    const PlayerCredits credits{1.25, 0.25, 0.25, -1.75};
    const PlayerDecisionValues raw{std::vector<double>{1.0, 1.0}, std::vector<double>{3.0},
                                   std::vector<double>{1.0, 1.0, 2.0}, std::vector<double>{0.0, 1.0}};
    const auto allocation = kadoka::credit::allocate_credit(credits, raw);
    require(allocation[0].size() == 2, "席0の配分の件数が違います");
    require_near(allocation[0][0], 0.625, "席0の配分が違います");
    require_near(allocation[0][1], 0.625, "席0の配分が違います");
    require_near(allocation[1][0], 0.25, "席1の配分が違います");
    require_near(allocation[3][0], 0.0, "席3の 0 の重みが配分されていません");
    require_near(allocation[3][1], -1.75, "席3の配分が違います");
    kadoka::credit::check_allocation_sum(credits, allocation);
}

/* {
  "責務": "配分の和が寄与と一致しない場合に検査が失敗することを確かめる",
  "処理": ["配分の 1 件を書き換えて check_allocation_sum を呼び、例外を期待する"],
  "引数": {},
  "戻り値": "なし",
  "副作用": "失敗時は終了する",
  "エラー": "なし",
  "補足": ["誤差 1e-9 を超える差を入れる"]
} */
void test_check_allocation_sum_detects_mismatch() {
    const PlayerCredits credits{1.0, 0.0, 0.0, -1.0};
    PlayerDecisionValues allocation{std::vector<double>{1.0}, std::vector<double>{0.0}, std::vector<double>{0.0},
                                    std::vector<double>{-1.0}};
    kadoka::credit::check_allocation_sum(credits, allocation);
    allocation[2][0] = 0.001;
    bool rejected = false;
    try {
        kadoka::credit::check_allocation_sum(credits, allocation);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "配分の和の不一致を検出していません");
}

/* {
  "責務": "1局の計算が両方式で寄与の和 0 と配分の和の一致を満たすことを確かめる",
  "処理": ["順位方式と点数方式で同じ重みを使い、各席の配分の和が寄与と一致するか確かめる"],
  "引数": {},
  "戻り値": "なし",
  "副作用": "失敗時は終了する",
  "エラー": "なし",
  "補足": ["点数方式の席0の寄与は 15000"]
} */
void test_credit_game_both_methods() {
    const FinalPoints points{40000, 10000, 30000, 20000};
    const PlayerDecisionValues raw{std::vector<double>{1.0, 3.0}, std::vector<double>{1.0},
                                   std::vector<double>{2.0, 2.0}, std::vector<double>{1.0, 0.0, 0.0}};
    for (const auto method : {CreditMethod::rank_difference, CreditMethod::score_difference}) {
        const GameCreditResult result = kadoka::credit::credit_game(points, raw, method);
        double total = 0.0;
        for (std::size_t seat = 0; seat < 4; ++seat) {
            double seat_sum = 0.0;
            for (const double value : result.allocation[seat]) {
                seat_sum += value;
            }
            require_near(seat_sum, result.credits[seat], "席ごとの配分の和が寄与と一致しません");
            total += seat_sum;
        }
        require_near(total, 0.0, "配分の全体の和が 0 になりません");
    }
    const GameCreditResult score = kadoka::credit::credit_game(points, raw, CreditMethod::score_difference);
    require_near(score.credits[0], 15000.0, "点数方式の寄与が違います");
}

} // namespace

int main() {
    test_ranks_with_tie();
    test_rank_difference_credit();
    test_score_difference_credit();
    test_normalize_weights();
    test_allocate_credit();
    test_check_allocation_sum_detects_mismatch();
    test_credit_game_both_methods();
    std::cout << "multi_agent_credit_test: OK\n";
    return 0;
}
