#include "kadoka/matsumoto/council.hpp"

#include <cmath>
#include <cstdint>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using namespace kadoka::matsumoto;

/*
{
  "責務": "require: 失敗時に理由を報告する（Release でも評価する）",
  "処理": [ "条件が偽なら runtime_error を送出する" ],
  "引数": { "condition": "期待条件", "message": "失敗理由" },
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "条件が偽なら runtime_error"
}
*/
void require(const bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

/*
{
  "責務": "make_report: 候補手2つと成分1つを持つ答申を作る",
  "処理": [ "首位候補 A と次点 B の評価値を入れる" ],
  "引数": { "a": "候補 A の評価値", "b": "候補 B の評価値" },
  "戻り値": "答申",
  "副作用": "なし",
  "エラー": "なし"
}
*/
EvaluationReport make_report(const double a, const double b) {
    EvaluationReport report;
    report.total_value = a;
    report.candidates = {{"7g7f", a}, {"2g2f", b}};
    report.components = {{EvalComponent::KingSafety, 0.2}};
    report.confidence = 0.8;
    return report;
}

/*
{
  "責務": "make_objection: 根拠ありの成立しうる異議を作る",
  "処理": [ "重大度・信頼度を十分な値にし、根拠の識別子を入れる" ],
  "引数": { "target": "対象成分", "type": "異議の型" },
  "戻り値": "異議",
  "副作用": "なし",
  "エラー": "なし"
}
*/
Objection make_objection(const EvalComponent target, const ObjectionType type = ObjectionType::Overvalued) {
    Objection objection;
    objection.type = type;
    objection.target = target;
    objection.severity = 0.9;
    objection.confidence = 0.9;
    objection.evidence_id = "pv:abc";
    return objection;
}

/*
{
  "責務": "test_judge_accepts_grounded_objection: 根拠と基準を満たす異議だけが採択されることを確かめる",
  "処理": [ "採択・根拠なし・基準未満・重複の4通りを判定する" ],
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "不一致なら runtime_error"
}
*/
void test_judge_accepts_grounded_objection() {
    ObjectionJudge judge(JudgePolicy{});
    const auto grounded = make_objection(EvalComponent::KingSafety);
    require(judge.judge(grounded) == JudgeResult::AcceptObjection, "grounded objection must be accepted");

    auto no_evidence = make_objection(EvalComponent::Mobility);
    no_evidence.evidence_id.clear();
    require(judge.judge(no_evidence) == JudgeResult::RequestMoreEvidence, "no evidence must request more evidence");

    auto weak = make_objection(EvalComponent::Activity);
    weak.severity = 0.1;
    require(judge.judge(weak) == JudgeResult::RejectObjection, "low severity must be rejected");

    require(judge.judge(grounded) == JudgeResult::MergeDuplicate, "same objection must be merged");
}

/*
{
  "責務": "test_invalid_inputs_rejected: 不正な基準・値域の異議を拒否することを確かめる",
  "処理": [ "基準の範囲外・重大度の NaN・空の候補手・成分の重複を渡して例外を確かめる" ],
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "例外が出ない場合は runtime_error"
}
*/
void test_invalid_inputs_rejected() {
    bool rejected_policy = false;
    try {
        JudgePolicy bad;
        bad.min_severity = 1.5;
        ObjectionJudge judge(bad);
    } catch (const std::invalid_argument&) {
        rejected_policy = true;
    }
    require(rejected_policy, "out-of-range policy must be rejected");

    ObjectionJudge judge(JudgePolicy{});
    auto nan_severity = make_objection(EvalComponent::Tempo);
    nan_severity.severity = std::nan("");
    bool rejected_objection = false;
    try {
        (void)judge.judge(nan_severity);
    } catch (const std::invalid_argument&) {
        rejected_objection = true;
    }
    require(rejected_objection, "NaN severity must be rejected");

    EvaluationReport duplicated = make_report(1.0, 0.5);
    duplicated.components.push_back({EvalComponent::KingSafety, 0.1});
    bool rejected_report = false;
    try {
        validate_report(duplicated);
    } catch (const std::invalid_argument&) {
        rejected_report = true;
    }
    require(rejected_report, "duplicated component must be rejected");
}

/*
{
  "責務": "test_recheck_mask_targets_only_accepted: 再評価マスクが成立した異議の成分だけを立てることを確かめる",
  "処理": [ "2成分の異議を1つずつ含めてマスクを作り、ビット位置を確かめる" ],
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "不一致なら runtime_error"
}
*/
void test_recheck_mask_targets_only_accepted() {
    const auto mask =
        make_recheck_mask({make_objection(EvalComponent::KingSafety), make_objection(EvalComponent::Tempo)});
    const std::uint32_t expected = (1u << 1) | (1u << 7);
    require(mask.bits == expected, "mask must contain only the targeted components");
    require(make_recheck_mask({}).bits == 0, "no accepted objection must give an empty mask");
}

/*
{
  "責務": "test_council_reversal_with_reevaluation: 成立した異議で評価器が出し直し、首位が反転することを確かめる",
  "処理": [ "再評価関数が首位を入れ替えた答申を返す場合の結果を確かめる" ],
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "不一致なら runtime_error"
}
*/
void test_council_reversal_with_reevaluation() {
    CouncilConfig config;
    config.max_rounds = 1;
    config.deadline_nodes = 1000;
    int calls = 0;
    const auto reevaluate = [&calls](const EvaluationReport&, const std::vector<Objection>& accepted,
                                     RecheckMask mask) {
        ++calls;
        require(accepted.size() == 1 && mask.bits == (1u << 1), "re-evaluation must receive the targeted mask");
        ReevaluationResult out;
        out.report = make_report(0.2, 0.9);
        out.nodes_used = 100;
        return out;
    };
    const auto result = run_council(make_report(1.0, 0.5), {make_objection(EvalComponent::KingSafety)}, reevaluate,
                                    JudgePolicy{}, config);
    require(calls == 1, "re-evaluation must run once");
    require(result.reversal, "top move must reverse");
    require(result.final_top_move == "2g2f", "final top move must be the revised one");
    require(result.rounds_used == 1 && result.nodes_used == 100, "round and node counts");
    require(result.stop == StopReason::NoAcceptedObjection, "no further objection must stop the council");
}

/*
{
  "責務": "test_council_keeps_initial_without_accepted: 成立した異議が無ければ評価器を呼ばず元の答申を保つことを確かめる",
  "処理": [ "根拠なしの異議だけを渡して結果を確かめる" ],
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "不一致なら runtime_error"
}
*/
void test_council_keeps_initial_without_accepted() {
    auto weak = make_objection(EvalComponent::Mobility);
    weak.evidence_id.clear();
    bool called = false;
    const auto reevaluate = [&called](const EvaluationReport& current, const std::vector<Objection>&, RecheckMask) {
        called = true;
        ReevaluationResult out;
        out.report = current;
        return out;
    };
    const auto result = run_council(make_report(1.0, 0.5), {weak}, reevaluate, JudgePolicy{}, CouncilConfig{});
    require(!called, "re-evaluation must not run without accepted objections");
    require(!result.reversal && result.final_top_move == "7g7f", "initial top move must be kept");
    require(result.stop == StopReason::NoAcceptedObjection && result.rounds_used == 0, "no round must be used");
}

/*
{
  "責務": "test_council_deadline_discards_overbudget_answer: 期限を超えた再評価の答申を採用せず直前の答申を保つことを確かめる",
  "処理": [ "再評価が期限を超えるノードを使う場合の結果を確かめる" ],
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "不一致なら runtime_error"
}
*/
void test_council_deadline_discards_overbudget_answer() {
    CouncilConfig config;
    config.deadline_nodes = 50;
    const auto reevaluate = [](const EvaluationReport&, const std::vector<Objection>&, RecheckMask) {
        ReevaluationResult out;
        out.report = make_report(0.2, 0.9);
        out.nodes_used = 80;
        return out;
    };
    const auto result =
        run_council(make_report(1.0, 0.5), {make_objection(EvalComponent::Control)}, reevaluate, JudgePolicy{}, config);
    require(result.stop == StopReason::Deadline, "over-budget re-evaluation must stop with Deadline");
    require(!result.reversal && result.final_top_move == "7g7f", "over-budget answer must not be adopted");
}

/*
{
  "責務": "test_council_max_rounds_and_invalid_reevaluation: 周回上限の検査と、評価器の空答申の拒否を確かめる",
  "処理": [ "周回上限0の設定を拒否する", "空の候補手を返す再評価を拒否する" ],
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "不一致なら runtime_error"
}
*/
void test_council_max_rounds_and_invalid_reevaluation() {
    CouncilConfig zero_rounds;
    zero_rounds.max_rounds = 0;
    bool rejected_config = false;
    try {
        (void)run_council(
            make_report(1.0, 0.5), {},
            [](const EvaluationReport& c, const std::vector<Objection>&, RecheckMask) {
                ReevaluationResult out;
                out.report = c;
                return out;
            },
            JudgePolicy{}, zero_rounds);
    } catch (const std::invalid_argument&) {
        rejected_config = true;
    }
    require(rejected_config, "max_rounds 0 must be rejected");

    bool rejected_empty = false;
    try {
        (void)run_council(
            make_report(1.0, 0.5), {make_objection(EvalComponent::Promotion)},
            [](const EvaluationReport&, const std::vector<Objection>&, RecheckMask) { return ReevaluationResult{}; },
            JudgePolicy{}, CouncilConfig{});
    } catch (const std::invalid_argument&) {
        rejected_empty = true;
    }
    require(rejected_empty, "empty re-evaluation answer must be rejected");
}

/*
{
  "責務": "test_repeated_objection_does_not_cycle: 同じ異議が繰り返されても再評価は1回で止まり、循環しないことを確かめる（#419 の反論循環）",
  "処理": [ "同一の異議を2件入れ、再評価が1回だけ呼ばれて採択が1件になることを確かめる" ],
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "不一致なら runtime_error"
}
*/
void test_repeated_objection_does_not_cycle() {
    const auto objection = make_objection(EvalComponent::KingSafety);
    int calls = 0;
    const auto result = run_council(
        make_report(1.0, 0.5), {objection, objection},
        [&calls](const EvaluationReport& current, const std::vector<Objection>&, RecheckMask) {
            ++calls;
            ReevaluationResult out;
            out.report = current;
            return out;
        },
        JudgePolicy{}, CouncilConfig{});
    require(calls == 1, "repeated objection must trigger re-evaluation only once");
    require(result.accepted.size() == 1, "repeated objection must be merged, not accepted twice");
    require(result.stop == StopReason::NoAcceptedObjection, "council must stop after the merged objection");
}

/*
{
  "責務": "test_rebuttal_overrules_only_the_rebutted: 退けられた異議だけが取り除かれ、反論の無い異議は残ることを確かめる（#419 の反論1回）",
  "処理": [
    "退けた反論で2件目だけが消えることを確かめる",
    "認める反論では全件が残ることを確かめる",
    "添字の範囲外・同じ異議への2件目・未知の結論を拒否することを確かめる"
  ],
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "不一致なら runtime_error"
}
*/
void test_rebuttal_overrules_only_the_rebutted() {
    const std::vector<Objection> accepted = {make_objection(EvalComponent::KingSafety),
                                             make_objection(EvalComponent::Promotion)};
    const auto after_overrule = apply_rebuttals(accepted, {{1, RebuttalVerdict::Overruled}});
    require(after_overrule.size() == 1, "overruled objection must be removed");
    require(after_overrule[0].target == EvalComponent::KingSafety, "remaining objection must keep its order");

    const auto after_sustain = apply_rebuttals(accepted, {{0, RebuttalVerdict::Sustained}});
    require(after_sustain.size() == 2, "sustained or unrebutted objections must remain");

    bool rejected_index = false;
    try {
        (void)apply_rebuttals(accepted, {{2, RebuttalVerdict::Overruled}});
    } catch (const std::invalid_argument&) {
        rejected_index = true;
    }
    require(rejected_index, "out-of-range rebuttal index must be rejected");

    bool rejected_twice = false;
    try {
        (void)apply_rebuttals(accepted, {{0, RebuttalVerdict::Sustained}, {0, RebuttalVerdict::Overruled}});
    } catch (const std::invalid_argument&) {
        rejected_twice = true;
    }
    require(rejected_twice, "a second rebuttal to the same objection must be rejected");

    bool rejected_verdict = false;
    try {
        (void)apply_rebuttals(accepted, {{0, static_cast<RebuttalVerdict>(9)}});
    } catch (const std::invalid_argument&) {
        rejected_verdict = true;
    }
    require(rejected_verdict, "unknown rebuttal verdict must be rejected");
}

/*
{
  "責務": "test_rebuttal_in_council: 評価器の反論が退けた異議は再評価されず、認めた異議だけが再評価されることを審議の中で確かめる（#419 の反論1回）",
  "処理": [
    "全件を退ける反論では評価器を呼ばず、元の答申と首位手を保つ",
    "全件を認める反論では再評価して反転を記録する"
  ],
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "不一致なら runtime_error"
}
*/
void test_rebuttal_in_council() {
    CouncilConfig config;
    config.max_rounds = 1;
    config.deadline_nodes = 1000;
    int calls = 0;
    const auto reevaluate = [&calls](const EvaluationReport&, const std::vector<Objection>&, RecheckMask) {
        ++calls;
        ReevaluationResult out;
        out.report = make_report(0.2, 0.9);
        out.nodes_used = 100;
        return out;
    };
    const auto overrule_all = [](const EvaluationReport&, const std::vector<Objection>& accepted) {
        std::vector<Rebuttal> rebuttals;
        for (std::size_t i = 0; i < accepted.size(); ++i)
            rebuttals.push_back({i, RebuttalVerdict::Overruled});
        return rebuttals;
    };
    const auto sustain_all = [](const EvaluationReport&, const std::vector<Objection>& accepted) {
        std::vector<Rebuttal> rebuttals;
        for (std::size_t i = 0; i < accepted.size(); ++i)
            rebuttals.push_back({i, RebuttalVerdict::Sustained});
        return rebuttals;
    };
    const std::vector<Objection> objections = {make_objection(EvalComponent::KingSafety)};

    const auto kept =
        run_council_with_rebuttal(make_report(1.0, 0.5), objections, reevaluate, overrule_all, JudgePolicy{}, config);
    require(calls == 0, "an overruled objection must not trigger re-evaluation");
    require(!kept.reversal && kept.final_top_move == "7g7f", "the initial top move must be kept");
    require(kept.rounds_used == 0 && kept.stop == StopReason::NoAcceptedObjection, "overruled council must stop");

    calls = 0;
    const auto revised =
        run_council_with_rebuttal(make_report(1.0, 0.5), objections, reevaluate, sustain_all, JudgePolicy{}, config);
    require(calls == 1, "a sustained objection must be re-evaluated once");
    require(revised.reversal && revised.final_top_move == "2g2f", "a sustained objection may reverse the top move");
    require(revised.rounds_used == 1, "a sustained objection must count one round");
}

} // namespace

int main() {
    try {
        test_judge_accepts_grounded_objection();
        test_invalid_inputs_rejected();
        test_recheck_mask_targets_only_accepted();
        test_council_reversal_with_reevaluation();
        test_council_keeps_initial_without_accepted();
        test_council_deadline_discards_overbudget_answer();
        test_council_max_rounds_and_invalid_reevaluation();
        test_repeated_objection_does_not_cycle();
        test_rebuttal_overrules_only_the_rebutted();
        test_rebuttal_in_council();
    } catch (const std::exception& error) {
        std::cerr << "matsumoto_council_test failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "matsumoto_council_test passed\n";
    return 0;
}
