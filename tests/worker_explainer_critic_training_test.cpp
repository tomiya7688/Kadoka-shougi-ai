#include "kadoka/wec/reference.hpp"
#include "kadoka/wec/training.hpp"

#include <algorithm>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {

using namespace kadoka::wec;

/* {
  "責務": "require: 条件が偽なら例外を送出する",
  "引数": { "condition": "条件", "message": "理由" },
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "std::runtime_error"
} */
void require(const bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

/* {
  "責務": "FirstWorker: 除外されていない先頭の手を出す",
  "フィールド": {}
} */
class FirstWorker final : public WorkerPolicy {
  public:
    std::optional<Proposal> propose(const std::string&, const std::vector<std::string>& legal,
                                    const std::set<std::string>& excluded) override {
        for (const auto& move : legal) {
            if (excluded.count(move) == 0)
                return Proposal{move, 0.0, 0.5, {}};
        }
        return std::nullopt;
    }
};

/* {
  "責務": "PlainExplainer: 必須claim 1件の説明を作る",
  "フィールド": {}
} */
class PlainExplainer final : public ExplainerPolicy {
  public:
    Explanation explain(const Proposal&, const std::vector<CriticReport>&) override {
        Explanation e;
        e.claims = {{"c", "主張", ClaimKind::RuleCheck, true, "legal"}};
        return e;
    }
};

/* {
  "責務": "BadMoveCritic: 手 bad を反証し、呼ばれた回数を数える",
  "フィールド": { "calls": "呼ばれた回数" }
} */
class BadMoveCritic final : public CriticPolicy {
  public:
    CriticReport attack(const Proposal& p, const Explanation&, const std::vector<ClaimCheck>&) override {
        ++calls;
        if (p.move == "bad")
            return {CriticVerdict::MoveFlaw, "反例", {}, "r"};
        return {};
    }
    int calls = 0;
};

/* {
  "責務": "YesVerifier: 常に支持する検証道具",
  "フィールド": {}
} */
class YesVerifier final : public ClaimVerifier {
  public:
    ClaimCheck verify(const std::string&, const std::string&, const Claim& c, VerificationTool tool) override {
        return {c.id, tool, ClaimStatus::Verified, "ok"};
    }
};

/* {
  "責務": "FakeTrainer: 学習の呼び出しを記録する接続口",
  "フィールド": { "phases": "呼ばれた段階", "critic": "現 Critic" }
} */
class FakeTrainer final : public DebateTrainer {
  public:
    Participants current() override {
        return {std::make_shared<FirstWorker>(), std::make_shared<PlainExplainer>(), critic, {"w", "e", "c"}};
    }
    void train(TrainingPhase phase, const std::vector<RoundRecord>&, const std::vector<KnownRefutation>&) override {
        phases.push_back(phase);
    }
    std::shared_ptr<CriticPolicy> freeze_critic() override {
        return std::make_shared<BadMoveCritic>();
    }
    std::vector<TrainingPhase> phases;
    std::shared_ptr<BadMoveCritic> critic = std::make_shared<BadMoveCritic>();
};

/* {
  "責務": "Improved: 常に向上を返す棋力評価",
  "フィールド": {}
} */
class Improved final : public StrengthEvaluator {
  public:
    std::optional<double> strength_delta(const Participants&) override {
        return 1.0;
    }
};

/* {
  "責務": "test_grounding: 未接続の道具は支持せず、表現形式ごとの必須項目を検査することを確かめる",
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "std::runtime_error"
} */
void test_grounding() {
    ToolRegistryVerifier registry;
    const Claim claim{"c", "x", ClaimKind::Tactical, true, "legal"};
    require(registry.verify("p", "m", claim, VerificationTool::SearchPv).status == ClaimStatus::Unverified,
            "未接続は未検証");
    registry.connect(VerificationTool::SearchPv, std::make_shared<YesVerifier>());
    require(registry.verify("p", "m", claim, VerificationTool::SearchPv).status == ClaimStatus::Verified, "接続");
    Explanation e;
    e.representation = RepresentationKind::PrincipalVariation;
    e.claims = {claim};
    require(validate_representation(e).size() == 1, "PV は応手が必要");
    e.predicted_replies = {"3c3d"};
    require(validate_representation(e).empty(), "整合");
}

/* {
  "責務": "test_training_loop: 段階の順、過去世代との対戦、held-out の分離と昇格条件を確かめる",
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "std::runtime_error"
} */
void test_training_loop() {
    CriticPool pool;
    auto held = std::make_shared<BadMoveCritic>();
    pool.add({"held", 0, true, held});
    FakeTrainer trainer;
    Improved strength;
    AdversarialTrainingLoop loop({}, pool, trainer, std::make_shared<YesVerifier>(), &strength);
    TrainingData data;
    data.positions = {{"p1", {"bad", "good"}}, {"p2", {"good"}}};
    data.eval_positions = {{"e1", {"bad", "good"}}};
    data.eval_known = {{{"bad"}, {}, {}, true}, {{"good"}, {}, {}, false}};
    const auto first = loop.run_generation(data);
    require(trainer.phases == std::vector<TrainingPhase>{TrainingPhase::CriticKnownRefutations,
                                                         TrainingPhase::ExplainerVersusCritic,
                                                         TrainingPhase::WorkerRejectionAware},
            "段階の順");
    require(first.historical_debates == 0 && first.records > 0, "初回は過去世代なし");
    require(first.held_out_critic == "held" && first.held_out_move_reject_rate == 0.5, "held-out 評価");
    require(first.critic_score.recall() == 1.0 && first.critic_score.precision() == 1.0 && first.promoted, "昇格");
    require(held->calls == 2, "held-out は評価だけに使う");
    require(loop.memory().size() == 1, "学習中の反例だけを記憶する");
    require(loop.run_generation(data).historical_debates == 2, "次の世代は過去世代と対戦する");

    AdversarialTrainingLoop unmeasured({}, pool, trainer, std::make_shared<YesVerifier>(), nullptr);
    CriticPool fresh;
    fresh.add({"held", 0, true, held});
    AdversarialTrainingLoop no_strength({}, fresh, trainer, std::make_shared<YesVerifier>(), nullptr);
    require(!no_strength.run_generation(data).promoted, "棋力評価が無ければ昇格しない");
    data.eval_positions = data.positions;
    bool rejected = false;
    try {
        unmeasured.run_generation(data);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "学習局面の評価流用は拒否");
}

/* {
  "責務": "test_distillation_and_metrics: 受理ヘッドが教師の採否を学び、記録を集計できることを確かめる",
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "std::runtime_error"
} */
void test_distillation_and_metrics() {
    Explanation e;
    e.claims = {{"c", "x", ClaimKind::Other, true, ""}};
    const std::vector<RoundRecord> records = {{"p", {"a", 2.0}, e, {}, {}},
                                              {"p", {"b", -2.0}, e, {}, {CriticVerdict::MoveFlaw, "r", {}, ""}}};
    AcceptanceHead head;
    head.fit(records, 200, 0.5);
    require(head.agreement(records) == 1.0, "教師と一致する");
    DebateTrace trace;
    trace.proposals = 2;
    trace.move_rejects = 1;
    trace.corrections = 1;
    const std::string json = metrics_to_json(aggregate_traces({trace, trace}));
    require(json.find("\"decisions\":2,\"proposals\":4") != std::string::npos && json.back() == '}', "集計");
    require(json.find("\"correction_rate\":1.000000") != std::string::npos, "訂正率");
}

/* {
  "責務": "test_pure_reference: Core を使う参照実装が合法手を採用し、駒損の手を反証することを確かめる",
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "std::runtime_error"
} */
void test_pure_reference() {
    const std::string start = "lnsgkgsnl/1r5b1/ppppppppp/9/9/9/PPPPPPPPP/1B5R1/LNSGKGSNL b - 1";
    const auto legal = reference_legal_moves(start);
    CounterexampleMemory memory;
    const auto result =
        make_pure_reference_controller(start, &memory)->decide(start, legal, {kPureReferenceName.data()});
    require(result.decision == DecisionKind::Accepted && result.move, "初期局面は採用できる");
    require(std::find(legal.begin(), legal.end(), *result.move) != legal.end(), "合法手");

    // 先手の飛車が歩に守られた歩を取ると駒損になる局面。
    const std::string hanging = "4k4/9/4g4/4p4/9/9/9/4R4/4K4 b - 1";
    const auto critic = make_reference_critic(hanging);
    require(critic->attack({"5h5d"}, {}, {}).verdict == CriticVerdict::MoveFlaw, "駒損を反証する");
    const auto verifier = make_core_verifier();
    const Claim safe{"c", "x", ClaimKind::Tactical, true, "destination_safe"};
    require(verifier->verify(hanging, "5h5d", safe, VerificationTool::TacticalSolver).status == ClaimStatus::Refuted,
            "取られる升");
    const Claim legal_claim{"l", "x", ClaimKind::RuleCheck, true, "legal"};
    require(verifier->verify(hanging, "5h1a", legal_claim, VerificationTool::CoreRuleCheck).status ==
                ClaimStatus::Refuted,
            "非合法手");
}

} // namespace

int main() {
    try {
        test_grounding();
        test_training_loop();
        test_distillation_and_metrics();
        test_pure_reference();
    } catch (const std::exception& error) {
        std::cout << "FAIL " << error.what() << '\n';
        return 1;
    }
    std::cout << "PASS\n";
    return 0;
}
