#include "kadoka/court/court.hpp"

#include <cstdint>
#include <functional>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace court = kadoka::court;

/*
{
  "責務": { "check": "条件がfalseならテストを失敗させる" },
  "引数": { "condition": "検証条件", "message": "失敗理由" },
  "戻り値": {},
  "エラー": { "std::runtime_error": "条件を満たさない" }
}
*/
void check(const bool condition, const char* message) {
    if (!condition)
        throw std::runtime_error(message);
}

/*
{
  "責務": { "expect_throw": "関数が指定した例外を送出することを検証する" },
  "処理": ["1: 関数を実行し、例外型を確認する"],
  "引数": { "body": "検証する処理", "message": "失敗理由" },
  "戻り値": {},
  "エラー": { "std::runtime_error": "指定した例外が出ない、または別の例外が出た" }
}
*/
template <typename Exception> void expect_throw(const std::function<void()>& body, const char* message) {
    try {
        body();
    } catch (const Exception&) {
        return;
    }
    throw std::runtime_error(message);
}

/* 作業者の台本。提出順に候補を返し、台本を超えたら最後の候補を繰り返す */
class ScriptedWorker final : public court::WorkerRole {
  public:
    /* 台本 */
    std::vector<court::Candidate> script;

    /*
    {
      "責務": { "identity": "テスト用の作業者の identity を返す" },
      "戻り値": { "identity": "作業者の identity" }
    }
    */
    [[nodiscard]] court::RoleIdentity identity() const override {
        return court::RoleIdentity{court::Role::worker, "worker", "w1", "ckpt-worker"};
    }

    /*
    {
      "責務": { "propose": "台本から次の候補を返す" },
      "引数": { "position_key": "局面", "attempt": "提出番号", "rejected": "除外手" },
      "戻り値": { "candidate": "台本上の候補" }
    }
    */
    [[nodiscard]] court::Candidate propose(const std::string&, const std::size_t attempt,
                                           const std::vector<std::string>&) const override {
        return script[attempt < script.size() ? attempt : script.size() - 1];
    }
};

/* 説明者。関数で応答を決める */
class ScriptedExplainer final : public court::ExplainerRole {
  public:
    /* 説明の応答 */
    std::function<court::Explanation(const court::Candidate&, std::size_t)> respond;

    /*
    {
      "責務": { "identity": "テスト用の説明者の identity を返す" },
      "戻り値": { "identity": "説明者の identity" }
    }
    */
    [[nodiscard]] court::RoleIdentity identity() const override {
        return court::RoleIdentity{court::Role::explainer, "explainer", "e1", "ckpt-explainer"};
    }

    /*
    {
      "責務": { "explain": "設定された応答を返す" },
      "引数": { "position_key": "局面", "candidate": "候補", "revision": "提出番号" },
      "戻り値": { "explanation": "根拠" }
    }
    */
    [[nodiscard]] court::Explanation explain(const std::string&, const court::Candidate& candidate,
                                             const std::size_t revision) const override {
        return respond(candidate, revision);
    }
};

/* 評価者。関数で異議を決める */
class ScriptedCritic final : public court::CriticRole {
  public:
    /* 識別子 */
    std::string id = "c1";
    /* 異議の応答 */
    std::function<std::vector<court::Objection>(const court::Candidate&, const court::Explanation&)> respond;

    /*
    {
      "責務": { "identity": "テスト用の評価者の identity を返す" },
      "戻り値": { "identity": "評価者の identity" }
    }
    */
    [[nodiscard]] court::RoleIdentity identity() const override {
        return court::RoleIdentity{court::Role::critic, id, "v1", "ckpt-" + id};
    }

    /*
    {
      "責務": { "cross_examine": "設定された異議を返す" },
      "引数": { "position_key": "局面", "candidate": "候補", "explanation": "説明" },
      "戻り値": { "objections": "異議の一覧" }
    }
    */
    [[nodiscard]] std::vector<court::Objection> cross_examine(const std::string&, const court::Candidate& candidate,
                                                              const court::Explanation& explanation) const override {
        return respond(candidate, explanation);
    }
};

/* 主張の検証器。関数で判定を決める */
class ScriptedClaims final : public court::ClaimVerifier {
  public:
    /* 判定 */
    std::function<court::ClaimStatus(const court::Claim&)> judge;

    /*
    {
      "責務": { "verify": "設定された判定を返す" },
      "引数": { "position_key": "局面", "claim": "主張" },
      "戻り値": { "status": "判定" }
    }
    */
    [[nodiscard]] court::ClaimStatus verify(const std::string&, const court::Claim& claim) const override {
        return judge(claim);
    }
};

/* 反証の再生器。関数で結果を決める */
class ScriptedReplay final : public court::RefutationVerifier {
  public:
    /* 再生結果 */
    std::function<court::RefutationStatus(const court::Candidate&, const court::Objection&)> outcome;

    /*
    {
      "責務": { "replay": "設定された再生結果を返す" },
      "引数": { "position_key": "局面", "candidate": "候補", "objection": "異議" },
      "戻り値": { "status": "再生結果" }
    }
    */
    [[nodiscard]] court::RefutationStatus replay(const std::string&, const court::Candidate& candidate,
                                                 const court::Objection& objection) const override {
        return outcome(candidate, objection);
    }
};

/*
{
  "責務": { "make_claim": "証拠参照付きの主張を作る" },
  "引数": { "id": "主張の識別子" },
  "戻り値": { "claim": "主張" }
}
*/
court::Claim make_claim(const std::string& id) {
    return court::Claim{id, "statement " + id, "pv-" + id};
}

/*
{
  "責務": { "make_candidate": "候補手を作る" },
  "引数": { "move": "手", "confidence": "確信度" },
  "戻り値": { "candidate": "候補" }
}
*/
court::Candidate make_candidate(const std::string& move, const double confidence) {
    return court::Candidate{move, confidence, {}};
}

/*
{
  "責務": { "distinct_script": "同じ手を重複させない4候補の台本を作る" },
  "戻り値": { "script": "確信度が降順の4候補" }
}
*/
std::vector<court::Candidate> distinct_script() {
    return {make_candidate("7g7f", 0.9), make_candidate("2g2f", 0.8), make_candidate("6i7h", 0.7),
            make_candidate("3g3f", 0.6)};
}

/*
{
  "責務": { "Fixture": "審理テストの役割と検証器をまとめて保持する" },
  "フィールド": {
    "worker": "作業者の台本",
    "explainer": "説明者",
    "critic": "評価者",
    "claims": "主張の検証器",
    "replay": "反証の再生器"
  }
}
*/
struct Fixture {
    ScriptedWorker worker;
    ScriptedExplainer explainer;
    ScriptedCritic critic;
    ScriptedClaims claims;
    ScriptedReplay replay;

    /*
    {
      "責務": { "Fixture": "既定で全てを良い応答にする" }
    }
    */
    Fixture() {
        worker.script = {make_candidate("7g7f", 0.9)};
        explainer.respond = [](const court::Candidate&, std::size_t) {
            return court::Explanation{court::ExplanationRepresentation::pv_variation, true, {make_claim("c1")}};
        };
        critic.respond = [](const court::Candidate&, const court::Explanation&) {
            return std::vector<court::Objection>{};
        };
        claims.judge = [](const court::Claim&) { return court::ClaimStatus::verified; };
        replay.outcome = [](const court::Candidate&, const court::Objection&) {
            return court::RefutationStatus::unproven;
        };
    }

    /*
    {
      "責務": { "request": "既定の役割で審理の入力を作る" },
      "引数": { "deadline_ms": "予算", "importance": "重要度" },
      "戻り値": { "request": "審理の入力" }
    }
    */
    [[nodiscard]] court::CourtRequest request(const std::uint64_t deadline_ms, const double importance) const {
        court::CourtRequest value;
        value.position_key = "sfen-test";
        value.worker = &worker;
        value.explainer = &explainer;
        value.critic = &critic;
        value.claim_verifier = &claims;
        value.refutation_verifier = &replay;
        value.deadline_ms = deadline_ms;
        value.importance = importance;
        value.legal_fallback_move = "2g2f";
        return value;
    }
};

/* 既定の設定と論理時間コスト */
const court::CourtSettings kSettings{};
const court::CourtCosts kCosts{};

/*
{
  "責務": { "test_tier_selection": "残り時間と重要度による審理の深さの切替を検証する" },
  "処理": ["1: 境界値で各 tier が選ばれることを確認する"],
  "戻り値": {}
}
*/
void test_tier_selection() {
    check(court::select_tier(100, 0.9, kSettings) == court::CourtTier::summary_judgment,
          "short remaining time must select summary judgment");
    check(court::select_tier(10000, 0.1, kSettings) == court::CourtTier::one_hearing,
          "low importance must select one hearing");
    check(court::select_tier(10000, 0.9, kSettings) == court::CourtTier::full_trial,
          "enough time and importance must select full trial");
    check(court::select_tier(2000, 0.9, kSettings) == court::CourtTier::one_hearing,
          "insufficient time for full trial must select one hearing");
    expect_throw<std::invalid_argument>([] { static_cast<void>(court::select_tier(1, 1.5, kSettings)); },
                                        "importance outside [0, 1] must be rejected");
}

/*
{
  "責務": { "test_quadrant": "4象限の分類を検証する" },
  "戻り値": {}
}
*/
void test_quadrant() {
    check(court::classify_quadrant(true, true) == court::Quadrant::correct_move_correct_reason,
          "correct move with supported reason");
    check(court::classify_quadrant(true, false) == court::Quadrant::correct_move_wrong_reason,
          "correct move with contradicted reason must not be a bad move");
    check(court::classify_quadrant(false, true) == court::Quadrant::wrong_move_persuasive_reason,
          "wrong move with persuasive reason");
    check(court::classify_quadrant(false, false) == court::Quadrant::wrong_move_obviously_wrong_reason,
          "wrong move with obviously wrong reason");
}

/*
{
  "責務": { "test_accept_without_objection": "異議と差戻しが無ければ ACCEPT で記録が残ることを検証する" },
  "戻り値": {}
}
*/
void test_accept_without_objection() {
    Fixture fixture;
    const court::Court court(kSettings, kCosts);
    const court::CourtResult result = court.judge(fixture.request(10000, 0.9));
    check(result.verdict == court::Verdict::accept, "clean hearing must accept");
    check(result.move == "7g7f", "accepted move must be the worker candidate");
    check(result.record.roles.size() == 3, "all role identities must be recorded");
    check(result.record.compute_ms > 0, "virtual compute must be recorded");
    check(result.record.remands.empty(), "no remand must be recorded");
}

/*
{
  "責務": { "test_explanation_remand": "説明できない手が捏造されず、説明者だけ差し戻されることを検証する" },
  "戻り値": {}
}
*/
void test_explanation_remand() {
    Fixture fixture;
    /* 初回は説明できず、再提出で説明が成立する */
    fixture.explainer.respond = [](const court::Candidate&, const std::size_t revision) {
        if (revision == 0)
            return court::Explanation{court::ExplanationRepresentation::structured_claims, false, {}};
        return court::Explanation{court::ExplanationRepresentation::pv_variation, true, {make_claim("c1")}};
    };
    const court::Court court(kSettings, kCosts);
    const court::CourtResult result = court.judge(fixture.request(10000, 0.9));
    check(result.verdict == court::Verdict::accept, "explanation remand must allow a revised explanation");
    check(result.record.remands.size() == 1, "one explanation remand must be recorded");
    check(result.record.remands[0].kind == court::Verdict::explanation_remand, "remand must be an explanation remand");
    check(result.record.remands[0].target == court::RemandTarget::explainer, "explanation remand target is explainer");
}

/*
{
  "責務": { "test_unexplainable_move_not_fabricated": "説明が成立しない手は採用されず、判決は ESCALATE になることを検証する" },
  "戻り値": {}
}
*/
void test_unexplainable_move_not_fabricated() {
    Fixture fixture;
    fixture.worker.script = distinct_script();
    fixture.explainer.respond = [](const court::Candidate&, std::size_t) {
        return court::Explanation{court::ExplanationRepresentation::latent_rationale, false, {}};
    };
    const court::Court court(kSettings, kCosts);
    const court::CourtResult result = court.judge(fixture.request(100000, 0.9));
    check(result.verdict == court::Verdict::escalate, "unexplainable moves must not be accepted");
    check(result.move.empty(), "escalate must not return a move");
    check(!result.record.remands.empty(), "remands must be recorded");
}

/*
{
  "責務": { "test_refuted_claim_remands_explanation": "矛盾する主張は説明差戻しとなり、手は棄却されないことを検証する" },
  "戻り値": {}
}
*/
void test_refuted_claim_remands_explanation() {
    Fixture fixture;
    fixture.claims.judge = [](const court::Claim& claim) {
        return claim.claim_id == "bad" ? court::ClaimStatus::refuted : court::ClaimStatus::verified;
    };
    fixture.explainer.respond = [](const court::Candidate&, const std::size_t revision) {
        if (revision == 0)
            return court::Explanation{
                court::ExplanationRepresentation::structured_claims, true, {make_claim("c1"), make_claim("bad")}};
        return court::Explanation{court::ExplanationRepresentation::structured_claims, true, {make_claim("c1")}};
    };
    const court::Court court(kSettings, kCosts);
    const court::CourtResult result = court.judge(fixture.request(10000, 0.9));
    check(result.verdict == court::Verdict::accept, "revised explanation without refuted claim must accept");
    check(result.record.remands.size() == 1 && result.record.remands[0].kind == court::Verdict::explanation_remand,
          "refuted claim must cause explanation remand");
}

/*
{
  "責務": { "test_move_remand_by_proven_refutation": "盤面反証が成立した手は Worker へ差し戻され、次候補が採用されることを検証する" },
  "戻り値": {}
}
*/
void test_move_remand_by_proven_refutation() {
    Fixture fixture;
    fixture.worker.script = {make_candidate("7g7f", 0.9), make_candidate("2g2f", 0.8)};
    fixture.critic.respond = [](const court::Candidate& candidate, const court::Explanation&) {
        if (candidate.move == "7g7f")
            return std::vector<court::Objection>{
                court::Objection{"o1", court::ObjectionKind::tactical_refutation, "", "8h2b+ 7i2b"}};
        return std::vector<court::Objection>{};
    };
    fixture.replay.outcome = [](const court::Candidate& candidate, const court::Objection&) {
        return candidate.move == "7g7f" ? court::RefutationStatus::proven : court::RefutationStatus::unproven;
    };
    const court::Court court(kSettings, kCosts);
    const court::CourtResult result = court.judge(fixture.request(100000, 0.9));
    check(result.verdict == court::Verdict::accept, "second candidate must be accepted");
    check(result.move == "2g2f", "accepted move must be the second candidate");
    check(result.record.remands.size() == 1 && result.record.remands[0].kind == court::Verdict::move_remand,
          "move remand must be recorded distinctly");
    check(result.record.remands[0].target == court::RemandTarget::worker, "move remand target is worker");
}

/*
{
  "責務": { "test_one_refutation_beats_votes": "多数の異議が同意しても、反証1件で棄却されることを検証する" },
  "戻り値": {}
}
*/
void test_one_refutation_beats_votes() {
    Fixture fixture;
    fixture.worker.script = distinct_script();
    fixture.critic.respond = [](const court::Candidate&, const court::Explanation&) {
        std::vector<court::Objection> objections;
        for (int i = 0; i < 5; ++i)
            objections.push_back(
                court::Objection{"weak" + std::to_string(i), court::ObjectionKind::overconfidence, "", ""});
        objections.push_back(court::Objection{"mate", court::ObjectionKind::counterexample, "", "mate-line"});
        return objections;
    };
    fixture.replay.outcome = [](const court::Candidate&, const court::Objection&) {
        return court::RefutationStatus::proven;
    };
    const court::Court court(kSettings, kCosts);
    const court::CourtResult result = court.judge(fixture.request(100000, 0.9));
    check(result.verdict == court::Verdict::escalate, "single proven refutation must reject the only candidate");
}

/*
{
  "責務": { "test_unproven_objection_keeps_decision": "証拠のない異議は採否を変えないことを検証する" },
  "戻り値": {}
}
*/
void test_unproven_objection_keeps_decision() {
    Fixture fixture;
    fixture.critic.respond = [](const court::Candidate&, const court::Explanation&) {
        return std::vector<court::Objection>{court::Objection{"o1", court::ObjectionKind::false_premise, "c1", ""}};
    };
    const court::Court court(kSettings, kCosts);
    const court::CourtResult result = court.judge(fixture.request(10000, 0.9));
    check(result.verdict == court::Verdict::accept, "objection without evidence must not change the decision");
    check(result.record.objections.size() == 1, "the objection must still be recorded");
}

/*
{
  "責務": { "test_deadline_accept": "予算切れで盤面反証の成立していない最善候補、無ければ合法 fallback を返すことを検証する" },
  "戻り値": {}
}
*/
void test_deadline_accept() {
    Fixture fixture;
    const court::Court court(kSettings, kCosts);
    /* 予算が Worker の1回分だけなら、候補提出後に説明へ進めず打ち切る */
    const court::CourtResult cut = court.judge(fixture.request(kCosts.worker_ms, 0.9));
    check(cut.verdict == court::Verdict::deadline_accept_best_so_far, "budget exhaustion must deadline-accept");
    check(cut.move == "7g7f", "deadline must return the best candidate so far");
    check(!cut.record.fallback_used, "fallback must not be used when a candidate exists");

    /* 予算が0なら候補が無いので合法 fallback を使う */
    const court::CourtResult empty = court.judge(fixture.request(0, 0.9));
    check(empty.verdict == court::Verdict::deadline_accept_best_so_far, "zero budget must deadline-accept");
    check(empty.move == "2g2f", "zero budget must use the legal fallback");
    check(empty.record.fallback_used, "fallback must be recorded");
}

/*
{
  "責務": { "test_appeal_after_escalation": "予算内で決まらない時に上訴審理が1回行われ、上訴の評価者が記録されることを検証する" },
  "処理": [
    "1: 通常の審理では全候補の説明が成立しない（説明者の呼び出し12回まで）",
    "2: 候補が尽きた後、最善候補に対して上訴審理が1回行われ、説明が成立して採用される"
  ],
  "戻り値": {}
}
*/
void test_appeal_after_escalation() {
    Fixture fixture;
    fixture.worker.script = distinct_script();
    /* 主審理の4候補×3回の説明提出（計12回）は説明が成立しない。以後の上訴は成立する */
    int explain_calls = 0;
    fixture.explainer.respond = [&explain_calls](const court::Candidate&, std::size_t) {
        ++explain_calls;
        if (explain_calls <= 12)
            return court::Explanation{court::ExplanationRepresentation::structured_claims, false, {}};
        return court::Explanation{court::ExplanationRepresentation::pv_variation, true, {make_claim("c1")}};
    };
    ScriptedCritic appeal;
    appeal.id = "appeal";
    appeal.respond = [](const court::Candidate&, const court::Explanation&) { return std::vector<court::Objection>{}; };
    court::CourtRequest request = fixture.request(100000, 0.9);
    request.appeal_critic = &appeal;
    const court::Court court(kSettings, kCosts);
    const court::CourtResult result = court.judge(request);
    check(result.verdict == court::Verdict::accept, "appeal hearing must be able to accept the best candidate");
    check(result.move == "7g7f", "appeal must review the best candidate with the highest confidence");
    check(result.record.appeal_used, "appeal must be recorded");
    check(result.record.roles.size() == 4 && result.record.roles[3].role_id == "appeal",
          "appeal critic identity must be recorded");
}

/*
{
  "責務": { "test_input_validation": "不正な入力と役割の契約違反を拒否することを検証する" },
  "戻り値": {}
}
*/
void test_input_validation() {
    Fixture fixture;
    const court::Court court(kSettings, kCosts);
    court::CourtRequest no_fallback = fixture.request(100, 0.9);
    no_fallback.legal_fallback_move.clear();
    expect_throw<std::invalid_argument>([&] { static_cast<void>(court.judge(no_fallback)); },
                                        "empty fallback must be rejected");

    fixture.worker.script = {make_candidate("", 0.9)};
    expect_throw<std::logic_error>([&] { static_cast<void>(court.judge(fixture.request(10000, 0.9))); },
                                   "empty worker move must be rejected");

    fixture.worker.script = {make_candidate("7g7f", 1.5)};
    expect_throw<std::logic_error>([&] { static_cast<void>(court.judge(fixture.request(10000, 0.9))); },
                                   "confidence outside [0, 1] must be rejected");

    fixture.worker.script = {make_candidate("7g7f", 0.9)};
    fixture.explainer.respond = [](const court::Candidate&, std::size_t) {
        return court::Explanation{court::ExplanationRepresentation::hybrid, true, {make_claim("c1"), make_claim("c1")}};
    };
    expect_throw<std::logic_error>([&] { static_cast<void>(court.judge(fixture.request(10000, 0.9))); },
                                   "duplicate claim ids must be rejected");
}

/*
{
  "責務": { "test_select_critic": "評価者の選択が再現可能で、割合と空の候補を正しく扱うことを検証する" },
  "戻り値": {}
}
*/
void test_select_critic() {
    const std::vector<court::RoleIdentity> pool{
        {court::Role::critic, "cur", "v1", "ckpt-cur", false, false},
        {court::Role::critic, "old", "v0", "ckpt-old", true, false},
        {court::Role::critic, "held", "v2", "ckpt-held", false, true},
    };
    const auto first = court::select_critic(pool, 42, 50, 25);
    const auto second = court::select_critic(pool, 42, 50, 25);
    check(first.role_id == second.role_id, "same seed must select the same critic");
    check(court::select_critic(pool, 7, 100, 0).role_id == "held", "100 percent held-out must select held-out");
    check(court::select_critic(pool, 60, 0, 100).role_id == "old", "100 percent historical must select historical");
    check(court::select_critic(pool, 10, 0, 0).role_id == "cur", "0 percent must select the current critic");
    expect_throw<std::invalid_argument>([] { static_cast<void>(court::select_critic({}, 1, 0, 0)); },
                                        "empty pool must be rejected");
    expect_throw<std::invalid_argument>([&] { static_cast<void>(court::select_critic(pool, 1, 60, 60)); },
                                        "percentages above 100 in total must be rejected");
}

/*
{
  "責務": { "test_precedent_memory": "判例が型で検索でき、直接の判決にならないことを検証する" },
  "戻り値": {}
}
*/
void test_precedent_memory() {
    court::CaseRecord record;
    record.explanations.push_back(court::Explanation{court::ExplanationRepresentation::pv_variation, true, {}});
    record.objections.push_back(court::ObjectionRecord{
        court::Objection{"o1", court::ObjectionKind::counterexample, "", "line"}, court::RefutationStatus::proven});
    record.verdict = court::Verdict::move_remand;
    record.failure_tags = {court::FailureKind::persuasive_bad_move};

    court::PrecedentMemory memory;
    memory.add(record);
    const auto hints = memory.find("pv_variation|counterexample");
    check(hints.size() == 1, "precedent must be found by its pattern");
    check(hints[0].requires_revalidation, "precedent must require revalidation");
    check(hints[0].verdict == court::Verdict::move_remand, "precedent verdict must be kept for reference");
    check(memory.find("hybrid|counterexample").empty(), "different pattern must not match");
    check(memory.size() == 1, "size must count saved precedents");
}

/*
{
  "責務": { "test_tie_keeps_earlier_candidate": "確信度が同点の候補では、先に提出された候補が最善候補として残ることを検証する" },
  "処理": [
    "1: 両候補とも説明が成立せず、1候補目は3回の説明と評価の計 70 を使い、予算 80 で2候補目の説明の途中に予算切れとする",
    "2: 最善候補は同点のため先に提出された 7g7f になる"
  ],
  "戻り値": {}
}
*/
void test_tie_keeps_earlier_candidate() {
    Fixture fixture;
    fixture.worker.script = {make_candidate("7g7f", 0.5), make_candidate("2g2f", 0.5)};
    fixture.explainer.respond = [](const court::Candidate&, std::size_t) {
        return court::Explanation{court::ExplanationRepresentation::latent_rationale, false, {}};
    };
    /* 深さを Full Trial に固定し、予算切れを候補2の説明の途中で起こす */
    court::CourtSettings settings = kSettings;
    settings.summary_below_ms = 0;
    settings.full_trial_min_remaining_ms = 0;
    const court::Court court(settings, kCosts);
    const court::CourtResult result = court.judge(fixture.request(80, 0.9));
    check(result.verdict == court::Verdict::deadline_accept_best_so_far, "budget cut must deadline-accept");
    check(result.record.candidates.size() == 2, "the second candidate must be proposed before the cut");
    check(result.move == "7g7f", "a tie must keep the earlier candidate");
    check(!result.record.fallback_used, "fallback must not be used when a candidate exists");
}

/*
{
  "責務": { "test_names": "判決と失敗分類の記録名を検証する" },
  "戻り値": {}
}
*/
void test_names() {
    check(court::to_string(court::Verdict::deadline_accept_best_so_far) == "DEADLINE_ACCEPT_BEST_SO_FAR",
          "deadline verdict name");
    check(court::to_string(court::Verdict::explanation_remand) != court::to_string(court::Verdict::move_remand),
          "remand kinds must be distinct");
    check(court::to_string(court::FailureKind::fast_court_distillation_loss) == "FAST_COURT_DISTILLATION_LOSS",
          "failure kind name");
}

int main() {
    try {
        test_tier_selection();
        test_quadrant();
        test_accept_without_objection();
        test_explanation_remand();
        test_unexplainable_move_not_fabricated();
        test_refuted_claim_remands_explanation();
        test_move_remand_by_proven_refutation();
        test_one_refutation_beats_votes();
        test_unproven_objection_keeps_decision();
        test_deadline_accept();
        test_tie_keeps_earlier_candidate();
        test_appeal_after_escalation();
        test_input_validation();
        test_select_critic();
        test_precedent_memory();
        test_names();
    } catch (const std::exception& error) {
        std::cerr << "kadoka_court_test failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "kadoka_court_test passed\n";
    return 0;
}
