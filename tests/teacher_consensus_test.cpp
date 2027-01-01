#include "kadoka/teacher_consensus/teacher_consensus.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iostream>
#include <limits>
#include <optional>
#include <random>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using kadoka::teacher_consensus::build_teacher_consensus;
using kadoka::teacher_consensus::ConsensusInput;
using kadoka::teacher_consensus::ConsensusReport;
using kadoka::teacher_consensus::ScaleKind;
using kadoka::teacher_consensus::TeacherColumn;
using kadoka::teacher_consensus::TeacherResult;

/*
{
  "責務": { "require": "回帰条件が偽なら失敗理由を付けて例外を送出する" },
  "処理": [ "1: 条件が偽なら runtime_error を送出する" ],
  "引数": {
    "condition": "期待する条件",
    "message": "失敗理由"
  },
  "戻り値": {},
  "エラー": { "runtime_error": "条件が偽のとき" }
}
*/
void require(const bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

/*
{
  "責務": { "near": "2つの浮動小数が許容誤差内で等しいかを判定する" },
  "引数": {
    "lhs": "比較値",
    "rhs": "比較値"
  },
  "戻り値": { "same": "許容誤差内ならtrue" }
}
*/
bool near(const double lhs, const double rhs) {
    return std::abs(lhs - rhs) < 1e-9;
}

/*
{
  "責務": { "column": "教師列を作る" },
  "引数": {
    "id": "教師ID",
    "scale": "尺度",
    "values": "候補手ごとの評価値（nullopt は欠損）"
  },
  "戻り値": { "column": "作った教師列" },
  "エラー": {}
}
*/
TeacherColumn column(const std::string& id, const ScaleKind scale, std::vector<std::optional<double>> values) {
    TeacherColumn result;
    result.teacher_id = id;
    result.scale = scale;
    result.values = std::move(values);
    return result;
}

/*
{
  "責務": { "failed_column": "評価全体が失敗した教師列を作る" },
  "引数": {
    "id": "教師ID",
    "candidate_count": "候補手数"
  },
  "戻り値": { "column": "全候補が欠損の失敗教師" },
  "エラー": {}
}
*/
TeacherColumn failed_column(const std::string& id, const std::size_t candidate_count) {
    TeacherColumn result = column(id, ScaleKind::cp, std::vector<std::optional<double>>(candidate_count));
    result.failed = true;
    return result;
}

/*
{
  "責務": { "find_result": "教師IDで結果を探す" },
  "引数": {
    "report": "合意の結果",
    "id": "教師ID"
  },
  "戻り値": { "result": "見つかった結果。無ければ失敗" },
  "エラー": { "runtime_error": "IDが無いとき" }
}
*/
const TeacherResult& find_result(const ConsensusReport& report, const std::string& id) {
    for (const TeacherResult& result : report.teachers) {
        if (result.teacher_id == id)
            return result;
    }
    throw std::runtime_error("teacher result not found: " + id);
}

/*
{
  "責務": { "expect_throws": "入力が invalid_argument で拒否されることを確かめる" },
  "引数": {
    "input": "拒否されるべき入力",
    "label": "失敗時の説明"
  },
  "戻り値": {},
  "エラー": { "runtime_error": "拒否されなかったとき" }
}
*/
void expect_throws(const ConsensusInput& input, const std::string& label) {
    try {
        (void)build_teacher_consensus(input);
    } catch (const std::invalid_argument&) {
        return;
    }
    throw std::runtime_error("expected invalid_argument: " + label);
}

/*
{
  "責務": { "test_cp_ranks_and_regret": "cpの同点を同順位にし、最良値からの差をregretとして記録する" },
  "引数": {},
  "戻り値": {},
  "エラー": { "runtime_error": "期待と異なるとき" }
}
*/
void test_cp_ranks_and_regret() {
    ConsensusInput input{3, {column("a", ScaleKind::cp, {100.0, 50.0, 100.0})}};
    const ConsensusReport report = build_teacher_consensus(input);
    const TeacherResult& result = find_result(report, "a");
    require(result.ranks[0] == 1 && result.ranks[2] == 1, "tied best candidates must share rank 1");
    require(result.ranks[1] == 3, "the lower candidate must rank 3 after two better values");
    require(near(*result.regrets[1], 50.0) && near(*result.regrets[0], 0.0), "regret must be best minus value");
    require(result.top_candidates.size() == 2, "both tied candidates must be top candidates");
}

/*
{
  "責務": { "test_mate_scale_is_not_averaged": "詰みの尺度をcpと混ぜず、教師内の順位だけで比べる" },
  "引数": {},
  "戻り値": {},
  "エラー": { "runtime_error": "期待と異なるとき" }
}
*/
void test_mate_scale_is_not_averaged() {
    const double mate_base = 1000000.0;
    ConsensusInput input{
        2,
        {column("mate", ScaleKind::mate, {mate_base - 3.0, mate_base - 1.0}),
         column("cp", ScaleKind::cp, {300.0, 120.0})},
    };
    const ConsensusReport report = build_teacher_consensus(input);
    require(find_result(report, "mate").ranks[1] == 1, "mate scale must rank larger value first");
    require(near(*find_result(report, "mate").regrets[0], 2.0), "mate regret must stay in the mate unit");
    require(near(*find_result(report, "cp").regrets[1], 180.0), "cp regret must stay in the cp unit");
}

/*
{
  "責務": { "test_missing_and_failed_are_distinct": "評価欠損と教師失敗を0埋めせず区別する" },
  "引数": {},
  "戻り値": {},
  "エラー": { "runtime_error": "期待と異なるとき" }
}
*/
void test_missing_and_failed_are_distinct() {
    ConsensusInput input{
        2,
        {column("ok", ScaleKind::cp, {10.0, std::nullopt}), failed_column("down", 2)},
    };
    const ConsensusReport report = build_teacher_consensus(input);
    const TeacherResult& ok = find_result(report, "ok");
    require(!ok.ranks[1].has_value() && !ok.regrets[1].has_value(), "a missing value must not be zero-filled");
    require(!find_result(report, "down").ranks[0].has_value(), "a failed teacher must have no ranks");
    require(report.evaluated_teachers == 1 && report.failed_teachers == 1,
            "failed teachers must not count as evaluated");
    require(report.agreement.has_value() && near(*report.agreement, 1.0),
            "only evaluated teachers form the denominator");
}

/*
{
  "責務": { "test_agreement_and_tie_break": "1位集合の多数決で合意候補を選び、同数は添字の小さい方にする" },
  "引数": {},
  "戻り値": {},
  "エラー": { "runtime_error": "期待と異なるとき" }
}
*/
void test_agreement_and_tie_break() {
    ConsensusInput input{
        3,
        {column("t1", ScaleKind::cp, {1.0, 5.0, 0.0}), column("t2", ScaleKind::cp, {5.0, 1.0, 0.0}),
         column("t3", ScaleKind::cp, {0.0, 9.0, 1.0})},
    };
    const ConsensusReport report = build_teacher_consensus(input);
    require(report.consensus_candidate == std::optional<std::size_t>{1}, "candidate 1 has the most top votes");
    require(report.agreeing_teachers == 2, "two teachers put candidate 1 first");
    require(near(*report.agreement, 2.0 / 3.0), "agreement must be agreeing over evaluated teachers");

    ConsensusInput tie{2, {column("x", ScaleKind::cp, {1.0, 0.0}), column("y", ScaleKind::cp, {0.0, 1.0})}};
    const ConsensusReport tie_report = build_teacher_consensus(tie);
    require(tie_report.consensus_candidate == std::optional<std::size_t>{0}, "equal votes must pick the lower index");
}

/*
{
  "責務": { "test_teacher_order_is_irrelevant": "教師の並び順を入れ替えても順位・regret・合意が変わらない" },
  "引数": {},
  "戻り値": {},
  "エラー": { "runtime_error": "期待と異なるとき" }
}
*/
void test_teacher_order_is_irrelevant() {
    const std::vector<TeacherColumn> columns{
        column("p", ScaleKind::cp, {2.0, 7.0, 7.0}),
        column("q", ScaleKind::wdl, {0.2, 0.6, 0.5}),
        column("r", ScaleKind::mate, {std::nullopt, 4.0, 1.0}),
    };
    std::vector<TeacherColumn> reversed(columns.rbegin(), columns.rend());
    const ConsensusReport forward = build_teacher_consensus(ConsensusInput{3, columns});
    const ConsensusReport backward = build_teacher_consensus(ConsensusInput{3, reversed});
    require(forward.consensus_candidate == backward.consensus_candidate, "consensus must not depend on order");
    require(forward.agreeing_teachers == backward.agreeing_teachers, "agreement must not depend on order");
    for (const TeacherResult& result : forward.teachers) {
        const TeacherResult& other = find_result(backward, result.teacher_id);
        require(result.ranks == other.ranks, "ranks must not depend on teacher order");
        require(result.top_candidates == other.top_candidates, "top candidates must not depend on teacher order");
    }
}

/*
{
  "責務": { "test_no_evaluable_teacher": "評価できる教師が無いときは合意候補と合意度を持たない" },
  "引数": {},
  "戻り値": {},
  "エラー": { "runtime_error": "期待と異なるとき" }
}
*/
void test_no_evaluable_teacher() {
    const ConsensusReport all_failed = build_teacher_consensus(ConsensusInput{2, {failed_column("f", 2)}});
    require(!all_failed.consensus_candidate.has_value() && !all_failed.agreement.has_value(),
            "all failed teachers must give no consensus");
    const ConsensusReport all_missing =
        build_teacher_consensus(ConsensusInput{2, {column("m", ScaleKind::cp, {std::nullopt, std::nullopt})}});
    require(!all_missing.consensus_candidate.has_value(), "all missing values must give no consensus");
}

/*
{
  "責務": { "test_invalid_inputs": "契約違反の入力を invalid_argument で拒否する" },
  "引数": {},
  "戻り値": {},
  "エラー": { "runtime_error": "拒否されないとき" }
}
*/
void test_invalid_inputs() {
    const double nan = std::numeric_limits<double>::quiet_NaN();
    expect_throws(ConsensusInput{0, {column("a", ScaleKind::cp, {})}}, "zero candidates");
    expect_throws(ConsensusInput{2, {}}, "no teachers");
    expect_throws(ConsensusInput{2, {column("", ScaleKind::cp, {1.0, 2.0})}}, "empty teacher id");
    expect_throws(ConsensusInput{2, {column("a", ScaleKind::cp, {1.0, 2.0}), column("a", ScaleKind::cp, {1.0, 2.0})}},
                  "duplicate teacher id");
    expect_throws(ConsensusInput{2, {column("a", ScaleKind::cp, {1.0})}}, "length mismatch");
    expect_throws(ConsensusInput{2, {column("a", ScaleKind::cp, {nan, 2.0})}}, "non-finite value");
    expect_throws(ConsensusInput{2, {column("a", ScaleKind::wdl, {1.2, 0.5})}}, "wdl out of range");
    TeacherColumn failed_with_value = failed_column("f", 2);
    failed_with_value.values[0] = 1.0;
    expect_throws(ConsensusInput{2, {failed_with_value}}, "failed teacher with a value");
}

/*
{
  "責務": { "random_column": "乱数で1教師分の列を作り、欠損と失敗・同点を含める（Issue #563）" },
  "処理": [
    "1: 10分の1の確率で教師全体を失敗にし、失敗でなければ値を作る",
    "2: 各値は10分の1の確率で欠損にし、残りは同点が出やすい小さな整数・WDL刻み・詰み尺度から選ぶ"
  ],
  "引数": {
    "rng": "固定seedの乱数生成器",
    "id": "教師ID",
    "candidate_count": "候補手数"
  },
  "戻り値": { "column": "生成した教師列" },
  "副作用": { "rng": "乱数の状態を進める" },
  "エラー": {}
}
*/
TeacherColumn random_column(std::mt19937& rng, const std::string& id, const std::size_t candidate_count) {
    if (rng() % 10 == 0)
        return failed_column(id, candidate_count);

    const std::uint32_t pick = rng() % 3;
    const ScaleKind scale = pick == 0 ? ScaleKind::cp : (pick == 1 ? ScaleKind::wdl : ScaleKind::mate);
    std::vector<std::optional<double>> values(candidate_count);
    for (std::optional<double>& value : values) {
        if (rng() % 10 == 0)
            continue;
        switch (scale) {
        case ScaleKind::cp:
            value = static_cast<double>(static_cast<int>(rng() % 7) - 3) * 50.0;
            break;
        case ScaleKind::wdl:
            value = static_cast<double>(rng() % 5) * 0.25;
            break;
        case ScaleKind::mate:
            value = 1000000.0 - static_cast<double>(rng() % 4);
            break;
        }
    }
    return column(id, scale, std::move(values));
}

/*
{
  "責務": { "reference_consensus": "全比較の素朴な参照実装で順位・regret・1位集合・合意を求める（照合用）" },
  "処理": [
    "1: 失敗教師と全欠損の教師は順位を持たない",
    "2: 各候補の順位を、同じ教師内で自分より大きい値の数+1として求める",
    "3: 1位集合の票を数え、最多票（同数は添字の小さい方）を合意候補とする"
  ],
  "引数": {
    "input": "照合する入力"
  },
  "戻り値": { "report": "参照実装の結果（本実装と同じ形）" },
  "副作用": { "なし": "入力を変更しない" },
  "エラー": {}
}
*/
ConsensusReport reference_consensus(const ConsensusInput& input) {
    ConsensusReport report;
    std::vector<std::size_t> votes(input.candidate_count, 0);
    for (const TeacherColumn& column_value : input.teachers) {
        TeacherResult result;
        result.teacher_id = column_value.teacher_id;
        result.scale = column_value.scale;
        result.failed = column_value.failed;
        result.ranks.assign(input.candidate_count, std::nullopt);
        result.regrets.assign(input.candidate_count, std::nullopt);
        if (column_value.failed) {
            ++report.failed_teachers;
        } else {
            ++report.evaluated_teachers;
            std::optional<double> best;
            for (const std::optional<double>& value : column_value.values) {
                if (value && (!best || *value > *best))
                    best = value;
            }
            for (std::size_t candidate = 0; candidate < input.candidate_count && best; ++candidate) {
                const std::optional<double>& value = column_value.values[candidate];
                if (!value)
                    continue;
                std::size_t greater = 0;
                for (const std::optional<double>& other : column_value.values) {
                    if (other && *other > *value)
                        ++greater;
                }
                result.ranks[candidate] = greater + 1;
                result.regrets[candidate] = *best - *value;
                if (greater == 0) {
                    result.top_candidates.push_back(candidate);
                    ++votes[candidate];
                }
            }
        }
        report.teachers.push_back(result);
    }

    std::size_t best_votes = 0;
    for (std::size_t candidate = 0; candidate < input.candidate_count; ++candidate) {
        if (votes[candidate] > best_votes) {
            best_votes = votes[candidate];
            report.consensus_candidate = candidate;
        }
    }
    if (report.consensus_candidate) {
        for (const TeacherResult& result : report.teachers) {
            if (!result.failed && std::find(result.top_candidates.begin(), result.top_candidates.end(),
                                            *report.consensus_candidate) != result.top_candidates.end())
                ++report.agreeing_teachers;
        }
        report.agreement =
            static_cast<double>(report.agreeing_teachers) / static_cast<double>(report.evaluated_teachers);
    }
    return report;
}

/*
{
  "責務": { "test_fixed_seed_matches_reference": "固定seed 563 の乱数入力で本実装を参照実装と照合し、教師順を逆にしても結果が変わらないことを確かめる" },
  "処理": [
    "1: 乱数で教師数1-5・候補数1-6の入力を500件作る",
    "2: 各入力の教師内順位・regret・1位集合・合意候補・合意度を参照実装と照合する",
    "3: 教師順を逆にした入力で、教師IDごとの順位・1位集合・合意が変わらないことを確かめる",
    "4: 件数と合意の集計を標準出力へ1行で記録する"
  ],
  "引数": {},
  "戻り値": {},
  "副作用": { "標準出力": "件数と合意の集計を1行表示する" },
  "エラー": { "runtime_error": "照合または順序入替の結果が一致しないとき" }
}
*/
void test_fixed_seed_matches_reference() {
    std::mt19937 rng(563u);
    std::size_t with_consensus = 0;
    std::size_t agreeing_sum = 0;
    std::size_t evaluated_sum = 0;
    for (std::size_t trial = 0; trial < 500; ++trial) {
        const std::size_t candidate_count = 1 + rng() % 6;
        const std::size_t teacher_count = 1 + rng() % 5;
        ConsensusInput input{candidate_count, {}};
        for (std::size_t index = 0; index < teacher_count; ++index)
            input.teachers.push_back(random_column(rng, "t" + std::to_string(index), candidate_count));

        const ConsensusReport actual = build_teacher_consensus(input);
        const ConsensusReport expected = reference_consensus(input);
        require(actual.consensus_candidate == expected.consensus_candidate, "consensus candidate must match reference");
        require(actual.evaluated_teachers == expected.evaluated_teachers &&
                    actual.failed_teachers == expected.failed_teachers &&
                    actual.agreeing_teachers == expected.agreeing_teachers,
                "teacher counts must match reference");
        require(actual.agreement.has_value() == expected.agreement.has_value() &&
                    (!actual.agreement || near(*actual.agreement, *expected.agreement)),
                "agreement must match reference");
        for (std::size_t index = 0; index < teacher_count; ++index) {
            const TeacherResult& got = actual.teachers[index];
            const TeacherResult& want = expected.teachers[index];
            require(got.ranks == want.ranks, "ranks must match reference");
            require(got.top_candidates == want.top_candidates, "top candidates must match reference");
            for (std::size_t candidate = 0; candidate < candidate_count; ++candidate) {
                require(got.regrets[candidate].has_value() == want.regrets[candidate].has_value(),
                        "regret presence must match reference");
                require(!got.regrets[candidate] || near(*got.regrets[candidate], *want.regrets[candidate]),
                        "regret must match reference");
            }
        }

        ConsensusInput reversed{candidate_count, {input.teachers.rbegin(), input.teachers.rend()}};
        const ConsensusReport swapped = build_teacher_consensus(reversed);
        require(swapped.consensus_candidate == actual.consensus_candidate,
                "consensus must not depend on teacher order (fixed seed)");
        require(swapped.agreeing_teachers == actual.agreeing_teachers,
                "agreement count must not depend on teacher order (fixed seed)");
        for (const TeacherResult& result : actual.teachers) {
            require(find_result(swapped, result.teacher_id).ranks == result.ranks,
                    "ranks must not depend on teacher order (fixed seed)");
        }

        if (actual.consensus_candidate)
            ++with_consensus;
        agreeing_sum += actual.agreeing_teachers;
        evaluated_sum += actual.evaluated_teachers;
    }
    std::cout << "teacher_consensus fixed seed 563: cases=500 with_consensus=" << with_consensus
              << " agreeing_sum=" << agreeing_sum << " evaluated_sum=" << evaluated_sum << '\n';
}

} // namespace

/*
{
  "責務": { "main": "教師合意の全fixtureを実行し、失敗時は非0で終了する" },
  "引数": {},
  "戻り値": { "exit_code": "全て通れば0" },
  "エラー": { "runtime_error": "fixtureが期待と異なるとき（main内で捕捉して終了コードにする）" }
}
*/
int main() {
    try {
        test_cp_ranks_and_regret();
        test_mate_scale_is_not_averaged();
        test_missing_and_failed_are_distinct();
        test_agreement_and_tie_break();
        test_teacher_order_is_irrelevant();
        test_no_evaluable_teacher();
        test_invalid_inputs();
        test_fixed_seed_matches_reference();
    } catch (const std::exception& error) {
        std::cerr << "teacher_consensus_test failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "teacher_consensus_test passed\n";
    return 0;
}
