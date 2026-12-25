#include "kadoka/tsumeru_yatsu/proof_status.hpp"

#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using kadoka::tsumeru_yatsu::combine_and;
using kadoka::tsumeru_yatsu::combine_or;
using kadoka::tsumeru_yatsu::disproven_unbounded_result;
using kadoka::tsumeru_yatsu::disproven_within_depth_result;
using kadoka::tsumeru_yatsu::is_decided;
using kadoka::tsumeru_yatsu::make_proof_result;
using kadoka::tsumeru_yatsu::ProofResult;
using kadoka::tsumeru_yatsu::ProofStatus;
using kadoka::tsumeru_yatsu::proven_result;
using kadoka::tsumeru_yatsu::to_string;
using kadoka::tsumeru_yatsu::unknown_result;
using kadoka::tsumeru_yatsu::UnknownReason;

/* {
  "責務": "require: Releaseでも回帰条件を評価し、失敗理由を報告する",
  "処理": ["1: 条件が偽なら例外を送出する"],
  "引数": {"condition": "期待条件", "message": "失敗理由"},
  "戻り値": [],
  "副作用": [],
  "エラー": {"runtime_error": "期待条件が偽のとき"}
} */
void require(const bool condition, const std::string& message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

/* {
  "責務": "expect_status: 結果の状態と理由が期待値と一致することを確かめる",
  "処理": ["1: 状態を比べる", "2: 理由を比べる"],
  "引数": {"actual": "検査する結果", "status": "期待する状態", "reason": "期待する理由", "message": "失敗理由"},
  "戻り値": [],
  "副作用": [],
  "エラー": {"runtime_error": "状態または理由が一致しないとき"}
} */
void expect_status(const ProofResult& actual, const ProofStatus status, const UnknownReason reason,
                   const std::string& message) {
    require(actual.status == status, message + " (状態)");
    require(actual.reason == reason, message + " (理由)");
}

/* {
  "責務": "test_make_rejects_invalid_pairs: 未決定と理由の不正な組み合わせを拒否し、正しい組は受け付けることを確かめる",
  "処理": ["1: Unknownで理由Noneを拒否する", "2: 決定済みで理由ありを拒否する", "3: 正しい組を受け付ける"],
  "引数": [],
  "戻り値": [],
  "副作用": [],
  "エラー": {"runtime_error": "検査結果が期待と異なるとき"}
} */
void test_make_rejects_invalid_pairs() {
    bool threw = false;
    try {
        (void)make_proof_result(ProofStatus::Unknown, UnknownReason::None);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    require(threw, "Unknownで理由Noneが拒否されていません");

    threw = false;
    try {
        (void)make_proof_result(ProofStatus::Proven, UnknownReason::Cycle);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    require(threw, "決定済みで理由ありが拒否されていません");

    expect_status(make_proof_result(ProofStatus::Unknown, UnknownReason::BudgetExhausted), ProofStatus::Unknown,
                  UnknownReason::BudgetExhausted, "正しいUnknownの組");
    expect_status(make_proof_result(ProofStatus::DisprovenWithinDepth, UnknownReason::None),
                  ProofStatus::DisprovenWithinDepth, UnknownReason::None, "正しい決定済みの組");
}

/* {
  "責務": "test_is_decided_and_names: 決定済みの判定と表示名が状態ごとに一致することを確かめる",
  "処理": ["1: Unknownだけ未決定になることを見る", "2: 表示名を比べる"],
  "引数": [],
  "戻り値": [],
  "副作用": [],
  "エラー": {"runtime_error": "判定または表示名が期待と異なるとき"}
} */
void test_is_decided_and_names() {
    require(is_decided(proven_result()), "Provenが決定済みになっていません");
    require(is_decided(disproven_unbounded_result()), "無制限不詰が決定済みになっていません");
    require(is_decided(disproven_within_depth_result()), "深さ制限内不詰が決定済みになっていません");
    require(!is_decided(unknown_result(UnknownReason::Cycle)), "Unknownが未決定になっていません");

    require(to_string(ProofStatus::DisprovenUnbounded) == "disproven_unbounded", "無制限不詰の表示名が違います");
    require(to_string(ProofStatus::DisprovenWithinDepth) == "disproven_within_depth",
            "深さ制限内不詰の表示名が違います");
    require(to_string(UnknownReason::BudgetExhausted) == "budget_exhausted", "予算切れの表示名が違います");
    require(to_string(UnknownReason::Unexplored) == "unexplored", "未展開の表示名が違います");
}

/* {
  "責務": "test_or_rules: OR節点の証明済み優先・未決定の伝播・不詰の区別を確かめる",
  "処理": ["1: 空の子はUnexploredのUnknownになることを見る", "2: 証明済みが1つでもあれば証明済みになることを見る", "3: 未決定は並び順で最初の理由を使うことを見る", "4: 全子不詰のときだけ不詰になり、無制限か深さ制限内かを区別することを見る"],
  "引数": [],
  "戻り値": [],
  "副作用": [],
  "エラー": {"runtime_error": "合成結果が期待と異なるとき"}
} */
void test_or_rules() {
    const std::vector<ProofResult> none;
    expect_status(combine_or(none), ProofStatus::Unknown, UnknownReason::Unexplored, "OR空の子");

    const std::vector<ProofResult> with_proof{unknown_result(UnknownReason::BudgetExhausted), proven_result()};
    expect_status(combine_or(with_proof), ProofStatus::Proven, UnknownReason::None, "OR証明済み優先");

    const std::vector<ProofResult> unknowns{unknown_result(UnknownReason::BudgetExhausted),
                                            unknown_result(UnknownReason::Cycle)};
    expect_status(combine_or(unknowns), ProofStatus::Unknown, UnknownReason::BudgetExhausted, "OR未決定は最初の理由");

    const std::vector<ProofResult> disproven_mixed{disproven_unbounded_result(), disproven_within_depth_result()};
    expect_status(combine_or(disproven_mixed), ProofStatus::DisprovenWithinDepth, UnknownReason::None,
                  "OR深さ制限内が混ざると深さ制限内");

    const std::vector<ProofResult> disproven_all{disproven_unbounded_result(), disproven_unbounded_result()};
    expect_status(combine_or(disproven_all), ProofStatus::DisprovenUnbounded, UnknownReason::None, "OR全子無制限不詰");

    const std::vector<ProofResult> disproven_and_unknown{disproven_unbounded_result(),
                                                         unknown_result(UnknownReason::Cycle)};
    expect_status(combine_or(disproven_and_unknown), ProofStatus::Unknown, UnknownReason::Cycle,
                  "OR不詰と未決定が混ざると未決定");
}

/* {
  "責務": "test_and_rules: AND節点の不詰優先・未決定の伝播・証明済みの条件を確かめる",
  "処理": ["1: 空の応手は詰みになることを見る", "2: 全応手証明済みのときだけ詰みになることを見る", "3: 未決定があれば未決定になることを見る", "4: 不詰は未決定より優先し、無制限の不詰を保つことを見る"],
  "引数": [],
  "戻り値": [],
  "副作用": [],
  "エラー": {"runtime_error": "合成結果が期待と異なるとき"}
} */
void test_and_rules() {
    const std::vector<ProofResult> none;
    expect_status(combine_and(none), ProofStatus::Proven, UnknownReason::None, "AND空の応手は詰み");

    const std::vector<ProofResult> all_proven{proven_result(), proven_result()};
    expect_status(combine_and(all_proven), ProofStatus::Proven, UnknownReason::None, "AND全証明済み");

    const std::vector<ProofResult> with_unknown{proven_result(), unknown_result(UnknownReason::BudgetExhausted)};
    expect_status(combine_and(with_unknown), ProofStatus::Unknown, UnknownReason::BudgetExhausted, "AND未決定が残る");

    const std::vector<ProofResult> refuted_over_unknown{unknown_result(UnknownReason::Cycle),
                                                        disproven_within_depth_result()};
    expect_status(combine_and(refuted_over_unknown), ProofStatus::DisprovenWithinDepth, UnknownReason::None,
                  "AND不詰は未決定より優先");

    const std::vector<ProofResult> refuted_both{disproven_within_depth_result(), disproven_unbounded_result()};
    expect_status(combine_and(refuted_both), ProofStatus::DisprovenUnbounded, UnknownReason::None,
                  "AND無制限の不詰を保つ");

    const std::vector<ProofResult> refuted_within{proven_result(), disproven_within_depth_result()};
    expect_status(combine_and(refuted_within), ProofStatus::DisprovenWithinDepth, UnknownReason::None,
                  "AND深さ制限内の不詰");
}

/* {
  "責務": "test_rejects_invalid_children: 合成関数が不正な子の組を結果より先に拒否することを確かめる",
  "処理": ["1: 不正な子を含むORを拒否する", "2: 不正な子を含むANDを拒否する"],
  "引数": [],
  "戻り値": [],
  "副作用": [],
  "エラー": {"runtime_error": "不正な子が受け付けられたとき"}
} */
void test_rejects_invalid_children() {
    /* 証明済みの後ろに不正な子があっても拒否する */
    const std::vector<ProofResult> bad_or{proven_result(), ProofResult{ProofStatus::Unknown, UnknownReason::None}};
    bool threw = false;
    try {
        (void)combine_or(bad_or);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    require(threw, "OR: 不正な子が拒否されていません");

    const std::vector<ProofResult> bad_and{disproven_within_depth_result(),
                                           ProofResult{ProofStatus::Proven, UnknownReason::Cycle}};
    threw = false;
    try {
        (void)combine_and(bad_and);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    require(threw, "AND: 不正な子が拒否されていません");
}

/* {
  "責務": "test_order_does_not_change_status: 子の並び順を変えても証明状態が変わらないことを確かめる",
  "処理": ["1: 同じ子集合を逆順にして両方の合成を比べる", "2: OR・ANDの状態を比べる"],
  "引数": [],
  "戻り値": [],
  "副作用": [],
  "エラー": {"runtime_error": "並び順で状態が変わったとき"}
} */
void test_order_does_not_change_status() {
    const std::vector<ProofResult> items{unknown_result(UnknownReason::Cycle), disproven_within_depth_result(),
                                         proven_result(), disproven_unbounded_result()};
    std::vector<ProofResult> reversed(items.rbegin(), items.rend());
    require(combine_or(items).status == combine_or(reversed).status, "OR: 並び順で状態が変わりました");
    require(combine_and(items).status == combine_and(reversed).status, "AND: 並び順で状態が変わりました");
}

} /* namespace */

int main() {
    try {
        test_make_rejects_invalid_pairs();
        test_is_decided_and_names();
        test_or_rules();
        test_and_rules();
        test_rejects_invalid_children();
        test_order_does_not_change_status();
    } catch (const std::exception& error) {
        std::cerr << "tsumeru_yatsu proof status test failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "tsumeru_yatsu proof status test passed\n";
    return 0;
}
