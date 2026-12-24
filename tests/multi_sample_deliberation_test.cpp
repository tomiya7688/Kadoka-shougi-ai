#include "kadoka/deliberation/multi_sample_deliberation.hpp"

#include <cmath>
#include <iostream>
#include <limits>
#include <map>
#include <stdexcept>
#include <string>
#include <vector>

using kadoka::deliberation::deliberate;
using kadoka::deliberation::DeliberationOptions;
using kadoka::deliberation::DeliberationResult;
using kadoka::deliberation::ReEvaluator;
using kadoka::deliberation::TrajectorySample;

using Samples = std::vector<TrajectorySample>;

/* {
  "責務": {
    "check": "条件がfalseならテストを失敗させる"
  },
  "処理": [
    "失敗理由を例外で通知する"
  ],
  "引数": {
    "condition": "検証条件",
    "message": "失敗理由"
  },
  "戻り値": [],
  "副作用": [],
  "エラー": [
    "条件がfalseなら std::runtime_error"
  ]
} */
void check(const bool condition, const char* message) {
    if (!condition)
        throw std::runtime_error(message);
}

/* {
  "責務": {
    "near": "2つの浮動小数が許容誤差内で等しいかを判定する"
  },
  "処理": [
    "差の絶対値を1e-9と比べる"
  ],
  "引数": {
    "lhs": "比較する値",
    "rhs": "比較する値"
  },
  "戻り値": {
    "equal": "許容誤差内なら true"
  },
  "副作用": [],
  "エラー": []
} */
bool near(const double lhs, const double rhs) {
    return std::abs(lhs - rhs) < 1e-9;
}

/* {
  "責務": {
    "table_reevaluator": "候補手と再評価値の対応表から ReEvaluator を作る"
  },
  "処理": [
    "対応表に無い候補手には非有限値を返す"
  ],
  "引数": {
    "table": "候補手と再評価値の対応表"
  },
  "戻り値": {
    "reevaluate": "再評価関数"
  },
  "副作用": [],
  "エラー": []
} */
ReEvaluator table_reevaluator(const std::map<std::string, double>& table) {
    return [table](const std::string& move) {
        const auto found = table.find(move);
        if (found == table.end())
            return std::numeric_limits<double>::quiet_NaN();
        return found->second;
    };
}

/* {
  "責務": {
    "expect_invalid": "不正入力が std::invalid_argument で拒否されることを検証する"
  },
  "処理": [
    "deliberate を呼び、invalid_argument が出ることを確認する"
  ],
  "引数": {
    "samples": "入力サンプル",
    "reevaluate": "再評価関数",
    "options": "基準値"
  },
  "戻り値": [],
  "副作用": [],
  "エラー": [
    "拒否されなければ std::runtime_error"
  ]
} */
void expect_invalid(const Samples& samples, const ReEvaluator& reevaluate, const DeliberationOptions& options = {}) {
    try {
        (void)deliberate(samples, reevaluate, options);
    } catch (const std::invalid_argument&) {
        return;
    }
    throw std::runtime_error("invalid input should be rejected");
}

/* {
  "責務": {
    "main": "多数決に頼らない選択、confidence の式、稀な代替、search seeds、同点の決め方、不正入力の拒否を検査する"
  },
  "処理": [
    "多数派より再評価値が高い少数派が選ばれることを確認する",
    "一致度と分散から confidence の値を確認する",
    "稀な代替と search seeds を確認する",
    "同点の決め方を確認する",
    "不正入力と再評価の欠損を拒否することを確認する"
  ],
  "引数": [],
  "戻り値": {
    "0": "成功",
    "1": "検査失敗"
  },
  "副作用": [],
  "エラー": []
} */
int main() {
    try {
        /* 多数派 A（3票）は再評価で最下位、少数派 C（1票）が最善になる。 */
        const Samples majority_loses{{"A", 10.0}, {"A", 10.0}, {"A", 10.0}, {"B", 0.0}, {"C", -5.0}};
        const DeliberationResult chosen =
            deliberate(majority_loses, table_reevaluator({{"A", -100.0}, {"B", 20.0}, {"C", 200.0}}));
        check(chosen.selected_move == "C", "majority must not decide the move");
        check(near(chosen.agreement_rate, 0.2), "agreement is the selected vote share");

        /* 全サンプルが同じ手・同じ評価値なら分散は0、一致度は1、confidence は1。 */
        const Samples same{{"A", 100.0}, {"A", 100.0}};
        const DeliberationResult unanimous = deliberate(same, table_reevaluator({{"A", 100.0}}));
        check(near(unanimous.spread_cp, 0.0), "zero spread");
        check(near(unanimous.confidence, 1.0), "unanimous confidence is 1");
        check(near(unanimous.uncertainty, 0.0), "unanimous uncertainty is 0");

        /* 同じ手の評価が0と100なら平均50、母標準偏差50、分散の信頼度は 1/(1+0.5) = 2/3。
           confidence = (1 + 2/3) / 2 = 5/6。 */
        const Samples spread_samples{{"A", 0.0}, {"A", 100.0}};
        const DeliberationResult spread = deliberate(spread_samples, table_reevaluator({{"A", 0.0}}));
        check(near(spread.spread_cp, 50.0), "population standard deviation");
        check(near(spread.spread_confidence, 2.0 / 3.0), "spread confidence");
        check(near(spread.confidence, 5.0 / 6.0), "confidence averages agreement and spread");

        /* 稀な代替: C（1票）が選ばれ、B（1票、得票率0.2は閾値0.25未満）が再評価で 10cp 差なら残る。
           A は得票率0.6で稀ではないため残らない。 */
        const Samples rare_samples{{"A", 0.0}, {"A", 0.0}, {"A", 0.0}, {"B", 0.0}, {"C", 0.0}};
        const DeliberationResult rare =
            deliberate(rare_samples, table_reevaluator({{"A", 0.0}, {"B", 190.0}, {"C", 200.0}}));
        check(rare.selected_move == "C", "highest re-evaluated move is selected");
        check(rare.rare_alternatives.size() == 1 && rare.rare_alternatives[0] == "B",
              "near low-share alternative is kept as rare");

        /* search seeds は再評価値の上位 seed_limit 件。 */
        const Samples seed_samples{{"A", 0.0}, {"B", 0.0}, {"C", 0.0}, {"D", 0.0}};
        const DeliberationResult seeds =
            deliberate(seed_samples, table_reevaluator({{"A", 1.0}, {"B", 4.0}, {"C", 3.0}, {"D", 2.0}}),
                       DeliberationOptions{.seed_limit = 2});
        check(seeds.search_seeds.size() == 2, "seed_limit caps seeds");
        check(seeds.search_seeds[0] == "B" && seeds.search_seeds[1] == "C", "seeds in order");

        /* 再評価値が同点なら得票数、それも同じなら候補手名の昇順。 */
        const Samples tie_samples{{"Z", 0.0}, {"Y", 0.0}};
        const DeliberationResult tie = deliberate(tie_samples, table_reevaluator({{"Z", 7.0}, {"Y", 7.0}}));
        check(tie.selected_move == "Y", "tie breaks by move name");

        /* 不正入力と再評価の欠損は拒否する。 */
        const Samples one{{"A", 0.0}};
        expect_invalid(Samples{}, table_reevaluator({}));
        expect_invalid(Samples{{"", 0.0}}, table_reevaluator({{"", 0.0}}));
        expect_invalid(Samples{{"A", std::numeric_limits<double>::infinity()}}, table_reevaluator({{"A", 0.0}}));
        expect_invalid(one, table_reevaluator({}));
        expect_invalid(one, ReEvaluator{});
        expect_invalid(one, table_reevaluator({{"A", 0.0}}), DeliberationOptions{.seed_limit = 0});
        expect_invalid(one, table_reevaluator({{"A", 0.0}}), DeliberationOptions{.spread_scale_cp = 0.0});
        expect_invalid(one, table_reevaluator({{"A", 0.0}}), DeliberationOptions{.rare_share_threshold = 1.5});
        /* 独立サンプルの生成は index 順に draw を1回ずつ呼び、結果を deliberate へそのまま渡せる。 */
        const Samples drawn = kadoka::deliberation::draw_independent_samples(3, [](const std::size_t index) {
            return TrajectorySample{index == 1 ? "B" : "A", static_cast<double>(index)};
        });
        check(drawn.size() == 3, "draw_independent_samples returns sample_count samples");
        check(drawn[0].move == "A" && drawn[1].move == "B" && drawn[2].move == "A", "samples keep index order");
        check(near(drawn[2].value_cp, 2.0), "sample value is kept");
        const DeliberationResult from_drawn = deliberate(drawn, table_reevaluator({{"A", 1.0}, {"B", 5.0}}));
        check(from_drawn.selected_move == "B", "drawn samples feed deliberate");

        /* 生成の不正（件数0、draw 空、候補手空、評価値の欠損）は拒否する。 */
        const auto ok_draw = [](const std::size_t) { return TrajectorySample{"A", 0.0}; };
        bool drawer_rejected = false;
        try {
            (void)kadoka::deliberation::draw_independent_samples(0, ok_draw);
        } catch (const std::invalid_argument&) {
            drawer_rejected = true;
        }
        check(drawer_rejected, "sample_count 0 is rejected");
        drawer_rejected = false;
        try {
            (void)kadoka::deliberation::draw_independent_samples(1, kadoka::deliberation::SampleDrawer{});
        } catch (const std::invalid_argument&) {
            drawer_rejected = true;
        }
        check(drawer_rejected, "empty drawer is rejected");
        drawer_rejected = false;
        try {
            (void)kadoka::deliberation::draw_independent_samples(
                1, [](const std::size_t) { return TrajectorySample{"", 0.0}; });
        } catch (const std::invalid_argument&) {
            drawer_rejected = true;
        }
        check(drawer_rejected, "empty drawn move is rejected");
        drawer_rejected = false;
        try {
            (void)kadoka::deliberation::draw_independent_samples(
                1, [](const std::size_t) { return TrajectorySample{"A", std::numeric_limits<double>::quiet_NaN()}; });
        } catch (const std::invalid_argument&) {
            drawer_rejected = true;
        }
        check(drawer_rejected, "non-finite drawn value is rejected");
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    return 0;
}
