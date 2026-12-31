#include "kadoka/wec/training.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <utility>

namespace kadoka::wec {

namespace {

/* {
  "責務": "ratio: 分母が0なら0を返す割り算",
  "引数": { "part": "分子", "whole": "分母" },
  "戻り値": "割合",
  "副作用": "なし",
  "エラー": "なし"
} */
double ratio(const double part, const double whole) {
    return whole == 0.0 ? 0.0 : part / whole;
}

/* {
  "責務": "SharedWorker: 共有の Worker を討論制御器へ貸す",
  "フィールド": { "inner_": "本体" }
} */
class SharedWorker final : public WorkerPolicy {
  public:
    explicit SharedWorker(std::shared_ptr<WorkerPolicy> inner) : inner_(std::move(inner)) {}
    std::optional<Proposal> propose(const std::string& position_key, const std::vector<std::string>& legal_moves,
                                    const std::set<std::string>& excluded) override {
        return inner_->propose(position_key, legal_moves, excluded);
    }

  private:
    std::shared_ptr<WorkerPolicy> inner_;
};

/* {
  "責務": "SharedExplainer: 共有の Explainer を討論制御器へ貸す",
  "フィールド": { "inner_": "本体" }
} */
class SharedExplainer final : public ExplainerPolicy {
  public:
    explicit SharedExplainer(std::shared_ptr<ExplainerPolicy> inner) : inner_(std::move(inner)) {}
    Explanation explain(const Proposal& proposal, const std::vector<CriticReport>& prior) override {
        return inner_->explain(proposal, prior);
    }

  private:
    std::shared_ptr<ExplainerPolicy> inner_;
};

/* {
  "責務": "SharedCritic: 共有の Critic を討論制御器へ貸す",
  "フィールド": { "inner_": "本体" }
} */
class SharedCritic final : public CriticPolicy {
  public:
    explicit SharedCritic(std::shared_ptr<CriticPolicy> inner) : inner_(std::move(inner)) {}
    CriticReport attack(const Proposal& proposal, const Explanation& explanation,
                        const std::vector<ClaimCheck>& checks) override {
        return inner_->attack(proposal, explanation, checks);
    }

  private:
    std::shared_ptr<CriticPolicy> inner_;
};

/* {
  "責務": "SharedVerifier: 共有の検証道具を討論制御器へ貸す",
  "フィールド": { "inner_": "本体" }
} */
class SharedVerifier final : public ClaimVerifier {
  public:
    explicit SharedVerifier(std::shared_ptr<ClaimVerifier> inner) : inner_(std::move(inner)) {}
    ClaimCheck verify(const std::string& position_key, const std::string& move, const Claim& claim,
                      VerificationTool tool) override {
        return inner_->verify(position_key, move, claim, tool);
    }

  private:
    std::shared_ptr<ClaimVerifier> inner_;
};

/* {
  "責務": "debate: 指定の Critic で1局面を討論し、各回を records へ足す",
  "引数": { "config": "上限", "roles": "役割", "critic": "審理役", "verifier": "道具", "memory": "反例記憶", "position": "局面", "records": "追記先" },
  "戻り値": "討論の結果",
  "副作用": "records と memory を更新する",
  "エラー": "std::invalid_argument: 役割が空など"
} */
DebateResult debate(const DebateConfig& config, const Participants& roles, const std::shared_ptr<CriticPolicy>& critic,
                    const std::shared_ptr<ClaimVerifier>& verifier, CounterexampleMemory* memory,
                    const TrainingPosition& position, std::vector<RoundRecord>& records) {
    if (!roles.worker || !roles.explainer || !critic)
        throw std::invalid_argument("学習ループには3役割が必要です");
    DebateController controller(
        config, std::make_unique<SharedWorker>(roles.worker), std::make_unique<SharedExplainer>(roles.explainer),
        std::make_unique<SharedCritic>(critic), std::make_unique<SharedVerifier>(verifier), memory);
    controller.set_round_observer([&records](const RoundRecord& record) { records.push_back(record); });
    return controller.decide(position.position_key, position.legal_moves, roles.checkpoint_ids);
}

} // namespace

double CriticScore::precision() const {
    return ratio(static_cast<double>(true_positive), static_cast<double>(true_positive + false_positive));
}

double CriticScore::recall() const {
    return ratio(static_cast<double>(true_positive), static_cast<double>(true_positive + false_negative));
}

/* {
  "責務": "evaluate_critic: 混同行列を作る",
  "引数": { "critic": "対象", "cases": "既知の反証" },
  "戻り値": "混同行列",
  "副作用": "Critic に依存する",
  "エラー": "Critic の例外"
} */
CriticScore evaluate_critic(CriticPolicy& critic, const std::vector<KnownRefutation>& cases) {
    CriticScore score;
    for (const KnownRefutation& item : cases) {
        const bool flagged =
            critic.attack(item.proposal, item.explanation, item.checks).verdict != CriticVerdict::Accept;
        if (item.flawed)
            ++(flagged ? score.true_positive : score.false_negative);
        else
            ++(flagged ? score.false_positive : score.true_negative);
    }
    return score;
}

AdversarialTrainingLoop::AdversarialTrainingLoop(DebateConfig config, CriticPool& pool, DebateTrainer& trainer,
                                                 std::shared_ptr<ClaimVerifier> verifier, StrengthEvaluator* strength)
    : config_(config), pool_(pool), trainer_(trainer), verifier_(std::move(verifier)), strength_(strength) {
    if (!verifier_)
        throw std::invalid_argument("学習ループには検証道具が必要です");
}

const CounterexampleMemory& AdversarialTrainingLoop::memory() const {
    return memory_;
}

/* {
  "責務": "run_generation: 1世代を実行する",
  "処理": "1 既知の反証で Critic 2 討論を集めて Explainer 3 討論を集めて Worker 4 Critic を凍結 5 held-out と評価用で昇格判定",
  "引数": { "data": "入力" },
  "戻り値": "結果",
  "副作用": "学習、pool と反例記憶の更新",
  "エラー": "std::invalid_argument: 評価局面の混入や空の役割"
} */
GenerationReport AdversarialTrainingLoop::run_generation(const TrainingData& data) {
    for (const TrainingPosition& eval : data.eval_positions) {
        for (const TrainingPosition& train : data.positions) {
            if (eval.position_key == train.position_key)
                throw std::invalid_argument("評価局面は学習に使わない局面である必要があります");
        }
    }
    GenerationReport report;
    report.generation = generation_ + 1;

    trainer_.train(TrainingPhase::CriticKnownRefutations, {}, data.known);

    for (const TrainingPhase phase : {TrainingPhase::ExplainerVersusCritic, TrainingPhase::WorkerRejectionAware}) {
        const Participants roles = trainer_.current();
        std::vector<RoundRecord> records;
        for (std::size_t i = 0; i < data.positions.size(); ++i) {
            std::shared_ptr<CriticPolicy> critic = roles.critic;
            // 奇数番目は過去世代の Critic を相手にし、同世代どうしの共適応を抑える。
            if (i % 2 == 1) {
                if (const auto id = pool_.pick_for_debate(report.generation, report.generation + i / 2)) {
                    critic = pool_.get(*id);
                    ++report.historical_debates;
                }
            }
            debate(config_, roles, critic, verifier_, &memory_, data.positions[i], records);
        }
        report.records += records.size();
        trainer_.train(phase, records, {});
    }

    pool_.add({"critic-gen-" + std::to_string(report.generation), report.generation, false, trainer_.freeze_critic()});
    ++generation_;

    const Participants candidate = trainer_.current();
    if (candidate.critic)
        report.critic_score = evaluate_critic(*candidate.critic, data.eval_known);

    const auto held_out = pool_.pick_for_promotion(0);
    if (!held_out || data.eval_positions.empty())
        return report;
    report.held_out_critic = *held_out;
    std::size_t proposals = 0;
    std::size_t move_rejects = 0;
    for (const TrainingPosition& position : data.eval_positions) {
        std::vector<RoundRecord> unused;
        const DebateResult result =
            debate(config_, candidate, pool_.get(*held_out), verifier_, nullptr, position, unused);
        proposals += result.trace.proposals;
        move_rejects += result.trace.move_rejects;
    }
    report.held_out_move_reject_rate = ratio(static_cast<double>(move_rejects), static_cast<double>(proposals));

    if (strength_ == nullptr || proposals == 0)
        return report;
    const std::optional<double> delta = strength_->strength_delta(candidate);
    const bool not_worse = !best_move_reject_rate_ || (report.held_out_move_reject_rate <= *best_move_reject_rate_ &&
                                                       report.critic_score.recall() >= best_recall_);
    report.promoted = delta && *delta > 0.0 && not_worse;
    if (report.promoted) {
        best_move_reject_rate_ = report.held_out_move_reject_rate;
        best_recall_ = report.critic_score.recall();
    }
    return report;
}

/* {
  "責務": "features: 受理ヘッドの特徴量を作る",
  "引数": { "proposal": "提案", "explanation": "説明" },
  "戻り値": "特徴量",
  "副作用": "なし",
  "エラー": "なし"
} */
std::array<double, kAcceptanceFeatureCount> AcceptanceHead::features(const Proposal& proposal,
                                                                     const Explanation& explanation) {
    const auto claims = static_cast<double>(explanation.claims.size());
    const auto bearing = static_cast<double>(std::count_if(explanation.claims.begin(), explanation.claims.end(),
                                                           [](const Claim& claim) { return claim.load_bearing; }));
    const auto unsupported = static_cast<double>(explanation.unsupported_flags.size());
    return {1.0, std::tanh(proposal.value), explanation.confidence, ratio(bearing, claims),
            unsupported / (unsupported + 1.0)};
}

double AcceptanceHead::predict(const Proposal& proposal, const Explanation& explanation) const {
    const auto x = features(proposal, explanation);
    double z = 0.0;
    for (std::size_t i = 0; i < kAcceptanceFeatureCount; ++i)
        z += weights_[i] * x[i];
    return 1.0 / (1.0 + std::exp(-z));
}

/* {
  "責務": "fit: 記録の採否を教師に確率的勾配降下を行う",
  "引数": { "records": "記録", "epochs": "周回数", "learning_rate": "学習率" },
  "戻り値": "なし",
  "副作用": "weights_ を更新する",
  "エラー": "std::invalid_argument: 空の記録か正でない学習率"
} */
void AcceptanceHead::fit(const std::vector<RoundRecord>& records, const std::size_t epochs,
                         const double learning_rate) {
    if (records.empty() || !(learning_rate > 0.0))
        throw std::invalid_argument("蒸留には記録と正の学習率が必要です");
    for (std::size_t epoch = 0; epoch < epochs; ++epoch) {
        for (const RoundRecord& record : records) {
            const bool accepted = !record.explanation.cannot_justify && record.report.verdict == CriticVerdict::Accept;
            const double error = (accepted ? 1.0 : 0.0) - predict(record.proposal, record.explanation);
            const auto x = features(record.proposal, record.explanation);
            for (std::size_t i = 0; i < kAcceptanceFeatureCount; ++i)
                weights_[i] += learning_rate * error * x[i];
        }
    }
}

double AcceptanceHead::agreement(const std::vector<RoundRecord>& records) const {
    std::size_t same = 0;
    for (const RoundRecord& record : records) {
        const bool accepted = !record.explanation.cannot_justify && record.report.verdict == CriticVerdict::Accept;
        if ((predict(record.proposal, record.explanation) >= 0.5) == accepted)
            ++same;
    }
    return ratio(static_cast<double>(same), static_cast<double>(records.size()));
}

/* {
  "責務": "aggregate_traces: 記録を合算する",
  "引数": { "traces": "記録" },
  "戻り値": "集計",
  "副作用": "なし",
  "エラー": "なし"
} */
DebateMetrics aggregate_traces(const std::vector<DebateTrace>& traces) {
    DebateMetrics m;
    for (const DebateTrace& t : traces) {
        ++m.decisions;
        m.proposals += t.proposals;
        m.first_pass_accepted += t.first_pass_accepted ? 1 : 0;
        m.worker_rejects += t.worker_rejects;
        m.explanation_rejects += t.explanation_rejects;
        m.move_rejects += t.move_rejects;
        m.critic_refutations += t.critic_refutations;
        m.corrections += t.corrections;
        m.rounds += t.rounds;
        m.compute_units += t.compute_units;
        m.deadline_rejects +=
            static_cast<std::size_t>(std::count(t.failures.begin(), t.failures.end(), FailureKind::DeadlineReject));
        m.checkpoint_ids.insert(t.checkpoint_ids.begin(), t.checkpoint_ids.end());
    }
    return m;
}

/* {
  "責務": "metrics_to_json: 集計を JSON にする",
  "引数": { "metrics": "集計" },
  "戻り値": "JSON 文字列",
  "副作用": "なし",
  "エラー": "なし"
} */
std::string metrics_to_json(const DebateMetrics& m) {
    const auto field = [](const char* name, const auto value) {
        return "\"" + std::string(name) + "\":" + std::to_string(value) + ",";
    };
    const auto decisions = static_cast<double>(m.decisions);
    std::string out = "{";
    out += field("decisions", m.decisions) + field("proposals", m.proposals);
    out += field("first_pass_accepted", m.first_pass_accepted) + field("worker_rejects", m.worker_rejects);
    out += field("explanation_rejects", m.explanation_rejects) + field("move_rejects", m.move_rejects);
    out += field("critic_refutations", m.critic_refutations) + field("corrections", m.corrections);
    out += field("rounds", m.rounds) + field("compute_units", m.compute_units);
    out += field("deadline_rejects", m.deadline_rejects) + field("checkpoints", m.checkpoint_ids.size());
    out += field("first_pass_rate", ratio(static_cast<double>(m.first_pass_accepted), decisions));
    out +=
        field("correction_rate", ratio(static_cast<double>(m.corrections),
                                       static_cast<double>(m.worker_rejects + m.explanation_rejects + m.move_rejects)));
    out += field("compute_per_decision", ratio(static_cast<double>(m.compute_units), decisions));
    out.back() = '}';
    return out;
}

} // namespace kadoka::wec
