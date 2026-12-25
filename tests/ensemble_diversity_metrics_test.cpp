#include "kadoka/dataset/ensemble_diversity_metrics.hpp"

#include <cmath>
#include <cstdio>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {

namespace dataset = kadoka::dataset;

/* 実行した検証の件数。成功した検査だけを数える。 */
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
    "near": "2つの倍精度値が許容誤差内で等しいか判定する"
  },
  "引数": {
    "a": "比較値",
    "b": "比較値",
    "tolerance": "許容誤差"
  },
  "戻り値": {
    "equal": "許容誤差内ならtrue"
  }
}
*/
bool near(double a, double b, double tolerance = 1e-9) {
    return std::fabs(a - b) <= tolerance;
}

/*
{
  "責務": {
    "make_member": "メンバーIDと正誤列から入力1件を作る"
  },
  "引数": {
    "id": "メンバーID",
    "correct": "サンプルごとの正誤"
  },
  "戻り値": {
    "member": "作成したメンバー入力"
  }
}
*/
dataset::EnsembleMemberOutcome make_member(const char* id, std::vector<bool> correct) {
    dataset::EnsembleMemberOutcome member;
    member.member_id = id;
    member.correct = std::move(correct);
    return member;
}

/*
{
  "責務": {
    "check_majority_and_accuracy": "多数決の正答率、メンバー正答率、一意正解の寄与を検査する"
  },
  "処理": [
    "正解票が2票以上のサンプルを多数決の正解とし、同数票は誤りとすることを確認する",
    "一意正解は他の全メンバーが誤ったサンプルだけで数えることを確認する"
  ]
}
*/
void check_majority_and_accuracy() {
    /* 3人全体の正解票: s0=2, s1=3, s2=0, s3=1 */
    const std::vector<dataset::EnsembleMemberOutcome> members = {
        make_member("x", {true, true, false, false}),
        make_member("y", {false, true, false, true}),
        make_member("z", {false, true, false, false}),
    };
    const auto metrics = dataset::compute_ensemble_diversity_metrics(members);
    check(metrics.sample_count == 4, "sample_count");
    check(metrics.member_count == 3, "member_count");
    check(near(metrics.majority_vote_accuracy, 0.25), "majority vote accuracy counts only strict majorities");
    check(near(metrics.mean_member_accuracy, (0.5 + 0.5 + 0.25) / 3.0), "mean member accuracy");
    check(metrics.members.size() == 3, "member entries");
    check(metrics.members[0].member_id == "x", "member order follows input");
    check(metrics.members[0].unique_win_count == 1, "x unique win on s0");
    check(near(metrics.members[0].unique_win_share, 0.25), "x unique win share");
    check(metrics.members[1].unique_win_count == 1, "y unique win on s3");
    check(metrics.members[2].unique_win_count == 0, "z has no unique win");
    check(near(metrics.members[2].accuracy, 0.25), "z accuracy");
}

/*
{
  "責務": {
    "check_error_correlation": "誤り相関の値、入力順、定義できない組の扱いを検査する"
  },
  "処理": [
    "誤りの指示関数のphi係数が1/sqrt(3)になる組を検査する",
    "誤りが全く無い、または全て誤りのメンバーとの組は empty になることを確認する",
    "定義できる組が無い場合は平均も empty になることを確認する"
  ]
}
*/
void check_error_correlation() {
    const std::vector<dataset::EnsembleMemberOutcome> members = {
        make_member("x", {true, true, false, false}),
        make_member("y", {false, true, false, true}),
        make_member("z", {false, true, false, false}),
    };
    const auto metrics = dataset::compute_ensemble_diversity_metrics(members);
    check(metrics.pairs.size() == 3, "pair count is n*(n-1)/2");
    check(metrics.pairs[0].first_id == "x" && metrics.pairs[0].second_id == "y", "pair order x,y");
    check(metrics.pairs[1].first_id == "x" && metrics.pairs[1].second_id == "z", "pair order x,z");
    check(metrics.pairs[2].first_id == "y" && metrics.pairs[2].second_id == "z", "pair order y,z");
    check(metrics.pairs[0].correlation && near(*metrics.pairs[0].correlation, 0.0), "x-y correlation is 0");
    check(metrics.pairs[1].correlation && near(*metrics.pairs[1].correlation, 1.0 / std::sqrt(3.0)),
          "x-z correlation is 1/sqrt(3)");
    check(metrics.pairs[2].correlation && near(*metrics.pairs[2].correlation, 1.0 / std::sqrt(3.0)),
          "y-z correlation is 1/sqrt(3)");
    check(metrics.mean_error_correlation && near(*metrics.mean_error_correlation, 2.0 / (3.0 * std::sqrt(3.0))),
          "mean error correlation over defined pairs");

    const std::vector<dataset::EnsembleMemberOutcome> constant = {
        make_member("all_correct", {true, true, true}),
        make_member("mixed", {true, false, true}),
    };
    const auto undefined = dataset::compute_ensemble_diversity_metrics(constant);
    check(!undefined.pairs[0].correlation, "constant error vector leaves correlation undefined");
    check(!undefined.mean_error_correlation, "mean is empty when no pair is defined");
}

/*
{
  "責務": {
    "check_input_rejection": "不正な入力が invalid_argument で拒否されることを検査する"
  },
  "処理": [
    "メンバー2件未満、サンプル0件、IDの空と重複、サンプル数の不一致を拒否することを確認する",
    "正解票と誤り票が同数の2人アンサンブルは、多数決の正解に数えないことを確認する"
  ]
}
*/
void check_input_rejection() {
    auto rejects = [](const std::vector<dataset::EnsembleMemberOutcome>& members) {
        try {
            dataset::compute_ensemble_diversity_metrics(members);
        } catch (const std::invalid_argument&) {
            return true;
        }
        return false;
    };
    check(rejects({make_member("a", {true})}), "one member is rejected");
    check(rejects({make_member("a", {}), make_member("b", {})}), "zero samples are rejected");
    check(rejects({make_member("", {true}), make_member("b", {true})}), "empty id is rejected");
    check(rejects({make_member("a", {true}), make_member("a", {false})}), "duplicate id is rejected");
    check(rejects({make_member("a", {true, true}), make_member("b", {true})}), "length mismatch is rejected");

    const std::vector<dataset::EnsembleMemberOutcome> pair = {
        make_member("a", {true}),
        make_member("b", {false}),
    };
    const auto tie = dataset::compute_ensemble_diversity_metrics(pair);
    check(near(tie.majority_vote_accuracy, 0.0), "tie counts as incorrect");
}

} /* namespace */

/*
{
  "責務": {
    "main": "アンサンブル多様性指標の検査を順に実行する"
  },
  "処理": [
    "多数決、誤り相関、入力拒否の検査を実行する",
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
int main() {
    try {
        check_majority_and_accuracy();
        check_error_correlation();
        check_input_rejection();
        if (g_checks < 15)
            throw std::runtime_error("expected at least 15 checks");
    } catch (const std::exception& error) {
        std::fprintf(stderr, "ensemble_diversity_metrics_test: FAIL: %s\n", error.what());
        return 1;
    }
    std::printf("ensemble_diversity_metrics_test: PASS %d checks\n", g_checks);
    return 0;
}
