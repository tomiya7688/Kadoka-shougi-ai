#include "kadoka/formula_search/screening.hpp"

#include <cstddef>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using kadoka::formula_search::EvaluationStage;
using kadoka::formula_search::is_promotion_evidence;
using kadoka::formula_search::plan_successive_halving;
using kadoka::formula_search::ScreeningRound;
using kadoka::formula_search::ScreeningScore;
using kadoka::formula_search::select_survivors;
using kadoka::formula_search::SuccessiveHalvingConfig;

/* {
  "責務": "回帰条件を Release でも評価し、失敗時に理由を報告する",
  "処理": ["条件が偽なら例外を送出する"],
  "引数": {"condition": "期待条件", "message": "失敗理由"},
  "戻り値": {},
  "副作用": {},
  "エラー": {"runtime_error": "期待条件が偽のとき"}
} */
void require(const bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

/* {
  "責務": "段階計画が期待どおりの候補数と予算になることを確かめる",
  "処理": ["8候補・keep 1・eta 2・基準予算 100 の計画を手計算の列と比べる"],
  "引数": {},
  "戻り値": {},
  "副作用": {},
  "エラー": {"runtime_error": "計画が一致しないとき"}
} */
void test_plan_halving_schedule() {
    const auto rounds = plan_successive_halving({8, 1, 2, 100});
    const std::vector<ScreeningRound> expected{{8, 100}, {4, 200}, {2, 400}, {1, 800}};
    require(rounds.size() == expected.size(), "段階数が手計算と一致しません");
    for (std::size_t i = 0; i < expected.size(); ++i) {
        require(rounds[i].candidates == expected[i].candidates, "候補数が手計算と一致しません");
        require(rounds[i].budget_nodes == expected[i].budget_nodes, "予算が手計算と一致しません");
    }
}

/* {
  "責務": "keep で下限を設けた縮小と、候補数が keep 以下の場合の1段階計画を確かめる",
  "処理": ["10候補・keep 3・eta 3 は 10→3 の2段階、4候補・keep 4 は1段階になることを見る"],
  "引数": {},
  "戻り値": {},
  "副作用": {},
  "エラー": {"runtime_error": "計画が期待と一致しないとき"}
} */
void test_plan_keep_floor() {
    const auto floored = plan_successive_halving({10, 3, 3, 1});
    require(floored.size() == 2, "keep で下限を保つ計画の段階数が不正です");
    require(floored[1].candidates == 3 && floored[1].budget_nodes == 3, "2段階目の候補数・予算が不正です");

    const auto single = plan_successive_halving({4, 4, 2, 50});
    require(single.size() == 1 && single[0].candidates == 4 && single[0].budget_nodes == 50,
            "候補数と keep が等しい場合は1段階であるべきです");
}

/* {
  "責務": "successive halving の不正な入力を拒否することを確かめる",
  "処理": ["候補数0、keep 0、keep 超過、eta 1、基準予算0、予算オーバーフローを順に投げる"],
  "引数": {},
  "戻り値": {},
  "副作用": {},
  "エラー": {"runtime_error": "不正入力が拒否されないとき"}
} */
void test_plan_rejects_invalid() {
    const auto rejects = [](const SuccessiveHalvingConfig& config) {
        try {
            (void)plan_successive_halving(config);
        } catch (const std::invalid_argument&) {
            return true;
        }
        return false;
    };
    require(rejects({0, 0, 2, 1}), "候補数0を拒否していません");
    require(rejects({4, 0, 2, 1}), "keep 0 を拒否していません");
    require(rejects({4, 5, 2, 1}), "keep が候補数を超えるのを拒否していません");
    require(rejects({4, 1, 1, 1}), "eta 1 を拒否していません");
    require(rejects({4, 1, 2, 0}), "基準予算0を拒否していません");
    // 予算が size_t の上限を超える段階を含むため、オーバーフローとして拒否する。
    require(rejects({1000, 1, 2, std::numeric_limits<std::size_t>::max() / 2 + 1}),
            "予算のオーバーフローを拒否していません");
}

/* {
  "責務": "同点を式IDの昇順で決め、入力順に依存しない選抜を確かめる",
  "処理": ["同点の b と c は b が先に残り、keep を超える候補は落ちることを見る"],
  "引数": {},
  "戻り値": {},
  "副作用": {},
  "エラー": {"runtime_error": "選抜結果が期待と一致しないとき"}
} */
void test_select_ties_and_order() {
    const std::vector<ScreeningScore> scores{{"c", 0.7}, {"a", 0.5}, {"d", 0.1}, {"b", 0.7}};
    const auto survivors = select_survivors(scores, 2);
    require(survivors.size() == 2 && survivors[0] == "b" && survivors[1] == "c",
            "同点の選抜順が式IDの昇順になっていません");

    std::vector<ScreeningScore> reversed(scores.rbegin(), scores.rend());
    require(select_survivors(reversed, 2) == survivors, "入力順で選抜結果が変わりました");
}

/* {
  "責務": "選抜の不正入力（keep 範囲外、非有限スコア、空または重複ID）を拒否することを確かめる",
  "処理": ["keep 0、keep 超過、NaN、空ID、重複IDを順に投げる"],
  "引数": {},
  "戻り値": {},
  "副作用": {},
  "エラー": {"runtime_error": "不正入力が拒否されないとき"}
} */
void test_select_rejects_invalid() {
    const auto rejects = [](const std::vector<ScreeningScore>& scores, const std::size_t keep) {
        try {
            (void)select_survivors(scores, keep);
        } catch (const std::invalid_argument&) {
            return true;
        }
        return false;
    };
    const std::vector<ScreeningScore> base{{"a", 0.2}, {"b", 0.3}};
    require(rejects(base, 0), "keep 0 を拒否していません");
    require(rejects(base, 3), "keep の超過を拒否していません");
    require(rejects({{"a", std::numeric_limits<double>::quiet_NaN()}}, 1), "NaN を拒否していません");
    require(rejects({{"", 0.1}}, 1), "空の式IDを拒否していません");
    require(rejects({{"a", 0.1}, {"a", 0.2}}, 1), "重複した式IDを拒否していません");
}

/* {
  "責務": "固定局面の段階（0・1）は昇格の根拠にならず、paired対局の段階以上だけが根拠になることを確かめる",
  "処理": ["段階0〜3を順に判定し、0と1は偽、2と3は真になることを見る"],
  "引数": {},
  "戻り値": {},
  "副作用": {},
  "エラー": {"runtime_error": "判定が期待と異なるとき"}
} */
void test_promotion_evidence_stage() {
    require(!is_promotion_evidence(EvaluationStage::kStaticCheck), "段階0を昇格の根拠にしています");
    require(!is_promotion_evidence(EvaluationStage::kFixedPositionScreen), "段階1を昇格の根拠にしています");
    require(is_promotion_evidence(EvaluationStage::kPairedLeague), "段階2を昇格の根拠にしていません");
    require(is_promotion_evidence(EvaluationStage::kIndependentVerification), "段階3を昇格の根拠にしていません");
}

} // namespace

int main() {
    try {
        test_plan_halving_schedule();
        test_plan_keep_floor();
        test_plan_rejects_invalid();
        test_select_ties_and_order();
        test_select_rejects_invalid();
        test_promotion_evidence_stage();
    } catch (const std::exception& error) {
        std::cerr << "screening test failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "screening tests passed\n";
    return 0;
}
