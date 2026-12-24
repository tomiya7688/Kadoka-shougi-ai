#include "kadoka/adversarial/adversarial_position.hpp"

#include <cmath>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using kadoka::adversarial::AdmissionDecision;
using kadoka::adversarial::aggregate_losses;
using kadoka::adversarial::CandidatePosition;
using kadoka::adversarial::decide_hard_dataset_admission;
using kadoka::adversarial::GenerationVerdict;
using kadoka::adversarial::LossSample;
using kadoka::adversarial::rank_candidates;
using kadoka::adversarial::RelabelSource;
using kadoka::adversarial::select_top_k;
using kadoka::adversarial::summarize_admissions;

/* {
  "責務": {"require": "Releaseでも回帰条件を評価し、失敗理由を報告する"},
  "処理": ["条件が偽なら例外を送出する"],
  "引数": {"condition": "期待条件", "message": "失敗理由"},
  "戻り値": {},
  "エラー": {"runtime_error": "期待条件が偽の場合"}
} */
void require(const bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

/* {
  "責務": {"expect_invalid": "関数が invalid_argument を送出することを確認する"},
  "処理": ["関数を呼ぶ", "invalid_argument なら成功にする", "送出されなければ失敗にする"],
  "引数": {"name": "確認項目名", "action": "呼ぶ処理"},
  "戻り値": {},
  "エラー": {"runtime_error": "invalid_argument が送出されなかった場合"}
} */
template <typename Action> void expect_invalid(const std::string& name, Action action) {
    try {
        action();
    } catch (const std::invalid_argument&) {
        return;
    }
    throw std::runtime_error(name + ": invalid_argument was not thrown");
}

/* {
  "責務": {"candidate": "識別子と損失から候補局面を作る"},
  "引数": {"id": "識別子", "loss": "損失"},
  "戻り値": {"candidate": "候補局面1件"}
} */
CandidatePosition candidate(const std::string& id, const double loss) {
    return CandidatePosition{id, loss};
}

/* {
  "責務": {"test_aggregate": "観測の平均、識別子順、不正入力の拒否を検証する"},
  "処理": ["同じ局面の平均と識別子順を確認する", "空の識別子・非有限損失・平均の溢れを拒否することを確認する"],
  "引数": {},
  "戻り値": {},
  "エラー": {"runtime_error": "期待と異なる場合"}
} */
void test_aggregate() {
    const std::vector<LossSample> samples{{"b", 2.0}, {"a", 1.0}, {"b", 4.0}, {"a", 3.0}, {"c", 0.5}};
    const auto aggregated = aggregate_losses(samples);
    require(aggregated.size() == 3, "aggregate: 局面数が違う");
    require(aggregated[0].position_id == "a" && aggregated[0].loss == 2.0, "aggregate: a の平均が違う");
    require(aggregated[1].position_id == "b" && aggregated[1].loss == 3.0, "aggregate: b の平均が違う");
    require(aggregated[2].position_id == "c" && aggregated[2].loss == 0.5, "aggregate: c の平均が違う");

    require(aggregate_losses(std::vector<LossSample>{}).empty(), "aggregate: 空入力は空結果であるべき");
    expect_invalid("empty id", [] { aggregate_losses(std::vector<LossSample>{{"", 1.0}}); });
    expect_invalid("nan loss",
                   [] { aggregate_losses(std::vector<LossSample>{{"a", std::numeric_limits<double>::quiet_NaN()}}); });
    // 合計が溢れると平均が無限大になるため拒否する
    expect_invalid("overflow mean", [] {
        const double big = std::numeric_limits<double>::max();
        aggregate_losses(std::vector<LossSample>{{"a", big}, {"a", big}});
    });
}

/* {
  "責務": {"test_rank": "損失の降順、同点の識別子順、入力順に依存しないことを検証する"},
  "処理": ["損失の大きい順に並ぶことを確認する", "同点は識別子の昇順になることを確認する", "入力順を変えても結果が同じことを確認する"],
  "引数": {},
  "戻り値": {},
  "エラー": {"runtime_error": "期待と異なる場合"}
} */
void test_rank() {
    const std::vector<CandidatePosition> forward{candidate("p2", 1.0), candidate("p1", 1.0), candidate("p3", 5.0)};
    const std::vector<CandidatePosition> backward{candidate("p3", 5.0), candidate("p1", 1.0), candidate("p2", 1.0)};
    const auto ranked_forward = rank_candidates(forward);
    const auto ranked_backward = rank_candidates(backward);
    require(ranked_forward.size() == 3, "rank: 件数が違う");
    require(ranked_forward[0].position_id == "p3", "rank: 最大損失が先頭でない");
    require(ranked_forward[1].position_id == "p1" && ranked_forward[2].position_id == "p2",
            "rank: 同点の識別子順が違う");
    for (std::size_t i = 0; i < ranked_forward.size(); ++i) {
        require(ranked_forward[i].position_id == ranked_backward[i].position_id, "rank: 入力順に依存している");
    }
    require(rank_candidates(std::vector<CandidatePosition>{}).empty(), "rank: 空入力は空結果であるべき");

    expect_invalid("duplicate id in rank",
                   [] { rank_candidates(std::vector<CandidatePosition>{candidate("x", 1.0), candidate("x", 2.0)}); });
    expect_invalid("inf loss in rank", [] {
        rank_candidates(std::vector<CandidatePosition>{candidate("x", std::numeric_limits<double>::infinity())});
    });
}

/* {
  "責務": {"test_select_top_k": "上位k件の選択、k未満の扱い、kの下限、選択結果の検査を検証する"},
  "処理": ["上位k件を損失の降順で選ぶことを確認する", "kが候補数以上なら全件になることを確認する", "kが0・重複・非有限を拒否することを確認する"],
  "引数": {},
  "戻り値": {},
  "エラー": {"runtime_error": "期待と異なる場合"}
} */
void test_select_top_k() {
    const std::vector<CandidatePosition> candidates{candidate("c", 0.1), candidate("a", 0.9), candidate("b", 0.9),
                                                    candidate("d", 0.5)};
    const auto top2 = select_top_k(candidates, 2);
    require(top2.size() == 2, "select: k=2 の件数が違う");
    require(top2[0].position_id == "a" && top2[1].position_id == "b", "select: 同点の順序が違う");

    const auto all = select_top_k(candidates, 10);
    require(all.size() == 4, "select: k が候補数以上なら全件であるべき");
    require(all.back().position_id == "c", "select: 最小損失が末尾でない");

    require(select_top_k(std::vector<CandidatePosition>{}, 3).empty(), "select: 空候補は空結果であるべき");
    expect_invalid("k is zero", [&candidates] { select_top_k(candidates, 0); });
    expect_invalid("duplicate id in select",
                   [] { select_top_k(std::vector<CandidatePosition>{candidate("x", 1.0), candidate("x", 0.5)}, 1); });
    expect_invalid("empty id in select", [] { select_top_k(std::vector<CandidatePosition>{candidate("", 1.0)}, 1); });
}

/* {
  "責務": {"test_hard_dataset_admission": "硬いデータセットへの採用判定が、3つの検証と再評価の条件を正しく扱うことを確認する"},
  "処理": ["全条件を満たす局面は採用されることを確認する", "到達不可・非合法・非妥当・未再評価をそれぞれ不採用にし理由を確認する", "探索と強いアンサンブルの再評価は採用の根拠になることを確認する", "空の識別子を拒否することを確認する"],
  "引数": {},
  "戻り値": {},
  "エラー": {"runtime_error": "期待と異なる判定になった場合"}
} */
void test_hard_dataset_admission() {
    const auto verdict = [](const bool reachable, const bool legal, const bool realistic, const RelabelSource relabel) {
        return GenerationVerdict{"p", reachable, legal, realistic, relabel};
    };

    const auto ok = decide_hard_dataset_admission(verdict(true, true, true, RelabelSource::search));
    require(ok.admitted && ok.reason == "admitted", "admission: 全条件を満たせば採用であるべき");
    require(decide_hard_dataset_admission(verdict(true, true, true, RelabelSource::strong_ensemble)).admitted,
            "admission: 強いアンサンブルの再評価も採用の根拠であるべき");

    const auto unreachable = decide_hard_dataset_admission(verdict(false, true, true, RelabelSource::search));
    require(!unreachable.admitted && unreachable.reason == "not reachable", "admission: 到達不可は不採用であるべき");
    const auto illegal = decide_hard_dataset_admission(verdict(true, false, true, RelabelSource::search));
    require(!illegal.admitted && illegal.reason == "not legal", "admission: 非合法は不採用であるべき");
    const auto unrealistic = decide_hard_dataset_admission(verdict(true, true, false, RelabelSource::search));
    require(!unrealistic.admitted && unrealistic.reason == "not realistic", "admission: 非妥当は不採用であるべき");
    const auto unlabeled = decide_hard_dataset_admission(verdict(true, true, true, RelabelSource::none));
    require(!unlabeled.admitted && unlabeled.reason == "not relabeled", "admission: 未再評価は不採用であるべき");

    // 最初に満たさない条件を理由にする（複数満たさない場合は到達可能性が優先）
    require(decide_hard_dataset_admission(verdict(false, false, false, RelabelSource::none)).reason == "not reachable",
            "admission: 複数の条件を満たさない時は到達可能性を理由にすべき");

    expect_invalid("empty id in admission", [] {
        decide_hard_dataset_admission(GenerationVerdict{"", true, true, true, RelabelSource::search});
    });
}

/* {
  "責務": {"test_admission_summary": "採用判定の集計が採用件数と理由ごとの不採用件数を正しく数えることを確認する"},
  "処理": ["採用と不採用の混在を集計し件数を確認する", "理由ごとの不採用件数を確認する", "空の一覧が全件数0になることを確認する"],
  "引数": {},
  "戻り値": {},
  "エラー": {"runtime_error": "期待と異なる集計になった場合"}
} */
void test_admission_summary() {
    const std::vector<AdmissionDecision> decisions{
        {true, "admitted"}, {false, "not reachable"}, {false, "not relabeled"},
        {true, "admitted"}, {false, "not reachable"},
    };
    const auto summary = summarize_admissions(decisions);
    require(summary.admitted == 2, "summary: 採用件数は2であるべき");
    require(summary.rejected == 3, "summary: 不採用件数は3であるべき");
    require(summary.rejected_by_reason.size() == 2, "summary: 不採用の理由は2種類であるべき");
    require(summary.rejected_by_reason.at("not reachable") == 2, "summary: 到達不可の件数は2であるべき");
    require(summary.rejected_by_reason.at("not relabeled") == 1, "summary: 未再評価の件数は1であるべき");

    const auto empty = summarize_admissions(std::span<const AdmissionDecision>{});
    require(empty.admitted == 0 && empty.rejected == 0 && empty.rejected_by_reason.empty(),
            "summary: 空の一覧は全件数0であるべき");
}

} // namespace

int main() {
    try {
        test_aggregate();
        test_rank();
        test_select_top_k();
        test_hard_dataset_admission();
        test_admission_summary();
    } catch (const std::exception& error) {
        std::cerr << "kadoka_adversarial_position_test: " << error.what() << '\n';
        return 1;
    }
    std::cout << "kadoka_adversarial_position_test: ok\n";
    return 0;
}
