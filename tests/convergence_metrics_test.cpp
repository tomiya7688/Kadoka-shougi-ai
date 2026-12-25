#include "kadoka/convergence/convergence_metrics.hpp"

#include <cmath>
#include <cstddef>
#include <cstdio>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

namespace convergence = kadoka::convergence;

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
    if (!condition)
        throw std::runtime_error(std::string("check failed: ") + label);
}

/*
{
  "責務": {
    "near": "2つの実数が許容誤差1e-9以内で一致するかを判定する"
  },
  "引数": {
    "a": "比較する値",
    "b": "比較する値"
  },
  "戻り値": "差が1e-9以内ならtrue"
}
*/
bool near(double a, double b) {
    return std::fabs(a - b) < 1e-9;
}

/*
{
  "責務": {
    "expect_invalid": "関数がinvalid_argumentを投げることを確かめる"
  },
  "引数": {
    "fn": "呼び出す処理",
    "label": "失敗時に表示する検証名"
  },
  "副作用": {
    "g_checks": "検証件数を1増やす"
  },
  "エラー": {
    "runtime_error": "invalid_argumentが投げられなかったとき"
  }
}
*/
template <class Function> void expect_invalid(Function&& fn, const char* label) {
    ++g_checks;
    try {
        fn();
    } catch (const std::invalid_argument&) {
        return;
    }
    throw std::runtime_error(std::string("expected invalid_argument: ") + label);
}

/*
{
  "責務": {
    "make_record": "テスト用のAI記録を1件作る"
  },
  "引数": {
    "id": "AIの識別子",
    "ranked_moves": "局面ごとの候補手列"
  },
  "戻り値": "AIポリシー記録"
}
*/
convergence::AiPolicyRecord make_record(const std::string& id, std::vector<std::vector<std::string>> ranked_moves) {
    convergence::AiPolicyRecord record;
    record.ai_id = id;
    record.ranked_moves = std::move(ranked_moves);
    return record;
}

/*
{
  "責務": {
    "check_identical_policies": "同じ候補手のAI同士は一致度が1になることを検証する"
  },
  "処理": [
    "2局面・3手の同一候補列を持つ2AIで報告を作る",
    "最善手一致率と上位k手重なりがともに1になることを確かめる"
  ]
}
*/
void check_identical_policies() {
    const std::vector<std::vector<std::string>> moves{{"7g7f", "2g2f", "6i7h"}, {"2g2f", "7g7f", "6i7h"}};
    const std::vector<convergence::AiPolicyRecord> records{make_record("ai-a", moves), make_record("ai-b", moves)};

    const auto report = convergence::compute_convergence_report(records, 3);
    check(report.pairs.size() == 1, "two AIs make exactly one pair");
    check(report.position_count == 2, "position count is copied");
    check(near(report.pairs[0].move_agreement, 1.0), "identical top-1 gives agreement 1");
    check(near(report.pairs[0].top_k_overlap, 1.0), "identical top-k gives overlap 1");
}

/*
{
  "責務": {
    "check_partial_agreement": "最善手の一致率と上位k手の重なりが、手作業の値と一致することを検証する"
  },
  "処理": [
    "4局面で、最善手が2局面一致し、上位2手の重なりが局面ごとに1, 0, 0.5, 0となる2AIを用意する",
    "一致率0.5と重なり0.375を確かめる"
  ]
}
*/
void check_partial_agreement() {
    const std::vector<convergence::AiPolicyRecord> records{
        make_record("ai-a", {{"a", "b"}, {"c", "d"}, {"e", "f"}, {"g", "h"}}),
        make_record("ai-b", {{"a", "b"}, {"x", "y"}, {"e", "z"}, {"i", "j"}}),
    };

    const auto report = convergence::compute_convergence_report(records, 2);
    check(near(report.pairs[0].move_agreement, 0.5), "top-1 agreement is 2 of 4 positions");
    // 局面1は重なり2/2=1、局面2は0、局面3は共通{e}で1/2、局面4は0。平均は0.375。
    check(near(report.pairs[0].top_k_overlap, 0.375), "top-k overlap averages per position");
}

/*
{
  "責務": {
    "check_pairwise_order": "3AIの報告が入力順のi<j全ペアを並べることを検証する"
  },
  "処理": [
    "AI3件でペアは3件になり、順序が(a,b)(a,c)(b,c)であることを確かめる"
  ]
}
*/
void check_pairwise_order() {
    const std::vector<std::vector<std::string>> moves{{"p", "q"}};
    const std::vector<convergence::AiPolicyRecord> records{
        make_record("ai-a", moves),
        make_record("ai-b", moves),
        make_record("ai-c", moves),
    };

    const auto report = convergence::compute_convergence_report(records, 1);
    check(report.pairs.size() == 3, "three AIs make three pairs");
    check(report.pairs[0].first_ai_id == "ai-a" && report.pairs[0].second_ai_id == "ai-b", "first pair is (a,b)");
    check(report.pairs[1].first_ai_id == "ai-a" && report.pairs[1].second_ai_id == "ai-c", "second pair is (a,c)");
    check(report.pairs[2].first_ai_id == "ai-b" && report.pairs[2].second_ai_id == "ai-c", "third pair is (b,c)");
}

/*
{
  "責務": {
    "check_validation": "AI数・k・ID・局面数・候補手列の拒否条件を検証する"
  },
  "処理": [
    "AIが1件、kが0、空ID、重複ID、局面数の不一致、候補手列の不足、空の手、重複手を拒否する"
  ]
}
*/
void check_validation() {
    using convergence::compute_convergence_report;

    const std::vector<std::vector<std::string>> one_position{{"a", "b"}};
    expect_invalid(
        [&] {
            const std::vector<convergence::AiPolicyRecord> records{make_record("ai-a", one_position)};
            (void)compute_convergence_report(records, 1);
        },
        "a single AI is rejected");
    expect_invalid(
        [&] {
            const std::vector<convergence::AiPolicyRecord> records{make_record("ai-a", one_position),
                                                                   make_record("ai-b", one_position)};
            (void)compute_convergence_report(records, 0);
        },
        "k of zero is rejected");
    expect_invalid(
        [&] {
            const std::vector<convergence::AiPolicyRecord> records{make_record("", one_position),
                                                                   make_record("ai-b", one_position)};
            (void)compute_convergence_report(records, 1);
        },
        "empty AI id is rejected");
    expect_invalid(
        [&] {
            const std::vector<convergence::AiPolicyRecord> records{make_record("ai-a", one_position),
                                                                   make_record("ai-a", one_position)};
            (void)compute_convergence_report(records, 1);
        },
        "duplicate AI id is rejected");
    expect_invalid(
        [&] {
            const std::vector<convergence::AiPolicyRecord> records{make_record("ai-a", one_position),
                                                                   make_record("ai-b", {{"a", "b"}, {"a", "b"}})};
            (void)compute_convergence_report(records, 1);
        },
        "mismatched position count is rejected");
    expect_invalid(
        [&] {
            const std::vector<convergence::AiPolicyRecord> records{make_record("ai-a", {{"a"}}),
                                                                   make_record("ai-b", {{"a"}})};
            (void)compute_convergence_report(records, 2);
        },
        "candidate list shorter than k is rejected");
    expect_invalid(
        [&] {
            const std::vector<convergence::AiPolicyRecord> records{make_record("ai-a", {{"a", ""}}),
                                                                   make_record("ai-b", {{"a", "b"}})};
            (void)compute_convergence_report(records, 1);
        },
        "empty move is rejected");
    expect_invalid(
        [&] {
            const std::vector<convergence::AiPolicyRecord> records{make_record("ai-a", {{"a", "a"}}),
                                                                   make_record("ai-b", {{"a", "b"}})};
            (void)compute_convergence_report(records, 2);
        },
        "repeated move in a candidate list is rejected");
}

/*
{
  "責務": {
    "check_format": "報告のJSON文字列がキー順・小数6桁・エスケープの規則に従うことを検証する"
  },
  "処理": [
    "一致と重なりが全部1のペアを1件含む報告を文字列へ変換する",
    "固定キー順と小数6桁の値が出ることを確かめる",
    "引用符を含むIDが逆スラッシュ付きで出ることを確かめる"
  ]
}
*/
void check_format() {
    const std::vector<std::vector<std::string>> moves{{"a"}};
    const std::vector<convergence::AiPolicyRecord> records{make_record("ai\"1", moves), make_record("ai-2", moves)};

    const std::string json =
        convergence::format_convergence_report(convergence::compute_convergence_report(records, 1));
    const std::string expected =
        "{\"top_k\":1,\"position_count\":1,\"pairs\":[{\"first_ai_id\":\"ai\\\"1\",\"second_ai_id\":\"ai-2\","
        "\"move_agreement\":1.000000,\"top_k_overlap\":1.000000}]}";
    check(json == expected, "report JSON has fixed key order and six decimals");
}

} // namespace

/*
{
  "責務": {
    "main": "収束測定の計算・入力検証・報告の書式を順に検証する"
  },
  "処理": [
    "同一方針、部分一致、ペア順、入力検証、報告の書式を順に実行する",
    "検査件数が15件以上であることを確認する",
    "全検査が成功した場合にPASS行を出力する"
  ],
  "戻り値": {
    "exit_code": "全検査成功時0、失敗時1"
  },
  "エラー": {
    "runtime_error": "いずれかの検査が失敗した場合は理由を標準エラーへ出力して1を返す"
  }
}
*/
/*
{
  "責務": {
    "check_pearson_correlation": "ピアソン相関の値・符号・入力拒否（長さ・2未満・非有限値・分散0）を確かめる"
  },
  "副作用": {
    "g_checks": "検証件数を増やす"
  },
  "エラー": {
    "runtime_error": "期待と違う結果になったとき"
  }
}
*/
void check_pearson_correlation() {
    const std::vector<double> x{1.0, 2.0, 3.0, 4.0};
    const std::vector<double> same{10.0, 20.0, 30.0, 40.0};
    const std::vector<double> reversed{4.0, 3.0, 2.0, 1.0};
    const std::vector<double> mixed{1.0, 3.0, 2.0, 4.0};

    // 線形に一致・逆転するとき、相関は +1 と -1 になる。
    check(near(convergence::pearson_correlation(x, same), 1.0), "pearson: perfect positive");
    check(near(convergence::pearson_correlation(x, reversed), -1.0), "pearson: perfect negative");
    // 共分散 4、各列の平方和 5 なので 4 / 5 = 0.8 になる。
    check(near(convergence::pearson_correlation(x, mixed), 0.8), "pearson: known value");
    // 引数を入れ替えても相関は同じ。
    check(near(convergence::pearson_correlation(mixed, x), 0.8), "pearson: symmetric");

    const std::vector<double> short_list{1.0};
    const std::vector<double> with_nan{1.0, std::nan(""), 3.0};
    const std::vector<double> three{1.0, 2.0, 3.0};
    const std::vector<double> flat{5.0, 5.0, 5.0};
    expect_invalid([&] { (void)convergence::pearson_correlation(x, three); }, "pearson: length mismatch");
    expect_invalid([&] { (void)convergence::pearson_correlation(short_list, short_list); }, "pearson: fewer than two");
    expect_invalid([&] { (void)convergence::pearson_correlation(with_nan, three); }, "pearson: non-finite");
    expect_invalid([&] { (void)convergence::pearson_correlation(flat, three); }, "pearson: zero variance");
}

int main() {
    try {
        check_identical_policies();
        check_partial_agreement();
        check_pairwise_order();
        check_validation();
        check_format();
        check_pearson_correlation();
        if (g_checks < 15)
            throw std::runtime_error("expected at least 15 checks");
    } catch (const std::exception& error) {
        std::fprintf(stderr, "convergence_metrics_test: FAIL: %s\n", error.what());
        return 1;
    }
    std::printf("convergence_metrics_test: PASS %d checks\n", g_checks);
    return 0;
}
