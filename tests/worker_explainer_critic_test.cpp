#include "kadoka/wec/worker_explainer_critic.hpp"

#include <functional>
#include <iostream>
#include <limits>
#include <memory>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {

using namespace kadoka::wec;

/* {
  "責務": "require: 期待条件が偽なら失敗理由を付けて例外を送出する",
  "引数": { "condition": "期待条件", "message": "失敗理由" },
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "条件が偽なら std::runtime_error"
} */
void require(const bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

/* {
  "責務": "ScriptedWorker: 台本どおりに提案を返し、渡された除外手を記録する Worker",
  "フィールド": { "script": "提案の台本", "next": "次に返す添字", "excluded_log": "呼ばれた時の除外手の記録" }
} */
class ScriptedWorker final : public WorkerPolicy {
  public:
    explicit ScriptedWorker(std::vector<Proposal> script) : script_(std::move(script)) {}

    /* {
      "責務": "propose: 台本の次の提案を返す。台本が尽きれば nullopt",
      "引数": { "position_key": "局面", "legal_moves": "合法手", "excluded": "除外手" },
      "戻り値": "提案",
      "副作用": "除外手の記録に追加する"
    } */
    std::optional<Proposal> propose(const std::string& /*position_key*/, const std::vector<std::string>& /*legal*/,
                                    const std::set<std::string>& excluded) override {
        excluded_log.push_back(excluded);
        if (next_ >= script_.size())
            return std::nullopt;
        return script_[next_++];
    }

    std::vector<std::set<std::string>> excluded_log;

  private:
    std::vector<Proposal> script_;
    std::size_t next_ = 0;
};

/* {
  "責務": "ScriptedExplainer: 関数で説明を作る Explainer（呼び出し回数を数える）",
  "フィールド": { "make": "説明を作る関数", "calls": "呼び出し回数" }
} */
class ScriptedExplainer final : public ExplainerPolicy {
  public:
    using Fn = std::function<Explanation(const Proposal&, const std::vector<CriticReport>&)>;
    explicit ScriptedExplainer(Fn make) : make_(std::move(make)) {}

    /* {
      "責務": "explain: 関数で説明を作る",
      "引数": { "proposal": "提案", "prior": "過去の反証" },
      "戻り値": "説明",
      "副作用": "呼び出し回数を増やす"
    } */
    Explanation explain(const Proposal& proposal, const std::vector<CriticReport>& prior) override {
        ++calls;
        return make_(proposal, prior);
    }

    int calls = 0;

  private:
    Fn make_;
};

/* {
  "責務": "ScriptedCritic: 関数で判定する Critic（呼び出し回数を数える）",
  "フィールド": { "judge": "判定の関数", "calls": "呼び出し回数" }
} */
class ScriptedCritic final : public CriticPolicy {
  public:
    using Fn = std::function<CriticReport(const Proposal&, const Explanation&, const std::vector<ClaimCheck>&)>;
    explicit ScriptedCritic(Fn judge) : judge_(std::move(judge)) {}

    /* {
      "責務": "attack: 関数で判定する",
      "引数": { "proposal": "提案", "explanation": "説明", "checks": "検証結果" },
      "戻り値": "反証結果",
      "副作用": "呼び出し回数を増やす"
    } */
    CriticReport attack(const Proposal& proposal, const Explanation& explanation,
                        const std::vector<ClaimCheck>& checks) override {
        ++calls;
        return judge_(proposal, explanation, checks);
    }

    int calls = 0;

  private:
    Fn judge_;
};

/* {
  "責務": "ScriptedVerifier: 関数で確認結果を返す検証道具（呼び出し回数を数える）",
  "フィールド": { "check": "確認の関数", "calls": "呼び出し回数" }
} */
class ScriptedVerifier final : public ClaimVerifier {
  public:
    using Fn = std::function<ClaimStatus(const std::string& move, const Claim& claim, VerificationTool tool)>;
    explicit ScriptedVerifier(Fn check) : check_(std::move(check)) {}

    /* {
      "責務": "verify: 関数で状態を決めて確認結果を返す",
      "引数": { "position_key": "局面", "move": "手", "claim": "claim", "tool": "道具" },
      "戻り値": "確認結果",
      "副作用": "呼び出し回数を増やす"
    } */
    ClaimCheck verify(const std::string& /*position_key*/, const std::string& move, const Claim& claim,
                      VerificationTool tool) override {
        ++calls;
        ClaimCheck check;
        check.claim_id = claim.id;
        check.tool = tool;
        check.status = check_(move, claim, tool);
        check.evidence = "scripted";
        return check;
    }

    int calls = 0;

  private:
    Fn check_;
};

/* {
  "責務": "make_explanation: claim を1件持つ説明を作る（表現形式は構造化claim）",
  "引数": { "kind": "claimの種類" },
  "戻り値": "説明",
  "副作用": "なし",
  "エラー": "なし"
} */
Explanation make_explanation(const ClaimKind kind = ClaimKind::Tactical) {
    Explanation explanation;
    explanation.representation = RepresentationKind::StructuredClaims;
    explanation.claims.push_back(Claim{"c1", "相手は駒Xを取れない", kind, true, "cannot_capture", {"X"}});
    return explanation;
}

/* {
  "責務": "all_verified: 全道具が支持する検証道具（確認は常に Verified）",
  "引数": { "move": "手", "claim": "claim", "tool": "道具" },
  "戻り値": "Verified",
  "副作用": "なし",
  "エラー": "なし"
} */
ClaimStatus all_verified(const std::string& /*move*/, const Claim& /*claim*/, VerificationTool /*tool*/) {
    return ClaimStatus::Verified;
}

/* {
  "責務": "accept_all: 反証が無いと判定する Critic の関数",
  "引数": { "proposal": "提案", "explanation": "説明", "checks": "検証結果" },
  "戻り値": "Accept の反証結果",
  "副作用": "なし",
  "エラー": "なし"
} */
CriticReport accept_all(const Proposal& /*proposal*/, const Explanation& /*explanation*/,
                        const std::vector<ClaimCheck>& /*checks*/) {
    return CriticReport{};
}

/* {
  "責務": "test_explanation_reject_goes_to_explainer: 説明の欠陥は Explainer へ戻し、直した説明で採用されることを確かめる",
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "期待と違えば std::runtime_error"
} */
void test_explanation_reject_goes_to_explainer() {
    auto worker = std::make_unique<ScriptedWorker>(std::vector<Proposal>{{"7g7f", 1.0, 0.5, {}}});
    auto* worker_ref = worker.get();
    auto explainer = std::make_unique<ScriptedExplainer>([](const Proposal&, const std::vector<CriticReport>& prior) {
        Explanation explanation = make_explanation();
        if (prior.empty())
            explanation.unsupported_flags.push_back("初回は根拠が弱い");
        return explanation;
    });
    auto* explainer_ref = explainer.get();
    auto critic = std::make_unique<ScriptedCritic>(
        [](const Proposal&, const Explanation& explanation, const std::vector<ClaimCheck>&) {
            CriticReport report;
            if (!explanation.unsupported_flags.empty()) {
                report.verdict = CriticVerdict::ExplanationFlaw;
                report.failing_claim_ids = {"c1"};
                report.refutation_line = "根拠が弱い";
            }
            return report;
        });
    DebateController controller(DebateConfig{}, std::move(worker), std::move(explainer), std::move(critic),
                                std::make_unique<ScriptedVerifier>(all_verified), nullptr);
    const DebateResult result = controller.decide("pos", {"7g7f", "2g2f"}, {"w1", "e1", "c1"});
    require(result.decision == DecisionKind::Accepted, "説明を直して採用されるはず");
    require(result.move == "7g7f", "採用手が違う");
    require(result.trace.explanation_rejects == 1, "説明の突き返しは1回のはず");
    require(result.trace.move_rejects == 0 && result.trace.worker_rejects == 0, "手の突き返しは無いはず");
    require(result.trace.corrections == 1, "突き返し後の採用は補正1件のはず");
    require(!result.trace.first_pass_accepted, "初回通過ではないはず");
    require(explainer_ref->calls == 2, "説明は初回と修正の2回のはず");
    require(worker_ref->excluded_log.size() == 1, "Worker は1回だけ呼ばれるはず");
    require(result.trace.checkpoint_ids.size() == 3, "checkpoint 識別子が記録されるはず");
}

/* {
  "責務": "test_move_reject_goes_to_worker_and_is_remembered: 手の欠陥は Worker へ戻し、反例を記憶して次の討論で再利用することを確かめる",
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "期待と違えば std::runtime_error"
} */
void test_move_reject_goes_to_worker_and_is_remembered() {
    CounterexampleMemory memory;
    auto worker =
        std::make_unique<ScriptedWorker>(std::vector<Proposal>{{"2g2f", 2.0, 0.9, {}}, {"7g7f", 1.0, 0.5, {}}});
    auto* worker_ref = worker.get();
    auto critic = std::make_unique<ScriptedCritic>(
        [](const Proposal& proposal, const Explanation&, const std::vector<ClaimCheck>&) {
            CriticReport report;
            if (proposal.move == "2g2f") {
                report.verdict = CriticVerdict::MoveFlaw;
                report.refutation_line = "相手の角交換で手が崩れる";
                report.counterexample = "4a3b";
            }
            return report;
        });
    DebateController controller(
        DebateConfig{}, std::move(worker),
        std::make_unique<ScriptedExplainer>(
            [](const Proposal&, const std::vector<CriticReport>&) { return make_explanation(); }),
        std::move(critic), std::make_unique<ScriptedVerifier>(all_verified), &memory);
    const DebateResult result = controller.decide("pos", {"2g2f", "7g7f"}, {});
    require(result.decision == DecisionKind::Accepted && result.move == "7g7f", "Worker が別の手で採用されるはず");
    require(result.trace.move_rejects == 1 && result.trace.explanation_rejects == 0, "手の突き返しとして数えるはず");
    require(result.trace.critic_refutations == 1, "反証は1件のはず");
    require(memory.count("pos", "2g2f") == 1, "反例が記憶されるはず");
    require(worker_ref->excluded_log.size() == 2 && worker_ref->excluded_log[1].count("2g2f") == 1,
            "Worker には突き返した手を除外して渡すはず");

    // 同じ局面パターンの次の討論では、記憶した反証手を最初から除外する。
    auto second_worker = std::make_unique<ScriptedWorker>(std::vector<Proposal>{{"7g7f", 1.0, 0.5, {}}});
    auto* second_ref = second_worker.get();
    DebateController second(DebateConfig{}, std::move(second_worker),
                            std::make_unique<ScriptedExplainer>(
                                [](const Proposal&, const std::vector<CriticReport>&) { return make_explanation(); }),
                            std::make_unique<ScriptedCritic>(accept_all),
                            std::make_unique<ScriptedVerifier>(all_verified), &memory);
    const DebateResult again = second.decide("pos", {"2g2f", "7g7f"}, {});
    require(again.trace.reused_refutations == 1, "反例記憶の再利用が1件のはず");
    require(second_ref->excluded_log.front().count("2g2f") == 1, "最初から除外されているはず");
    require(again.decision == DecisionKind::Accepted, "再利用後に採用されるはず");
}

/* {
  "責務": "test_unjustifiable_goes_to_worker: 根拠を作れない手は説明の突き返しにせず Worker へ戻すことを確かめる",
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "期待と違えば std::runtime_error"
} */
void test_unjustifiable_goes_to_worker() {
    auto worker =
        std::make_unique<ScriptedWorker>(std::vector<Proposal>{{"2g2f", 2.0, 0.9, {}}, {"7g7f", 1.0, 0.5, {}}});
    auto explainer =
        std::make_unique<ScriptedExplainer>([](const Proposal& proposal, const std::vector<CriticReport>&) {
            Explanation explanation = make_explanation();
            explanation.cannot_justify = proposal.move == "2g2f";
            return explanation;
        });
    DebateController controller(DebateConfig{}, std::move(worker), std::move(explainer),
                                std::make_unique<ScriptedCritic>(accept_all),
                                std::make_unique<ScriptedVerifier>(all_verified), nullptr);
    const DebateResult result = controller.decide("pos", {"2g2f", "7g7f"}, {});
    require(result.decision == DecisionKind::Accepted && result.move == "7g7f", "根拠の無い手は退けられるはず");
    require(result.trace.worker_rejects == 1 && result.trace.explanation_rejects == 0, "Worker への突き返しのはず");
    require(result.trace.failures.size() == 1 && result.trace.failures[0] == FailureKind::WorkerUnjustifiable,
            "WORKER_UNJUSTIFIABLE の記録のはず");
}

/* {
  "責務": "test_language_only_claim_is_not_accepted: 言語だけの根拠は検証として数えず、Critic が通しても採用しないことを確かめる",
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "期待と違えば std::runtime_error"
} */
void test_language_only_claim_is_not_accepted() {
    const std::vector<ClaimCheck> none_only = {ClaimCheck{"c1", VerificationTool::None, ClaimStatus::Verified, "text"}};
    require(aggregate_claim_status(none_only) == ClaimStatus::Unverified, "None の Verified は検証にならないはず");

    auto worker = std::make_unique<ScriptedWorker>(std::vector<Proposal>{{"7g7f", 1.0, 0.5, {}}});
    DebateConfig config;
    config.mode = DebateMode::Full;
    config.max_rounds = 2;
    // 道具はすべて未確認を返す。Critic は通すが、検証されない必須 claim で採用されてはならない。
    auto verifier = std::make_unique<ScriptedVerifier>(
        [](const std::string&, const Claim&, VerificationTool) { return ClaimStatus::Unverified; });
    auto* verifier_ref = verifier.get();
    DebateController controller(
        config, std::move(worker),
        std::make_unique<ScriptedExplainer>(
            [](const Proposal&, const std::vector<CriticReport>&) { return make_explanation(); }),
        std::make_unique<ScriptedCritic>(accept_all), std::move(verifier), nullptr);
    const DebateResult result = controller.decide("pos", {"7g7f"}, {});
    require(result.decision != DecisionKind::Accepted, "未検証の必須 claim で採用してはならない");
    require(result.trace.explanation_rejects >= 1, "説明の突き返しとして扱うはず");
    require(result.move == "7g7f", "期限・提案切れの fallback は合法手を返すはず");
    require(verifier_ref->calls > 0, "検証道具が使われるはず");
}

/* {
  "責務": "test_debate_terminates_at_round_limit: 説明が直らない討論は上限で止まり、DEBATE_LOOP として手を戻すことを確かめる",
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "期待と違えば std::runtime_error"
} */
void test_debate_terminates_at_round_limit() {
    DebateConfig config;
    config.max_rounds = 3;
    auto explainer = std::make_unique<ScriptedExplainer>(
        [](const Proposal&, const std::vector<CriticReport>&) { return make_explanation(); });
    auto* explainer_ref = explainer.get();
    auto critic =
        std::make_unique<ScriptedCritic>([](const Proposal&, const Explanation&, const std::vector<ClaimCheck>&) {
            CriticReport report;
            report.verdict = CriticVerdict::ExplanationFlaw;
            report.refutation_line = "常に弱い";
            return report;
        });
    auto* critic_ref = critic.get();
    DebateController controller(config, std::make_unique<ScriptedWorker>(std::vector<Proposal>{{"7g7f", 1.0, 0.5, {}}}),
                                std::move(explainer), std::move(critic),
                                std::make_unique<ScriptedVerifier>(all_verified), nullptr);
    const DebateResult result = controller.decide("pos", {"7g7f"}, {});
    require(critic_ref->calls == 3, "Critic は max_rounds 回で止まるはず");
    require(explainer_ref->calls == 3, "説明は初回と修正2回の計3回のはず（4回目は作らない）");
    require(result.trace.rounds == 3, "審理回数は3のはず");
    require(result.trace.failures.back() == FailureKind::DebateLoop, "DEBATE_LOOP で止まるはず");
    require(result.decision == DecisionKind::FallbackBestSoFar && result.move == "7g7f",
            "best-so-far の合法手で決まるはず");
}

/* {
  "責務": "test_one_round_mode_stops_after_first_rejection: OneRound は説明の突き返し1回で止まることを確かめる",
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "期待と違えば std::runtime_error"
} */
void test_one_round_mode_stops_after_first_rejection() {
    DebateConfig config = make_pure_reference_config();
    require(config.mode == DebateMode::OneRound && config.max_rounds == 1, "Pure/Reference の既定は1ラウンドのはず");
    auto critic =
        std::make_unique<ScriptedCritic>([](const Proposal&, const Explanation&, const std::vector<ClaimCheck>&) {
            CriticReport report;
            report.verdict = CriticVerdict::ExplanationFlaw;
            report.refutation_line = "弱い";
            return report;
        });
    auto* critic_ref = critic.get();
    DebateController controller(
        config, std::make_unique<ScriptedWorker>(std::vector<Proposal>{{"7g7f", 1.0, 0.5, {}}}),
        std::make_unique<ScriptedExplainer>(
            [](const Proposal&, const std::vector<CriticReport>&) { return make_explanation(); }),
        std::move(critic), std::make_unique<ScriptedVerifier>(all_verified), nullptr);
    const DebateResult result = controller.decide("pos", {"7g7f"}, {});
    require(critic_ref->calls == 1, "1ラウンドで止まるはず");
    require(result.trace.failures.back() == FailureKind::DebateLoop, "DEBATE_LOOP のはず");
}

/* {
  "責務": "test_budget_exhaustion_falls_back_to_best_so_far: 計算予算が尽きたら best-so-far の合法手で決めることを確かめる",
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "期待と違えば std::runtime_error"
} */
void test_budget_exhaustion_falls_back_to_best_so_far() {
    DebateConfig config;
    config.budget_units = 3;
    config.cost_per_call = 1;
    // 最初の提案の検証途中で予算が尽きる。その時点で見た最善の合法手（2g2f）が返るはず。
    auto worker =
        std::make_unique<ScriptedWorker>(std::vector<Proposal>{{"2g2f", 5.0, 0.9, {}}, {"7g7f", 9.0, 0.5, {}}});
    DebateController controller(
        config, std::move(worker),
        std::make_unique<ScriptedExplainer>(
            [](const Proposal&, const std::vector<CriticReport>&) { return make_explanation(); }),
        std::make_unique<ScriptedCritic>(accept_all), std::make_unique<ScriptedVerifier>(all_verified), nullptr);
    const DebateResult result = controller.decide("pos", {"2g2f", "7g7f"}, {});
    require(result.trace.failures.size() == 1 && result.trace.failures[0] == FailureKind::DeadlineReject,
            "DEADLINE_REJECT の記録のはず");
    require(result.decision == DecisionKind::FallbackBestSoFar, "期限切れは best-so-far のはず");
    require(result.move == "2g2f", "途中で見た最善の合法手（2g2f）のはず");
    require(result.trace.compute_units <= config.budget_units, "予算を超えないはず");
}

/* {
  "責務": "test_no_proposal_and_no_legal_move: 提案が無い時は先頭の合法手、合法手が無い時は nullopt を返すことを確かめる",
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "期待と違えば std::runtime_error"
} */
void test_no_proposal_and_no_legal_move() {
    DebateController empty(DebateConfig{}, std::make_unique<ScriptedWorker>(std::vector<Proposal>{}),
                           std::make_unique<ScriptedExplainer>(
                               [](const Proposal&, const std::vector<CriticReport>&) { return make_explanation(); }),
                           std::make_unique<ScriptedCritic>(accept_all),
                           std::make_unique<ScriptedVerifier>(all_verified), nullptr);
    const DebateResult fallback = empty.decide("pos", {"2g2f", "7g7f"}, {});
    require(fallback.decision == DecisionKind::FallbackFirstLegal && fallback.move == "2g2f", "先頭の合法手のはず");

    DebateController none(DebateConfig{}, std::make_unique<ScriptedWorker>(std::vector<Proposal>{}),
                          std::make_unique<ScriptedExplainer>(
                              [](const Proposal&, const std::vector<CriticReport>&) { return make_explanation(); }),
                          std::make_unique<ScriptedCritic>(accept_all),
                          std::make_unique<ScriptedVerifier>(all_verified), nullptr);
    const DebateResult nothing = none.decide("pos", {}, {});
    require(nothing.decision == DecisionKind::NoLegalMove && !nothing.move.has_value(), "合法手が無いはず");
}

/* {
  "責務": "test_illegal_proposal_is_returned_to_worker: 合法でない提案は根拠を作らず Worker へ戻すことを確かめる",
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "期待と違えば std::runtime_error"
} */
void test_illegal_proposal_is_returned_to_worker() {
    auto explainer = std::make_unique<ScriptedExplainer>(
        [](const Proposal&, const std::vector<CriticReport>&) { return make_explanation(); });
    auto* explainer_ref = explainer.get();
    DebateController controller(
        DebateConfig{},
        std::make_unique<ScriptedWorker>(std::vector<Proposal>{{"9z9z", 9.0, 0.5, {}}, {"7g7f", 1.0, 0.5, {}}}),
        std::move(explainer), std::make_unique<ScriptedCritic>(accept_all),
        std::make_unique<ScriptedVerifier>(all_verified), nullptr);
    const DebateResult result = controller.decide("pos", {"7g7f"}, {});
    require(result.decision == DecisionKind::Accepted && result.move == "7g7f", "合法手が採用されるはず");
    require(result.trace.worker_rejects == 1, "非合法手は Worker への突き返しのはず");
    require(explainer_ref->calls == 1, "非合法手には説明を作らないはず");
}

/* {
  "責務": "test_distilled_fast_path_uses_threshold: 蒸留の高速経路は件数が閾値以上の反例だけを除外することを確かめる",
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "期待と違えば std::runtime_error"
} */
void test_distilled_fast_path_uses_threshold() {
    CounterexampleMemory memory;
    FailureRecord record;
    record.pattern_key = "pos";
    record.move = "2g2f";
    record.kind = FailureKind::WrongMovePersuasiveReason;
    memory.add(record);

    DebateConfig config;
    config.mode = DebateMode::DistilledFastPath;
    config.fast_path_min_count = 2;
    DebateController below(config, std::make_unique<ScriptedWorker>(std::vector<Proposal>{{"2g2f", 1.0, 0.5, {}}}),
                           std::make_unique<ScriptedExplainer>(
                               [](const Proposal&, const std::vector<CriticReport>&) { return make_explanation(); }),
                           std::make_unique<ScriptedCritic>(accept_all),
                           std::make_unique<ScriptedVerifier>(all_verified), &memory);
    require(below.decide("pos", {"2g2f"}, {}).trace.reused_refutations == 0, "件数1は閾値2に届かないはず");

    memory.add(record);
    DebateController above(config, std::make_unique<ScriptedWorker>(std::vector<Proposal>{{"2g2f", 1.0, 0.5, {}}}),
                           std::make_unique<ScriptedExplainer>(
                               [](const Proposal&, const std::vector<CriticReport>&) { return make_explanation(); }),
                           std::make_unique<ScriptedCritic>(accept_all),
                           std::make_unique<ScriptedVerifier>(all_verified), &memory);
    require(above.decide("pos", {"2g2f"}, {}).trace.reused_refutations == 1, "件数2は閾値に届くはず");
}

/* {
  "責務": "test_critic_pool_separates_held_out: 討論用は過去世代かつ非 held-out、昇格用は held-out から選ぶことを確かめる",
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "期待と違えば std::runtime_error"
} */
void test_critic_pool_separates_held_out() {
    CriticPool pool;
    pool.add(CriticSnapshot{"old", 1, false, std::make_shared<ScriptedCritic>(accept_all)});
    pool.add(CriticSnapshot{"current", 2, false, std::make_shared<ScriptedCritic>(accept_all)});
    pool.add(CriticSnapshot{"held", 0, true, std::make_shared<ScriptedCritic>(accept_all)});
    require(pool.pick_for_debate(2, 7) == std::optional<std::string>("old"), "現世代は討論に使わず過去世代を選ぶはず");
    require(pool.pick_for_debate(1, 0) == std::nullopt, "現世代より前が無ければ選ばないはず");
    require(pool.pick_for_promotion(3) == std::optional<std::string>("held"), "昇格は held-out から選ぶはず");
    require(pool.get("held") != nullptr && pool.get("none") == nullptr, "識別子で取り出せるはず");

    bool duplicated = false;
    try {
        pool.add(CriticSnapshot{"old", 1, false, std::make_shared<ScriptedCritic>(accept_all)});
    } catch (const std::invalid_argument&) {
        duplicated = true;
    }
    require(duplicated, "同じ識別子の登録は拒否するはず");
}

/* {
  "責務": "test_counterexample_memory_counts: 反例記憶が件数を数え、不正な入力を拒否することを確かめる",
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "期待と違えば std::runtime_error"
} */
void test_counterexample_memory_counts() {
    CounterexampleMemory memory;
    FailureRecord record;
    record.pattern_key = "p";
    record.move = "m";
    memory.add(record);
    memory.add(record);
    require(memory.count("p", "m") == 2 && memory.size() == 1, "同じ失敗は件数だけ増えるはず");
    require(memory.refuted_moves("p", 2) == std::set<std::string>{"m"}, "閾値の件数で返すはず");
    require(memory.refuted_moves("p", 3).empty(), "閾値に届かなければ空のはず");

    bool rejected = false;
    try {
        FailureRecord empty;
        memory.add(empty);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "空のパターンは拒否するはず");
}

/* {
  "責務": "test_counterexample_memory_jsonl_round_trip: 反例記憶の JSON Lines が往復で同じ文字列になり、不正な行を拒否することを確かめる",
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "期待と違えば std::runtime_error"
} */
void test_counterexample_memory_jsonl_round_trip() {
    CounterexampleMemory memory;
    FailureRecord first;
    first.pattern_key = "p";
    first.move = "7g7f";
    first.kind = FailureKind::WrongMovePersuasiveReason;
    first.refutation_line = "相手は「6c6d」で \"反撃\"\n\t";
    first.final_result = "rejected_to_worker";
    memory.add(first);
    memory.add(first);
    FailureRecord second = first;
    second.move = "2g2f";
    second.kind = FailureKind::DebateLoop;
    memory.add(second);

    const std::string text = memory.to_jsonl();
    require(!text.empty() && text.back() == '\n', "各行は改行で終わるはず");
    const CounterexampleMemory restored = CounterexampleMemory::from_jsonl(text);
    require(restored.size() == 2, "種類数が往復で一致するはず");
    require(restored.count("p", "7g7f") == 2, "件数が往復で一致するはず");
    require(restored.count("p", "2g2f") == 1, "別の手の件数が往復で一致するはず");
    require(restored.to_jsonl() == text, "書いて読み直しても同じ文字列になるはず");
    require(CounterexampleMemory::from_jsonl("").size() == 0, "空の文字列は空の記憶になるはず");
    require(CounterexampleMemory().to_jsonl().empty(), "空の記憶は空の文字列になるはず");

    const std::string kind_name(to_string(FailureKind::DebateLoop));
    const std::string prefix = "{\"pattern_key\":\"p\",\"move\":\"m\",\"kind\":\"" + kind_name + "\",";
    const std::string tail = "\"refutation_line\":\"\",\"counterexample\":\"\",\"final_result\":\"\"";
    const std::string valid = prefix + tail + ",\"count\":1}\n";
    require(CounterexampleMemory::from_jsonl(valid).count("p", "m") == 1, "正しい1行は読めるはず");
    require(CounterexampleMemory::from_jsonl("\n" + valid + "\n").size() == 1, "空行は読み飛ばすはず");

    const std::vector<std::string> rejected_inputs = {
        prefix + tail + "}\n",                             /* count の欠落 */
        prefix + tail + ",\"count\":0}\n",                 /* 件数が1未満 */
        prefix + tail + ",\"count\":\"1\"}\n",             /* 件数が文字列 */
        prefix + tail + ",\"count\":01}\n",                /* 先頭が0の件数 */
        prefix + tail + ",\"count\":1,\"extra\":\"x\"}\n", /* 未知のキー */
        prefix + tail + ",\"count\":1}x\n",                /* 末尾の余分な文字 */
        prefix +
            "\"refutation_line\":\"\\q\",\"counterexample\":\"\",\"final_result\":\"\",\"count\":1}\n", /* 未知のエスケープ */
        prefix +
            "\"refutation_line\":\"\x01\",\"counterexample\":\"\",\"final_result\":\"\",\"count\":1}\n", /* 制御文字 */
        prefix + "\"move\":\"m\"," + tail + ",\"count\":1}\n", /* キーの重複 */
        "{\"pattern_key\":\"\",\"move\":\"m\",\"kind\":\"" + kind_name + "\"," + tail +
            ",\"count\":1}\n", /* 空の局面パターン */
        "{\"pattern_key\":\"p\",\"move\":\"m\",\"kind\":\"Bogus\"," + tail + ",\"count\":1}\n", /* 未知の分類 */
        valid + valid,          /* 同じ（パターン, 手）の重複 */
        "{\"pattern_key\":\"p", /* 途中で終わる */
    };
    for (const auto& input : rejected_inputs) {
        bool rejected = false;
        try {
            [[maybe_unused]] const auto parsed = CounterexampleMemory::from_jsonl(input);
        } catch (const std::invalid_argument&) {
            rejected = true;
        }
        require(rejected, "不正な反例記憶の行は拒否するはず: " + input);
    }
}

/* {
  "責務": "test_claim_tools_and_json: 道具の並びが空でないこと、#323 用 JSON が引用符を escape することを確かめる",
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "期待と違えば std::runtime_error"
} */
void test_claim_tools_and_json() {
    for (const ClaimKind kind : {ClaimKind::Tactical, ClaimKind::Strategic, ClaimKind::RuleCheck,
                                 ClaimKind::Counterfactual, ClaimKind::ValueDelta, ClaimKind::Other}) {
        require(!tools_for(kind).empty(), "claim の種類ごとに道具があるはず");
        for (const VerificationTool tool : tools_for(kind))
            require(tool != VerificationTool::None, "None は検証道具に含めないはず");
    }

    DebateTrace trace;
    trace.position_key = "a\"b";
    trace.failures = {FailureKind::DebateLoop, FailureKind::DeadlineReject};
    trace.checkpoint_ids = {"w1"};
    const std::string json = trace_to_json(trace);
    require(json.find("\"position_key\":\"a\\\"b\"") != std::string::npos, "引用符を escape するはず");
    require(json.find("\"failures\":[\"DEBATE_LOOP\",\"DEADLINE_REJECT\"]") != std::string::npos,
            "失敗分類の表示名を出すはず");
    require(json.find("\"first_pass_accepted\":false") != std::string::npos, "真偽値を出すはず");
    require(kPureReferenceName == "pure_worker_explainer_critic_v1", "Pure/Reference の識別子のはず");
}

/* {
  "責務": "test_validate_explanation: 説明の共通形の不整合（信頼度、claim の識別子、claim 不足）を検出し、整合した説明は通すことを確かめる",
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "期待と違えば std::runtime_error"
} */
void test_validate_explanation() {
    Explanation good;
    good.claims = {Claim{"c1", "主張", ClaimKind::Tactical, true, "cannot_capture", {}}};
    good.confidence = 0.5;
    require(validate_explanation(good).empty(), "整合した説明は問題が無いはず");

    Explanation unjustified;
    unjustified.cannot_justify = true;
    require(validate_explanation(unjustified).empty(), "根拠を作れなかった説明は claim 無しでも整合するはず");

    Explanation no_claim;
    require(validate_explanation(no_claim).size() == 1, "claim の無い根拠は問題とするはず");
    no_claim.claims = {Claim{"c1", "補足", ClaimKind::Other, false, "", {}}};
    require(validate_explanation(no_claim).size() == 1, "必須claimの無い根拠は問題とするはず");

    Explanation no_predicate = good;
    no_predicate.claims.front().predicate.clear();
    require(validate_explanation(no_predicate).size() == 1, "predicate の無い必須claimは問題とするはず");

    Explanation bad_confidence = good;
    bad_confidence.confidence = 1.5;
    require(validate_explanation(bad_confidence).size() == 1, "1 を超える信頼度は問題とするはず");
    bad_confidence.confidence = std::numeric_limits<double>::quiet_NaN();
    require(validate_explanation(bad_confidence).size() == 1, "NaN の信頼度は問題とするはず");

    Explanation duplicated = good;
    duplicated.claims.push_back(Claim{"c1", "別の主張", ClaimKind::Other, false, "", {}});
    duplicated.claims.push_back(Claim{"", "識別子なし", ClaimKind::Other, true, "cannot_capture", {}});
    require(validate_explanation(duplicated).size() == 2, "重複と空の識別子を問題とするはず");
}

/* {
  "責務": "test_unverifiable_explanation_is_not_accepted: 必須claimを持たない説明は、Criticが通しても採用しないことを確かめる",
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "期待と違えば std::runtime_error"
} */
void test_unverifiable_explanation_is_not_accepted() {
    DebateController controller(
        DebateConfig{}, std::make_unique<ScriptedWorker>(std::vector<Proposal>{{"7g7f", 1.0, 0.5, {}}}),
        std::make_unique<ScriptedExplainer>([](const Proposal&, const std::vector<CriticReport>&) {
            Explanation explanation;
            explanation.text = "良い手です";
            return explanation;
        }),
        std::make_unique<ScriptedCritic>(accept_all), std::make_unique<ScriptedVerifier>(all_verified), nullptr);
    const DebateResult result = controller.decide("synthetic:empty", {"7g7f"}, {});
    require(result.decision != DecisionKind::Accepted, "何も立証しない説明は採用しないはず");
    require(result.trace.explanation_rejects > 0 && result.trace.move_rejects == 0, "説明の突き返しのはず");
}

/* {
  "責務": "test_move_flaw_without_evidence_is_explanation_flaw: 反証の筋も反例も無い手の否定は、説明の突き返しにして反例記憶に残さないことを確かめる",
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "期待と違えば std::runtime_error"
} */
void test_move_flaw_without_evidence_is_explanation_flaw() {
    CounterexampleMemory memory;
    DebateController controller(
        DebateConfig{}, std::make_unique<ScriptedWorker>(std::vector<Proposal>{{"7g7f", 1.0, 0.5, {}}}),
        std::make_unique<ScriptedExplainer>(
            [](const Proposal&, const std::vector<CriticReport>&) { return make_explanation(); }),
        std::make_unique<ScriptedCritic>([](const Proposal&, const Explanation&, const std::vector<ClaimCheck>&) {
            CriticReport report;
            report.verdict = CriticVerdict::MoveFlaw;
            return report;
        }),
        std::make_unique<ScriptedVerifier>(all_verified), &memory);
    const DebateResult result = controller.decide("synthetic:blind", {"7g7f"}, {});
    require(result.trace.move_rejects == 0 && result.trace.explanation_rejects > 0, "説明の突き返しのはず");
    require(memory.size() == 0, "根拠の無い否定は記憶しないはず");
}

/* {
  "責務": "test_fallback_avoids_refuted_move: 評価が最も高くても手が反証された提案は fallback に選ばないことを確かめる",
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "期待と違えば std::runtime_error"
} */
void test_fallback_avoids_refuted_move() {
    DebateController controller(
        DebateConfig{},
        std::make_unique<ScriptedWorker>(std::vector<Proposal>{{"bad", 9.0, 0.9, {}}, {"weak", 1.0, 0.1, {}}}),
        std::make_unique<ScriptedExplainer>([](const Proposal& proposal, const std::vector<CriticReport>&) {
            Explanation explanation = make_explanation();
            explanation.cannot_justify = proposal.move == "weak";
            return explanation;
        }),
        std::make_unique<ScriptedCritic>([](const Proposal&, const Explanation&, const std::vector<ClaimCheck>&) {
            CriticReport report;
            report.verdict = CriticVerdict::MoveFlaw;
            report.refutation_line = "reply";
            return report;
        }),
        std::make_unique<ScriptedVerifier>(all_verified), nullptr);
    const DebateResult result = controller.decide("synthetic:fallback", {"bad", "weak"}, {});
    require(result.decision == DecisionKind::FallbackBestSoFar, "提案尽きの fallback のはず");
    require(result.move == std::optional<std::string>("weak"), "反証された手は選ばないはず");
}

/* {
  "責務": "NimWorker: 合成局面（石取り。1回に1〜3個取り、最後の石を取れば勝ち）で、多く取る手から順に提案する Worker",
  "フィールド": {}
} */
class NimWorker final : public WorkerPolicy {
  public:
    /* {
      "責務": "propose: 除外されていない合法手のうち、取る数が最も多い手を提案する",
      "引数": { "position_key": "残りの石の数", "legal_moves": "取る数の一覧", "excluded": "突き返された手" },
      "戻り値": "提案。候補が無ければ nullopt",
      "副作用": "なし"
    } */
    std::optional<Proposal> propose(const std::string& /*position_key*/, const std::vector<std::string>& legal_moves,
                                    const std::set<std::string>& excluded) override {
        std::optional<Proposal> best;
        for (const std::string& move : legal_moves) {
            const double value = std::stod(move);
            if (excluded.count(move) == 0 && (!best || value > best->value))
                best = Proposal{move, value, 0.5, {}};
        }
        return best;
    }
};

/* {
  "責務": "test_synthetic_position_debate: 合成局面で、局面から計算する検証道具と反証により悪手が訂正されることを確かめる",
  "処理": "残り6個では3個取りを反証して2個取りを採用し、残り4個（必敗）では全ての手を反証して合法手へ fallback する",
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "期待と違えば std::runtime_error"
} */
void test_synthetic_position_debate() {
    for (const int stones : {6, 4}) {
        CounterexampleMemory memory;
        DebateController controller(
            DebateConfig{}, std::make_unique<NimWorker>(),
            std::make_unique<ScriptedExplainer>([](const Proposal&, const std::vector<CriticReport>&) {
                Explanation explanation;
                explanation.representation = RepresentationKind::StructuredClaims;
                explanation.claims = {
                    Claim{"c1", "4の倍数を残す", ClaimKind::RuleCheck, true, "leaves_multiple_of", {"4"}}};
                return explanation;
            }),
            std::make_unique<ScriptedCritic>(
                [stones](const Proposal& proposal, const Explanation&, const std::vector<ClaimCheck>&) {
                    CriticReport report;
                    const int reply = (stones - std::stoi(proposal.move)) % 4;
                    if (reply != 0) {
                        report.verdict = CriticVerdict::MoveFlaw;
                        report.refutation_line = "相手が" + std::to_string(reply) + "個取る";
                        report.counterexample = std::to_string(reply);
                    }
                    return report;
                }),
            std::make_unique<ScriptedVerifier>([stones](const std::string& move, const Claim& claim, VerificationTool) {
                const int divisor = std::stoi(claim.arguments.at(0));
                return (stones - std::stoi(move)) % divisor == 0 ? ClaimStatus::Verified : ClaimStatus::Refuted;
            }),
            &memory);
        const DebateResult result = controller.decide("nim:" + std::to_string(stones), {"1", "2", "3"}, {});
        if (stones == 6) {
            require(result.decision == DecisionKind::Accepted && result.move == std::optional<std::string>("2"),
                    "2個取りを採用するはず");
            require(result.trace.move_rejects == 1 && result.trace.corrections == 1, "1回の訂正のはず");
            require(memory.count("nim:6", "3") == 1, "反例を記憶するはず");
        } else {
            require(result.decision == DecisionKind::FallbackFirstLegal && result.move.has_value(),
                    "必敗局面でも合法手を返すはず");
            require(result.trace.move_rejects == 3, "全ての手を反証するはず");
        }
    }
}

/* {
  "責務": "test_invalid_construction_is_rejected: 役割や上限が不正な制御器を作らないことを確かめる",
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "期待と違えば std::runtime_error"
} */
void test_invalid_construction_is_rejected() {
    DebateConfig config;
    config.max_rounds = 0;
    bool rejected = false;
    try {
        DebateController controller(config, std::make_unique<ScriptedWorker>(std::vector<Proposal>{}), nullptr, nullptr,
                                    nullptr, nullptr);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "役割が空の制御器は拒否するはず");
}

} // namespace

int main() {
    const std::vector<std::pair<const char*, void (*)()>> tests = {
        {"explanation_reject_goes_to_explainer", test_explanation_reject_goes_to_explainer},
        {"move_reject_goes_to_worker_and_is_remembered", test_move_reject_goes_to_worker_and_is_remembered},
        {"unjustifiable_goes_to_worker", test_unjustifiable_goes_to_worker},
        {"language_only_claim_is_not_accepted", test_language_only_claim_is_not_accepted},
        {"debate_terminates_at_round_limit", test_debate_terminates_at_round_limit},
        {"one_round_mode_stops_after_first_rejection", test_one_round_mode_stops_after_first_rejection},
        {"budget_exhaustion_falls_back_to_best_so_far", test_budget_exhaustion_falls_back_to_best_so_far},
        {"no_proposal_and_no_legal_move", test_no_proposal_and_no_legal_move},
        {"illegal_proposal_is_returned_to_worker", test_illegal_proposal_is_returned_to_worker},
        {"distilled_fast_path_uses_threshold", test_distilled_fast_path_uses_threshold},
        {"critic_pool_separates_held_out", test_critic_pool_separates_held_out},
        {"counterexample_memory_counts", test_counterexample_memory_counts},
        {"counterexample_memory_jsonl_round_trip", test_counterexample_memory_jsonl_round_trip},
        {"claim_tools_and_json", test_claim_tools_and_json},
        {"invalid_construction_is_rejected", test_invalid_construction_is_rejected},
        {"validate_explanation", test_validate_explanation},
        {"unverifiable_explanation_is_not_accepted", test_unverifiable_explanation_is_not_accepted},
        {"move_flaw_without_evidence_is_explanation_flaw", test_move_flaw_without_evidence_is_explanation_flaw},
        {"fallback_avoids_refuted_move", test_fallback_avoids_refuted_move},
        {"synthetic_position_debate", test_synthetic_position_debate},
    };
    int failed = 0;
    for (const auto& [name, test] : tests) {
        try {
            test();
            std::cout << "PASS " << name << '\n';
        } catch (const std::exception& error) {
            ++failed;
            std::cout << "FAIL " << name << ": " << error.what() << '\n';
        }
    }
    std::cout << (tests.size() - static_cast<std::size_t>(failed)) << "/" << tests.size() << " passed\n";
    return failed == 0 ? 0 : 1;
}
