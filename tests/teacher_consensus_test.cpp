#include "kadoka/teacher_consensus/teacher_consensus.hpp"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iostream>
#include <limits>
#include <optional>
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
  "責務": { "next_random": "固定seedの線形合同法で次の擬似乱数を返す" },
  "処理": [
    "1: 状態を線形合同法で更新する",
    "2: 上位32bitを返す"
  ],
  "引数": {
    "state": "乱数状態（呼び出しごとに更新される）"
  },
  "戻り値": {
    "value": "0以上2^32未満の擬似乱数"
  },
  "副作用": { "状態更新": "stateを書き換える" },
  "エラー": {}
}
*/
std::uint32_t next_random(std::uint64_t& state) {
    state = state * 6364136223846793005ULL + 1442695040888963407ULL;
    return static_cast<std::uint32_t>(state >> 32);
}

/*
{
  "責務": { "random_column": "固定seedの擬似乱数で1教師分の入力を作る（尺度・欠損・失敗を含む）" },
  "処理": [
    "1: 尺度を教師の添字から決める（cp・mate・wdlの循環）",
    "2: 1/10の確率で評価全体が失敗した教師を作る",
    "3: 1/6の確率で各候補手の値を欠損にする",
    "4: 尺度ごとの範囲内の値を作る（mateは1000000からの減点）"
  ],
  "引数": {
    "state": "乱数状態（更新される）",
    "teacher_index": "教師の添字（尺度と教師IDに使う）",
    "candidate_count": "候補手数"
  },
  "戻り値": {
    "column": "生成した教師列"
  },
  "副作用": { "状態更新": "stateを書き換える" },
  "エラー": {}
}
*/
TeacherColumn random_column(std::uint64_t& state, const std::size_t teacher_index, const std::size_t candidate_count) {
    const std::string id = "t" + std::to_string(teacher_index);
    const ScaleKind scale = static_cast<ScaleKind>(teacher_index % 3);
    if (next_random(state) % 10 == 0)
        return failed_column(id, candidate_count);

    std::vector<std::optional<double>> values(candidate_count);
    for (std::optional<double>& value : values) {
        const std::uint32_t draw = next_random(state);
        if (draw % 6 == 0)
            continue;
        switch (scale) {
        case ScaleKind::cp:
            value = static_cast<double>(static_cast<int>(next_random(state) % 601) - 300);
            break;
        case ScaleKind::mate:
            value = 1000000.0 - static_cast<double>(next_random(state) % 10);
            break;
        case ScaleKind::wdl:
            value = static_cast<double>(next_random(state) % 101) / 100.0;
            break;
        }
    }
    return column(id, scale, std::move(values));
}

/*
{
  "責務": { "naive_pick": "尺度を混ぜた生平均で候補手を1つ選ぶ（既存の集約方法を避けるための比較用の基準）" },
  "処理": [
    "1: 失敗していない教師の値を候補手ごとに足し、件数で割って平均する",
    "2: 平均が最大の候補手を選ぶ（同数は添字の小さい方）"
  ],
  "引数": {
    "input": "候補手数と教師列"
  },
  "戻り値": {
    "pick": "選ばれた候補手の添字。値が1つも無ければnullopt"
  },
  "副作用": { "なし": "入力を変更しない" },
  "エラー": {},
  "補足": [
    "尺度を混ぜるため、mateの値が他の尺度を支配する。本モジュールとの差を見る基準であり、本番では使わない"
  ]
}
*/
std::optional<std::size_t> naive_pick(const ConsensusInput& input) {
    std::vector<double> sum(input.candidate_count, 0.0);
    std::vector<std::size_t> count(input.candidate_count, 0);
    for (const TeacherColumn& teacher : input.teachers) {
        if (teacher.failed)
            continue;
        for (std::size_t candidate = 0; candidate < input.candidate_count; ++candidate) {
            if (teacher.values[candidate]) {
                sum[candidate] += *teacher.values[candidate];
                ++count[candidate];
            }
        }
    }
    std::optional<std::size_t> best;
    double best_mean = 0.0;
    for (std::size_t candidate = 0; candidate < input.candidate_count; ++candidate) {
        if (count[candidate] == 0)
            continue;
        const double mean = sum[candidate] / static_cast<double>(count[candidate]);
        if (!best || mean > best_mean) {
            best = candidate;
            best_mean = mean;
        }
    }
    return best;
}

/*
{
  "責務": { "test_fixed_seed_comparison": "固定seedの200件で不変条件を確かめ、生平均の基準との差を件数で記録する" },
  "処理": [
    "1: 教師数2から4、候補手数2から5の入力を固定seedで作る",
    "2: 教師順を逆にしても合意候補と合意数が変わらないことを確かめる",
    "3: 順位・regret・合意度の範囲を確かめる",
    "4: 生平均の基準と合意候補が異なる件数を標準出力に記録する"
  ],
  "引数": {},
  "戻り値": {},
  "副作用": { "標準出力": "件数を1行で出力する" },
  "エラー": { "runtime_error": "不変条件が破れたとき" }
}
*/
void test_fixed_seed_comparison() {
    constexpr std::size_t kCases = 200;
    std::uint64_t state = 563;
    std::size_t with_consensus = 0;
    std::size_t naive_mismatch = 0;
    std::size_t total_failed = 0;

    for (std::size_t case_index = 0; case_index < kCases; ++case_index) {
        const std::size_t teacher_count = 2 + next_random(state) % 3;
        const std::size_t candidate_count = 2 + next_random(state) % 4;
        ConsensusInput input{candidate_count, {}};
        for (std::size_t teacher = 0; teacher < teacher_count; ++teacher)
            input.teachers.push_back(random_column(state, teacher, candidate_count));

        const ConsensusReport report = build_teacher_consensus(input);
        require(report.evaluated_teachers + report.failed_teachers == teacher_count,
                "evaluated and failed teachers must cover every teacher");
        total_failed += report.failed_teachers;
        for (const TeacherResult& result : report.teachers) {
            for (std::size_t candidate = 0; candidate < candidate_count; ++candidate) {
                require(result.ranks[candidate].has_value() == result.regrets[candidate].has_value(),
                        "a rank and a regret must be present together");
                if (result.regrets[candidate]) {
                    require(*result.regrets[candidate] >= 0.0, "regret must not be negative");
                    require(*result.ranks[candidate] >= 1 && *result.ranks[candidate] <= candidate_count,
                            "rank must be within the candidate count");
                }
            }
        }
        if (report.agreement) {
            require(report.agreeing_teachers <= report.evaluated_teachers,
                    "agreeing teachers must not exceed evaluated");
            require(*report.agreement >= 0.0 && *report.agreement <= 1.0, "agreement must be within [0, 1]");
        }

        ConsensusInput reversed{candidate_count, {input.teachers.rbegin(), input.teachers.rend()}};
        const ConsensusReport backward = build_teacher_consensus(reversed);
        require(report.consensus_candidate == backward.consensus_candidate,
                "consensus must not depend on teacher order in fixed-seed cases");
        require(report.agreeing_teachers == backward.agreeing_teachers,
                "agreement count must not depend on teacher order in fixed-seed cases");

        if (report.consensus_candidate) {
            ++with_consensus;
            if (naive_pick(input) != report.consensus_candidate)
                ++naive_mismatch;
        }
    }
    require(total_failed > 0, "fixed-seed cases must include failed teachers");
    std::cout << "fixed-seed comparison: cases=" << kCases << " with_consensus=" << with_consensus
              << " naive_mismatch=" << naive_mismatch << " failed_teachers=" << total_failed << '\n';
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
        test_fixed_seed_comparison();
    } catch (const std::exception& error) {
        std::cerr << "teacher_consensus_test failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "teacher_consensus_test passed\n";
    return 0;
}
