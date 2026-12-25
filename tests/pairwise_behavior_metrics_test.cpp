#include "kadoka/dataset/pairwise_behavior_metrics.hpp"

#include <cmath>
#include <cstddef>
#include <cstdio>
#include <functional>
#include <limits>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {

namespace dataset = kadoka::dataset;

// 実行した検証の件数。成功した検査だけを数える。
int g_checks = 0;

/*
{
  "責務": {
    "check": "1件の検証結果を数え、失敗時は理由付きで例外にする"
  },
  "引数": {
    "condition": "成立を期待する条件",
    "label": "失敗時に表示する検証名"
  },
  "副作用": {
    "g_checks": "検証件数を1増やす"
  },
  "エラー": {
    "runtime_error": "条件が偽のとき"
  }
}
*/
void check(bool condition, const char* label) {
    ++g_checks;
    if (!condition) {
        throw std::runtime_error(std::string("検証に失敗: ") + label);
    }
}

/*
{
  "責務": {
    "near": "2つの実数が許容誤差1e-9以内で一致するかを返す"
  },
  "引数": {
    "a": "比較する値",
    "b": "比較する値"
  },
  "戻り値": "許容誤差以内なら真"
}
*/
bool near(double a, double b) {
    return std::fabs(a - b) <= 1e-9;
}

/*
{
  "責務": {
    "expect_invalid": "関数がinvalid_argumentを投げることを検証する"
  },
  "引数": {
    "action": "実行する処理",
    "label": "検証名"
  },
  "副作用": {
    "g_checks": "検証件数を1増やす"
  },
  "エラー": {
    "runtime_error": "例外が投げられない、または別の型の例外のとき"
  }
}
*/
void expect_invalid(const std::function<void()>& action, const char* label) {
    bool thrown = false;
    try {
        action();
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    check(thrown, label);
}

/*
{
  "責務": {
    "position": "検証用の局面挙動を作る"
  },
  "引数": {
    "id": "局面ID",
    "move": "選んだ指し手",
    "top_k": "上位手",
    "eval": "評価値"
  },
  "戻り値": "局面挙動"
}
*/
dataset::BehaviorPosition position(const std::string& id, const std::string& move, std::vector<std::string> top_k,
                                   double eval) {
    dataset::BehaviorPosition p;
    p.position_id = id;
    p.chosen_move = move;
    p.top_k_moves = std::move(top_k);
    p.evaluation = eval;
    return p;
}

/*
{
  "責務": {
    "participant": "検証用の参加者挙動を作る"
  },
  "引数": {
    "id": "参加者ID",
    "positions": "局面挙動の列"
  },
  "戻り値": "参加者挙動"
}
*/
dataset::ParticipantBehavior participant(const std::string& id, std::vector<dataset::BehaviorPosition> positions) {
    dataset::ParticipantBehavior b;
    b.participant.value = id;
    b.positions = std::move(positions);
    return b;
}

/*
{
  "責務": {
    "test_identical_behavior": "同一の挙動の2名は一致度が最大になることを検証する"
  },
  "副作用": {
    "g_checks": "検証件数を増やす"
  }
}
*/
void test_identical_behavior() {
    const std::vector<std::string> top = {"7g7f", "2g2f", "6i7h"};
    const std::vector<dataset::ParticipantBehavior> input = {
        participant("a", {position("p1", "7g7f", top, 1.0), position("p2", "2g2f", top, 2.0),
                          position("p3", "6i7h", top, 3.0)}),
        participant("b", {position("p1", "7g7f", top, 1.0), position("p2", "2g2f", top, 2.0),
                          position("p3", "6i7h", top, 3.0)}),
    };
    const auto report = dataset::compute_pairwise_behavior_report(input);
    check(report.pairs.size() == 1, "identical: 組は1つ");
    check(report.position_count == 3, "identical: 局面数は3");
    check(report.top_k == 3, "identical: kは3");
    check(near(report.pairs[0].move_agreement, 1.0), "identical: 指し手一致は1");
    check(near(report.pairs[0].top_k_overlap, 1.0), "identical: 上位手の重なりは1");
    check(report.pairs[0].eval_correlation.has_value() && near(*report.pairs[0].eval_correlation, 1.0),
          "identical: 評価相関は1");
}

/*
{
  "責務": {
    "test_partial_agreement_values": "部分的に一致する2名の3指標が手計算と一致することを検証する"
  },
  "補足": [
    "指し手一致は 2/4、上位手の重なりは (1+3+0+2)/(3*4)=0.5、評価相関は 4/5=0.8 になる"
  ],
  "副作用": {
    "g_checks": "検証件数を増やす"
  }
}
*/
void test_partial_agreement_values() {
    const auto input = std::vector<dataset::ParticipantBehavior>{
        participant("a", {position("p1", "m1", {"A", "B", "C"}, 1.0), position("p2", "m2", {"X", "Y", "Z"}, 2.0),
                          position("p3", "m3", {"K", "L", "M"}, 3.0), position("p4", "m4", {"P", "Q", "R"}, 4.0)}),
        participant("b", {position("p1", "m1", {"A", "D", "E"}, 1.0), position("p2", "n2", {"X", "Y", "Z"}, 3.0),
                          position("p3", "m3", {"F", "G", "H"}, 2.0), position("p4", "n4", {"P", "Q", "S"}, 4.0)}),
    };
    const auto report = dataset::compute_pairwise_behavior_report(input);
    const auto& pair = report.pairs.at(0);
    check(near(pair.move_agreement, 0.5), "partial: 指し手一致は0.5");
    check(near(pair.top_k_overlap, 0.5), "partial: 上位手の重なりは0.5");
    check(pair.eval_correlation.has_value() && near(*pair.eval_correlation, 0.8), "partial: 評価相関は0.8");
}

/*
{
  "責務": {
    "test_correlation_undefined_cases": "相関が定義できない場合は省略されることを検証する"
  },
  "副作用": {
    "g_checks": "検証件数を増やす"
  }
}
*/
void test_correlation_undefined_cases() {
    // 片方の評価値が全局面で同一の場合は省略する。
    const auto constant = dataset::compute_pairwise_behavior_report(std::vector<dataset::ParticipantBehavior>{
        participant("a", {position("p1", "m1", {"A"}, 0.5), position("p2", "m2", {"B"}, 0.5)}),
        participant("b", {position("p1", "m1", {"A"}, 1.0), position("p2", "m2", {"B"}, 2.0)}),
    });
    check(!constant.pairs.at(0).eval_correlation.has_value(), "undefined: 片方が定数なら相関は省略");
    check(near(constant.pairs.at(0).move_agreement, 1.0), "undefined: 相関が省略されても指し手一致は計算する");

    // 局面が1つだけなら相関は定義できない。
    const auto single = dataset::compute_pairwise_behavior_report(std::vector<dataset::ParticipantBehavior>{
        participant("a", {position("p1", "m1", {"A", "B"}, 1.0)}),
        participant("b", {position("p1", "m2", {"B", "C"}, 2.0)}),
    });
    check(!single.pairs.at(0).eval_correlation.has_value(), "undefined: 局面1つなら相関は省略");
    check(near(single.pairs.at(0).top_k_overlap, 0.5), "undefined: 上位手の重なりは1/2");
}

/*
{
  "責務": {
    "test_serialization_format": "直列化の固定キー順・小数6桁・null・エスケープを検証する"
  },
  "副作用": {
    "g_checks": "検証件数を増やす"
  }
}
*/
void test_serialization_format() {
    const auto report = dataset::compute_pairwise_behavior_report(std::vector<dataset::ParticipantBehavior>{
        participant("a\"x", {position("p1", "m1", {"A", "B", "C"}, 1.0)}),
        participant("b", {position("p1", "m2", {"A", "D", "E"}, 2.0)}),
    });
    const std::string text = dataset::serialize_pairwise_behavior_report(report);
    const std::string expected =
        "{\"schema\":\"kadoka.league_pairwise_behavior\",\"version\":1,\"top_k\":3,\"position_count\":1,"
        "\"pairs\":[{\"first\":\"a\\\"x\",\"second\":\"b\",\"move_agreement\":0.000000,"
        "\"top_k_overlap\":0.333333,\"eval_correlation\":null}]}";
    check(text == expected, "serialize: 固定形式と一致する");
}

/*
{
  "責務": {
    "test_input_order_independence": "入力順を変えても参加者ID順の同じ報告になることを検証する"
  },
  "副作用": {
    "g_checks": "検証件数を増やす"
  }
}
*/
void test_input_order_independence() {
    const std::vector<std::string> top = {"A", "B"};
    const auto a = participant("a", {position("p1", "m1", top, 1.0), position("p2", "m2", top, 3.0)});
    const auto b = participant("b", {position("p2", "m2", top, 2.0), position("p1", "m9", top, 1.5)});
    const auto c = participant("c", {position("p1", "m1", top, 0.5), position("p2", "m2", top, 2.5)});

    const auto forward = dataset::serialize_pairwise_behavior_report(
        dataset::compute_pairwise_behavior_report(std::vector<dataset::ParticipantBehavior>{a, b, c}));
    const auto reversed = dataset::serialize_pairwise_behavior_report(
        dataset::compute_pairwise_behavior_report(std::vector<dataset::ParticipantBehavior>{c, b, a}));
    check(forward == reversed, "order: 入力順に依存しない");
    const auto report = dataset::compute_pairwise_behavior_report(std::vector<dataset::ParticipantBehavior>{c, b, a});
    check(report.pairs.size() == 3, "order: 3名は3組");
    check(report.pairs[0].first_participant_id == "a" && report.pairs[0].second_participant_id == "b",
          "order: 先頭の組はaとb");
    check(report.pairs[2].first_participant_id == "b" && report.pairs[2].second_participant_id == "c",
          "order: 最後の組はbとc");
}

/*
{
  "責務": {
    "test_rejected_inputs": "不正な入力がinvalid_argumentで拒否されることを検証する"
  },
  "副作用": {
    "g_checks": "検証件数を増やす"
  }
}
*/
void test_rejected_inputs() {
    const std::vector<std::string> top = {"A", "B"};
    const auto ok_a = participant("a", {position("p1", "m1", top, 1.0)});
    const auto ok_b = participant("b", {position("p1", "m1", top, 2.0)});

    expect_invalid(
        [&] { (void)dataset::compute_pairwise_behavior_report(std::vector<dataset::ParticipantBehavior>{ok_a}); },
        "reject: 参加者が1名");
    expect_invalid(
        [&] { (void)dataset::compute_pairwise_behavior_report(std::vector<dataset::ParticipantBehavior>{ok_a, ok_a}); },
        "reject: 参加者IDの重複");
    expect_invalid(
        [&] {
            auto e = participant("", {position("p1", "m1", top, 1.0)});
            (void)dataset::compute_pairwise_behavior_report(std::vector<dataset::ParticipantBehavior>{e, ok_b});
        },
        "reject: 参加者IDが空");
    expect_invalid(
        [&] {
            auto e = participant("c", {});
            (void)dataset::compute_pairwise_behavior_report(std::vector<dataset::ParticipantBehavior>{e, ok_b});
        },
        "reject: 局面が0件");
    expect_invalid(
        [&] {
            auto d = participant("c", {position("p1", "m1", top, 1.0), position("p1", "m2", top, 2.0)});
            (void)dataset::compute_pairwise_behavior_report(std::vector<dataset::ParticipantBehavior>{d, ok_b});
        },
        "reject: 局面IDの重複");
    expect_invalid(
        [&] {
            auto e = participant("c", {position("", "m1", top, 1.0)});
            (void)dataset::compute_pairwise_behavior_report(std::vector<dataset::ParticipantBehavior>{e, ok_b});
        },
        "reject: 局面IDが空");
    expect_invalid(
        [&] {
            auto e = participant("c", {position("p1", "", top, 1.0)});
            (void)dataset::compute_pairwise_behavior_report(std::vector<dataset::ParticipantBehavior>{e, ok_b});
        },
        "reject: 指し手が空");
    expect_invalid(
        [&] {
            auto e = participant("c", {position("p1", "m1", top, std::numeric_limits<double>::quiet_NaN())});
            (void)dataset::compute_pairwise_behavior_report(std::vector<dataset::ParticipantBehavior>{e, ok_b});
        },
        "reject: 評価値がNaN");
    expect_invalid(
        [&] {
            auto e = participant("c", {position("p1", "m1", top, std::numeric_limits<double>::infinity())});
            (void)dataset::compute_pairwise_behavior_report(std::vector<dataset::ParticipantBehavior>{e, ok_b});
        },
        "reject: 評価値が無限大");
    expect_invalid(
        [&] {
            auto e = participant("c", {position("p1", "m1", {"A"}, 1.0), position("p2", "m1", top, 1.0)});
            (void)dataset::compute_pairwise_behavior_report(std::vector<dataset::ParticipantBehavior>{e, ok_b});
        },
        "reject: 上位手の個数が局面間で不一致");
    expect_invalid(
        [&] {
            auto e = participant("c", {position("p1", "m1", {}, 1.0)});
            (void)dataset::compute_pairwise_behavior_report(std::vector<dataset::ParticipantBehavior>{e, ok_b});
        },
        "reject: 上位手の個数が0");
    expect_invalid(
        [&] {
            auto e = participant("c", {position("p1", "m1", {"A", "A"}, 1.0)});
            (void)dataset::compute_pairwise_behavior_report(std::vector<dataset::ParticipantBehavior>{e, ok_b});
        },
        "reject: 上位手に重複");
    expect_invalid(
        [&] {
            auto e = participant("c", {position("p1", "m1", {"A", ""}, 1.0)});
            (void)dataset::compute_pairwise_behavior_report(std::vector<dataset::ParticipantBehavior>{e, ok_b});
        },
        "reject: 上位手に空要素");
    expect_invalid(
        [&] {
            auto e = participant("c", {position("p2", "m1", top, 1.0)});
            (void)dataset::compute_pairwise_behavior_report(std::vector<dataset::ParticipantBehavior>{e, ok_b});
        },
        "reject: 局面IDの集合が不一致");
    expect_invalid(
        [&] {
            auto e = participant("c", {position("p1", "m1", top, 1.0), position("p2", "m1", top, 1.0)});
            (void)dataset::compute_pairwise_behavior_report(std::vector<dataset::ParticipantBehavior>{e, ok_b});
        },
        "reject: 局面数が不一致");
    expect_invalid(
        [&] {
            dataset::PairwiseBehaviorReport r;
            r.top_k = 1;
            r.position_count = 1;
            dataset::PairwiseBehaviorMetrics m;
            m.first_participant_id = "a";
            m.second_participant_id = "b";
            m.move_agreement = std::numeric_limits<double>::quiet_NaN();
            r.pairs.push_back(m);
            (void)dataset::serialize_pairwise_behavior_report(r);
        },
        "reject: 直列化で非有限値");
}

} // namespace

int main() {
    try {
        test_identical_behavior();
        test_partial_agreement_values();
        test_correlation_undefined_cases();
        test_serialization_format();
        test_input_order_independence();
        test_rejected_inputs();
    } catch (const std::exception& error) {
        std::fprintf(stderr, "%s\n", error.what());
        return 1;
    }
    std::printf("pairwise_behavior_metrics_test: %d checks passed\n", g_checks);
    return 0;
}
