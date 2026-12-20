#include "kadoka/wec/worker_explainer_critic.hpp"

#include <algorithm>
#include <cstdio>
#include <stdexcept>
#include <utility>

namespace kadoka::wec {
namespace {

/* {
  "責務": "BudgetExhausted: 計算予算が尽きたことを討論の内部で伝える例外（decide の中でだけ捕まえる）",
  "フィールド": {}
} */
struct BudgetExhausted {};

/* {
  "責務": "contains: 列に手が含まれるかを調べる",
  "引数": { "moves": "手の列", "move": "調べる手" },
  "戻り値": "含まれれば true",
  "副作用": "なし",
  "エラー": "なし"
} */
bool contains(const std::vector<std::string>& moves, const std::string& move) {
    return std::find(moves.begin(), moves.end(), move) != moves.end();
}

/* {
  "責務": "json_escape: JSON の文字列値として安全な形にする",
  "引数": { "text": "変換する文字列" },
  "戻り値": "引用符を除いたエスケープ済みの文字列",
  "副作用": "なし",
  "エラー": "なし"
} */
std::string json_escape(std::string_view text) {
    std::string out;
    out.reserve(text.size());
    for (const char c : text) {
        switch (c) {
        case '"':
            out += "\\\"";
            break;
        case '\\':
            out += "\\\\";
            break;
        case '\n':
            out += "\\n";
            break;
        case '\r':
            out += "\\r";
            break;
        case '\t':
            out += "\\t";
            break;
        default:
            if (static_cast<unsigned char>(c) < 0x20) {
                char buffer[8];
                std::snprintf(buffer, sizeof(buffer), "\\u%04x", static_cast<unsigned int>(c));
                out += buffer;
            } else {
                out += c;
            }
        }
    }
    return out;
}

/* {
  "責務": "json_string_array: 文字列の列を JSON の配列にする",
  "引数": { "values": "文字列の列" },
  "戻り値": "JSON 配列の文字列",
  "副作用": "なし",
  "エラー": "なし"
} */
std::string json_string_array(const std::vector<std::string>& values) {
    std::string out = "[";
    for (std::size_t i = 0; i < values.size(); ++i) {
        if (i > 0)
            out += ",";
        out += "\"" + json_escape(values[i]) + "\"";
    }
    return out + "]";
}

/* {
  "責務": "failure_kind_array: 失敗分類の列を表示名の JSON 配列にする",
  "引数": { "failures": "失敗分類の列" },
  "戻り値": "JSON 配列の文字列",
  "副作用": "なし",
  "エラー": "なし"
} */
std::string failure_kind_array(const std::vector<FailureKind>& failures) {
    std::vector<std::string> names;
    names.reserve(failures.size());
    for (const FailureKind kind : failures)
        names.emplace_back(to_string(kind));
    return json_string_array(names);
}

} // namespace

// ---- 表示名 ----

std::string_view to_string(const ClaimStatus value) {
    switch (value) {
    case ClaimStatus::Unverified:
        return "unverified";
    case ClaimStatus::Verified:
        return "verified";
    case ClaimStatus::Refuted:
        return "refuted";
    }
    return "unknown";
}

std::string_view to_string(const VerificationTool value) {
    switch (value) {
    case VerificationTool::None:
        return "none";
    case VerificationTool::CoreRuleCheck:
        return "core_rule_check";
    case VerificationTool::TacticalSolver:
        return "tactical_solver";
    case VerificationTool::SearchPv:
        return "search_pv";
    case VerificationTool::ValueDelta:
        return "value_delta";
    case VerificationTool::Counterfactual:
        return "counterfactual";
    case VerificationTool::ActualRollout:
        return "actual_rollout";
    case VerificationTool::TeacherEngine:
        return "teacher_engine";
    case VerificationTool::LaterGameOutcome:
        return "later_game_outcome";
    }
    return "unknown";
}

std::string_view to_string(const RejectTarget value) {
    switch (value) {
    case RejectTarget::None:
        return "none";
    case RejectTarget::ToExplainer:
        return "reject_to_explainer";
    case RejectTarget::ToWorker:
        return "reject_to_worker";
    }
    return "unknown";
}

std::string_view to_string(const FailureKind value) {
    switch (value) {
    case FailureKind::WorkerUnjustifiable:
        return "WORKER_UNJUSTIFIABLE";
    case FailureKind::ExplainerHallucination:
        return "EXPLAINER_HALLUCINATION";
    case FailureKind::ExplanationNotFaithful:
        return "EXPLANATION_NOT_FAITHFUL";
    case FailureKind::CriticFalsePositive:
        return "CRITIC_FALSE_POSITIVE";
    case FailureKind::CriticMissedRefutation:
        return "CRITIC_MISSED_REFUTATION";
    case FailureKind::CriticStyleOverfit:
        return "CRITIC_STYLE_OVERFIT";
    case FailureKind::EasyToExplainBias:
        return "EASY_TO_EXPLAIN_BIAS";
    case FailureKind::AdversarialCollusion:
        return "ADVERSARIAL_COLLUSION";
    case FailureKind::Coadaptation:
        return "COADAPTATION";
    case FailureKind::DebateLoop:
        return "DEBATE_LOOP";
    case FailureKind::ComputeExplosion:
        return "COMPUTE_EXPLOSION";
    case FailureKind::DeadlineReject:
        return "DEADLINE_REJECT";
    case FailureKind::CorrectMoveWrongReason:
        return "CORRECT_MOVE_WRONG_REASON";
    case FailureKind::WrongMovePersuasiveReason:
        return "WRONG_MOVE_PERSUASIVE_REASON";
    case FailureKind::LatentRationaleCollapse:
        return "LATENT_RATIONALE_COLLAPSE";
    }
    return "unknown";
}

std::string_view to_string(const DebateMode value) {
    switch (value) {
    case DebateMode::Full:
        return "full";
    case DebateMode::OneRound:
        return "one_round";
    case DebateMode::DistilledFastPath:
        return "distilled_fast_path";
    }
    return "unknown";
}

std::string_view to_string(const DecisionKind value) {
    switch (value) {
    case DecisionKind::Accepted:
        return "accepted";
    case DecisionKind::FallbackBestSoFar:
        return "fallback_best_so_far";
    case DecisionKind::FallbackFirstLegal:
        return "fallback_first_legal";
    case DecisionKind::NoLegalMove:
        return "no_legal_move";
    }
    return "unknown";
}

// ---- 検証道具とclaimの状態 ----

std::vector<VerificationTool> tools_for(const ClaimKind kind) {
    switch (kind) {
    case ClaimKind::Tactical:
        return {VerificationTool::TacticalSolver, VerificationTool::SearchPv};
    case ClaimKind::Strategic:
        return {VerificationTool::SearchPv, VerificationTool::ValueDelta};
    case ClaimKind::RuleCheck:
        return {VerificationTool::CoreRuleCheck};
    case ClaimKind::Counterfactual:
        return {VerificationTool::Counterfactual, VerificationTool::ActualRollout};
    case ClaimKind::ValueDelta:
        return {VerificationTool::ValueDelta, VerificationTool::TeacherEngine};
    case ClaimKind::Other:
        return {VerificationTool::TeacherEngine, VerificationTool::LaterGameOutcome};
    }
    return {VerificationTool::TeacherEngine};
}

ClaimStatus aggregate_claim_status(const std::vector<ClaimCheck>& checks) {
    bool verified = false;
    for (const ClaimCheck& check : checks) {
        // 言語だけの根拠（None）は、結果が何であっても検証として数えない。
        if (check.tool == VerificationTool::None)
            continue;
        if (check.status == ClaimStatus::Refuted)
            return ClaimStatus::Refuted;
        if (check.status == ClaimStatus::Verified)
            verified = true;
    }
    return verified ? ClaimStatus::Verified : ClaimStatus::Unverified;
}

// ---- 反例記憶 ----

void CounterexampleMemory::add(const FailureRecord& record) {
    if (record.pattern_key.empty() || record.move.empty())
        throw std::invalid_argument("反例記憶には局面パターンと手が必要です");
    auto key = std::make_pair(record.pattern_key, record.move);
    auto found = records_.find(key);
    if (found == records_.end()) {
        records_.emplace(std::move(key), Entry{record, 1});
        return;
    }
    // 同じ（パターン, 手）は件数だけ増やし、最初の反証を残す。
    ++found->second.count;
}

std::set<std::string> CounterexampleMemory::refuted_moves(const std::string& pattern_key,
                                                          const std::size_t min_count) const {
    const std::size_t threshold = std::max<std::size_t>(min_count, 1);
    std::set<std::string> moves;
    for (auto it = records_.lower_bound({pattern_key, std::string()});
         it != records_.end() && it->first.first == pattern_key; ++it) {
        if (it->second.count >= threshold)
            moves.insert(it->first.second);
    }
    return moves;
}

std::size_t CounterexampleMemory::count(const std::string& pattern_key, const std::string& move) const {
    const auto found = records_.find({pattern_key, move});
    return found == records_.end() ? 0 : found->second.count;
}

std::size_t CounterexampleMemory::size() const {
    return records_.size();
}

// ---- 討論の制御 ----

DebateController::DebateController(DebateConfig config, std::unique_ptr<WorkerPolicy> worker,
                                   std::unique_ptr<ExplainerPolicy> explainer, std::unique_ptr<CriticPolicy> critic,
                                   std::unique_ptr<ClaimVerifier> verifier, CounterexampleMemory* memory)
    : config_(config), worker_(std::move(worker)), explainer_(std::move(explainer)), critic_(std::move(critic)),
      verifier_(std::move(verifier)), memory_(memory) {
    if (!worker_ || !explainer_ || !critic_ || !verifier_)
        throw std::invalid_argument("討論には Worker・Explainer・Critic・検証道具が必要です");
    if (config_.max_rounds == 0 || config_.max_worker_attempts == 0 || config_.fast_path_min_count == 0)
        throw std::invalid_argument("討論の上限は1以上である必要があります");
}

DebateResult DebateController::decide(const std::string& position_key, const std::vector<std::string>& legal_moves,
                                      const std::vector<std::string>& checkpoint_ids) {
    if (position_key.empty())
        throw std::invalid_argument("局面の識別子が空です");

    DebateResult result;
    DebateTrace& trace = result.trace;
    trace.position_key = position_key;
    trace.mode = config_.mode;
    trace.checkpoint_ids = checkpoint_ids;

    if (legal_moves.empty()) {
        result.decision = DecisionKind::NoLegalMove;
        return result;
    }

    // 1 ラウンド制（OneRound と DistilledFastPath）は説明の突き返しを1回までにする。
    const std::size_t rounds_limit = config_.mode == DebateMode::Full ? config_.max_rounds : 1;

    std::uint64_t spent = 0;
    // 役割1回の呼び出し・検証1回の費用を予算から引く。超えたら BudgetExhausted で討論を打ち切る。
    auto charge = [&](const std::uint64_t units) {
        if (spent + units > config_.budget_units)
            throw BudgetExhausted{};
        spent += units;
        trace.compute_units = spent;
    };

    std::set<std::string> excluded;
    if (memory_ != nullptr) {
        // 過去に手そのものが反証された手は、再利用して最初から除外する。蒸留の高速経路は件数の閾値を満たすものだけ使う。
        const std::size_t min_count = config_.mode == DebateMode::DistilledFastPath ? config_.fast_path_min_count : 1;
        for (const std::string& move : memory_->refuted_moves(position_key, min_count)) {
            if (contains(legal_moves, move)) {
                excluded.insert(move);
                ++trace.reused_refutations;
            }
        }
    }

    // 期限切れや提案切れの時の best-so-far（合法手の中で評価が最も高かった提案）。
    std::optional<Proposal> best_so_far;
    auto consider = [&](const Proposal& proposal) {
        if (!contains(legal_moves, proposal.move))
            return;
        if (!best_so_far || proposal.value > best_so_far->value)
            best_so_far = proposal;
    };

    // Explanation Reject / Move Reject / 説明不能 の3通りの結果。
    enum class Step { Accept, RejectToWorker };

    // 1提案について、説明・検証・反証を行い、採用か突き返しを決める。
    auto debate_one = [&](const Proposal& proposal) -> Step {
        std::vector<CriticReport> history;
        std::size_t explanation_rejects = 0;
        charge(config_.cost_per_call);
        Explanation explanation = explainer_->explain(proposal, history);

        while (true) {
            if (explanation.cannot_justify) {
                // 根拠を作れない手は、説明の欠陥ではなく手の選び方の問題として Worker へ戻す。
                ++trace.worker_rejects;
                trace.failures.push_back(FailureKind::WorkerUnjustifiable);
                return Step::RejectToWorker;
            }

            // claimごとに道具で確かめる。言語だけの根拠は検証として数えない。
            std::vector<ClaimCheck> checks;
            std::vector<std::string> failing_ids;
            for (const Claim& claim : explanation.claims) {
                std::vector<ClaimCheck> per_claim;
                for (const VerificationTool tool : tools_for(claim.kind)) {
                    charge(config_.cost_per_call);
                    ClaimCheck check = verifier_->verify(position_key, proposal.move, claim, tool);
                    // 道具の申告に依らず、どの claim の・どの道具の結果かを記録側で固定する。
                    check.claim_id = claim.id;
                    check.tool = tool;
                    per_claim.push_back(check);
                }
                const ClaimStatus status = aggregate_claim_status(per_claim);
                // 反駁された claim は常に問題。必須の claim が未検証でも採用しない。
                if (status == ClaimStatus::Refuted || (claim.load_bearing && status == ClaimStatus::Unverified))
                    failing_ids.push_back(claim.id);
                checks.insert(checks.end(), per_claim.begin(), per_claim.end());
            }

            charge(config_.cost_per_call);
            CriticReport report = critic_->attack(proposal, explanation, checks);
            ++trace.rounds;

            if (report.verdict == CriticVerdict::Accept && !failing_ids.empty()) {
                // 反証が見つからなくても、検証で支持されない必須の claim は説明の欠陥として扱う。
                report.verdict = CriticVerdict::ExplanationFlaw;
                report.failing_claim_ids = failing_ids;
                if (report.refutation_line.empty())
                    report.refutation_line = "非言語の検証で支持されない claim があります";
            }

            if (report.verdict == CriticVerdict::Accept) {
                if (explanation_rejects > 0 || trace.worker_rejects > 0 || trace.move_rejects > 0)
                    ++trace.corrections;
                return Step::Accept;
            }

            ++trace.critic_refutations;
            if (report.verdict == CriticVerdict::MoveFlaw) {
                // 手そのものの危険は Move Reject。説明を直しても手は救えないので Worker へ戻し、反例を記憶する。
                ++trace.move_rejects;
                trace.failures.push_back(FailureKind::WrongMovePersuasiveReason);
                if (memory_ != nullptr) {
                    FailureRecord record;
                    record.pattern_key = position_key;
                    record.move = proposal.move;
                    record.kind = FailureKind::WrongMovePersuasiveReason;
                    record.refutation_line = report.refutation_line;
                    record.counterexample = report.counterexample;
                    record.final_result = "reject_to_worker";
                    memory_->add(record);
                }
                return Step::RejectToWorker;
            }

            // 説明の欠陥は Explanation Reject。Explainer に作り直させるが、上限があり無限の口論にはしない。
            ++trace.explanation_rejects;
            ++explanation_rejects;
            const bool refuted_claim = std::any_of(checks.begin(), checks.end(), [](const ClaimCheck& check) {
                return check.status == ClaimStatus::Refuted;
            });
            trace.failures.push_back(refuted_claim ? FailureKind::ExplainerHallucination
                                                   : FailureKind::ExplanationNotFaithful);
            history.push_back(report);
            if (explanation_rejects >= rounds_limit) {
                // 上限に達した口論は決着させず、手を Worker へ戻す。
                ++trace.worker_rejects;
                trace.failures.push_back(FailureKind::DebateLoop);
                return Step::RejectToWorker;
            }
            charge(config_.cost_per_call);
            explanation = explainer_->explain(proposal, history);
        }
    };

    // 期限・提案切れの時の決め方。best-so-far があればそれ、無ければ既知の反証を除いた先頭の合法手。
    auto fallback = [&]() {
        if (best_so_far) {
            result.decision = DecisionKind::FallbackBestSoFar;
            result.move = best_so_far->move;
            return;
        }
        result.decision = DecisionKind::FallbackFirstLegal;
        for (const std::string& move : legal_moves) {
            if (excluded.count(move) == 0) {
                result.move = move;
                return;
            }
        }
        result.move = legal_moves.front();
    };

    try {
        for (std::size_t attempt = 0; attempt < config_.max_worker_attempts; ++attempt) {
            charge(config_.cost_per_call);
            std::optional<Proposal> proposal = worker_->propose(position_key, legal_moves, excluded);
            if (!proposal)
                break;
            ++trace.proposals;
            consider(*proposal);

            // 合法でない手、除外済みの手は根拠を作る前に Worker へ戻す。
            if (!contains(legal_moves, proposal->move) || excluded.count(proposal->move) > 0) {
                ++trace.worker_rejects;
                trace.failures.push_back(FailureKind::WorkerUnjustifiable);
                excluded.insert(proposal->move);
                continue;
            }

            if (debate_one(*proposal) == Step::Accept) {
                result.decision = DecisionKind::Accepted;
                result.move = proposal->move;
                break;
            }
            excluded.insert(proposal->move);
        }
    } catch (const BudgetExhausted&) {
        // 期限切れは途中の結果を捨てず、best-so-far で決める。
        trace.failures.push_back(FailureKind::DeadlineReject);
        result.move.reset();
    }

    if (!result.move)
        fallback();

    trace.first_pass_accepted = result.decision == DecisionKind::Accepted && trace.worker_rejects == 0 &&
                                trace.explanation_rejects == 0 && trace.move_rejects == 0;
    return result;
}

// ---- Critic の選択 ----

void CriticPool::add(CriticSnapshot snapshot) {
    if (snapshot.id.empty() || !snapshot.critic)
        throw std::invalid_argument("Critic の snapshot には識別子と実体が必要です");
    const bool duplicated = std::any_of(snapshots_.begin(), snapshots_.end(),
                                        [&](const CriticSnapshot& item) { return item.id == snapshot.id; });
    if (duplicated)
        throw std::invalid_argument("同じ識別子の Critic が既にあります");
    snapshots_.push_back(std::move(snapshot));
}

std::optional<std::string> CriticPool::pick_for_debate(const std::uint64_t current_generation,
                                                       const std::uint64_t seed) const {
    // 現世代より前の過去世代で、評価専用（held-out）でないものだけを討論に使う。
    std::vector<const CriticSnapshot*> candidates;
    for (const CriticSnapshot& snapshot : snapshots_) {
        if (!snapshot.held_out && snapshot.generation < current_generation)
            candidates.push_back(&snapshot);
    }
    if (candidates.empty())
        return std::nullopt;
    return candidates[seed % candidates.size()]->id;
}

std::optional<std::string> CriticPool::pick_for_promotion(const std::uint64_t seed) const {
    std::vector<const CriticSnapshot*> candidates;
    for (const CriticSnapshot& snapshot : snapshots_) {
        if (snapshot.held_out)
            candidates.push_back(&snapshot);
    }
    if (candidates.empty())
        return std::nullopt;
    return candidates[seed % candidates.size()]->id;
}

std::shared_ptr<CriticPolicy> CriticPool::get(const std::string& id) const {
    for (const CriticSnapshot& snapshot : snapshots_) {
        if (snapshot.id == id)
            return snapshot.critic;
    }
    return nullptr;
}

// ---- Pure/Reference と #323 向けの記録 ----

DebateConfig make_pure_reference_config() {
    DebateConfig config;
    config.mode = DebateMode::OneRound;
    config.max_rounds = 1;
    return config;
}

std::string trace_to_json(const DebateTrace& trace) {
    std::string out = "{";
    out += "\"position_key\":\"" + json_escape(trace.position_key) + "\",";
    out += "\"mode\":\"" + std::string(to_string(trace.mode)) + "\",";
    out += "\"proposals\":" + std::to_string(trace.proposals) + ",";
    out += "\"worker_rejects\":" + std::to_string(trace.worker_rejects) + ",";
    out += "\"explanation_rejects\":" + std::to_string(trace.explanation_rejects) + ",";
    out += "\"move_rejects\":" + std::to_string(trace.move_rejects) + ",";
    out += "\"critic_refutations\":" + std::to_string(trace.critic_refutations) + ",";
    out += "\"corrections\":" + std::to_string(trace.corrections) + ",";
    out += "\"rounds\":" + std::to_string(trace.rounds) + ",";
    out += "\"compute_units\":" + std::to_string(trace.compute_units) + ",";
    out += "\"reused_refutations\":" + std::to_string(trace.reused_refutations) + ",";
    out += std::string("\"first_pass_accepted\":") + (trace.first_pass_accepted ? "true" : "false") + ",";
    out += "\"checkpoint_ids\":" + json_string_array(trace.checkpoint_ids) + ",";
    out += "\"failures\":" + failure_kind_array(trace.failures);
    out += "}";
    return out;
}

} // namespace kadoka::wec
