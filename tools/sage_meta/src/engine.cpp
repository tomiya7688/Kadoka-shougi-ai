#include "kadoka/sage_meta/engine.hpp"

#include "kadoka/move_selector/move_selector.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/repetition.hpp"
#include "kadoka/score_fusion/score_fusion.hpp"
#include "kadoka/usi.hpp"

#include <algorithm>
#include <cmath>
#include <set>
#include <stdexcept>

namespace kadoka::sage_meta {

using shogi::Move;

namespace {

/* {"責務": {"default_scale": "未校正の尺度の係数（仮の値、#443）"}, "引数": {"type": "尺度"}, "戻り値": ["係数"]} */
double default_scale(ScoreType type) {
    return type == ScoreType::centipawn ? 600.0 : 0.5; // 仮の値（#443）
}

/* {"責務": {"logistic": "ロジスティック関数"}, "引数": {"x": "入力"}, "戻り値": ["(0,1)"]} */
double logistic(double x) {
    return 1.0 / (1.0 + std::exp(-x));
}

/* {"責務": {"root_legal_moves": "根で探索する合法手を返す"}, "処理": ["連続王手の反則負けになる手を除く（全手が該当する時は残す）"], "引数": {"request": "局面と履歴"}, "戻り値": ["着手の一覧"]} */
std::vector<Move> root_legal_moves(const shogi::SearchRequest& request) {
    const auto& position = request.position;
    auto legal = shogi::generate_legal_moves(position);
    if (!request.history.positions.empty()) {
        std::vector<shogi::Position> history(request.history.positions.begin(), request.history.positions.end());
        const auto loses = position.side_to_move() == shogi::Color::Black
                               ? shogi::RepetitionStatus::BlackLosesPerpetualCheck
                               : shogi::RepetitionStatus::WhiteLosesPerpetualCheck;
        std::vector<Move> safe;
        for (const Move& move : legal) {
            history.push_back(position.after_move(move));
            if (shogi::adjudicate_repetition(history).status != loses)
                safe.push_back(move);
            history.pop_back();
        }
        if (!safe.empty())
            legal = std::move(safe);
    }
    return legal;
}

} // namespace

std::string calibration_group(const shogi::Position& position, std::uint64_t nodes) {
    const auto diagnosis = diagnose(position);
    const std::string phase = diagnosis.in_check ? "check" : diagnosis.checking_moves > 0 ? "tactical" : "quiet";
    return phase + (nodes < 10000 ? ".low" : ".high"); // 仮の値（#443）
}

double WdlCalibration::probability(double score, ScoreType type, shogi::Color color, const std::string& group) const {
    if (type == ScoreType::proven_win)
        return score > 0 ? 1.0 : 0.0;
    auto found = scales_.find({type, color, group});
    if (found == scales_.end())
        found = scales_.find({type, color, std::string{}});
    return logistic(score / (found == scales_.end() ? default_scale(type) : found->second));
}

void WdlCalibration::fit(const std::vector<std::pair<double, double>>& samples, ScoreType type, shogi::Color color,
                         const std::string& group) {
    if (samples.empty())
        return;
    double best_scale = default_scale(type);
    double best_loss = INFINITY;
    for (const double factor : {0.125, 0.25, 0.5, 1.0, 2.0, 4.0, 8.0}) {
        const double scale = default_scale(type) * factor;
        double loss = 0.0;
        for (const auto& [score, outcome] : samples) {
            const double p = std::clamp(logistic(score / scale), 1e-9, 1.0 - 1e-9);
            loss -= outcome * std::log(p) + (1.0 - outcome) * std::log(1.0 - p);
        }
        if (loss < best_loss) {
            best_loss = loss;
            best_scale = scale;
        }
    }
    scales_[{type, color, group}] = best_scale;
}

std::vector<Candidate> fuse_evidence(const shogi::Position& position, const std::vector<RootEvidence>& evidence,
                                     const WdlCalibration& calibration) {
    struct Family {
        double sum = 0.0;
        double uncertainty = 0.0;
        std::size_t count = 0;
    };
    std::map<std::string, std::pair<Candidate, std::map<std::string, Family>>> moves;
    for (const auto& item : evidence) {
        auto& [candidate, families] = moves[shogi::move_to_usi(item.move)];
        candidate.move = item.move;
        if (item.kind == EvidenceKind::proof) {
            candidate.proven =
                candidate.proven || check_mate_proof(position, item.proof_certificate,
                                                     static_cast<unsigned>(item.proof_certificate.size()));
            continue;
        }
        if (item.kind != EvidenceKind::estimate || item.perspective != position.side_to_move() ||
            !std::isfinite(item.score))
            continue;
        auto& family = families[item.family];
        family.sum += calibration.probability(item.score, item.score_type, item.perspective,
                                              calibration_group(position, item.nodes));
        family.uncertainty += item.uncertainty;
        ++family.count;
    }
    const score_fusion::WeightedFusion fusion;
    std::vector<Candidate> result;
    for (auto& [usi, entry] : moves) {
        auto& [candidate, families] = entry;
        std::vector<score_fusion::FusionInput> inputs;
        for (const auto& [name, family] : families) {
            const double count = static_cast<double>(family.count);
            inputs.push_back({family.sum / count, 1.0, 1.0, std::clamp(1.0 - family.uncertainty / count, 0.05, 1.0)});
        }
        const auto fused = fusion.fuse(inputs);
        if (!candidate.proven && !fused)
            continue;
        candidate.families = inputs.size();
        candidate.win_probability = candidate.proven ? 1.0 : *fused;
        result.push_back(candidate);
    }
    std::stable_sort(result.begin(), result.end(), [](const Candidate& a, const Candidate& b) {
        return a.proven != b.proven ? a.proven : a.win_probability > b.win_probability;
    });
    return result;
}

CounterfactualSet collect_counterfactuals(const std::vector<TeacherPosition>& positions, Expert& primary,
                                          const std::vector<Expert*>& experts, const Budget& primary_budget,
                                          const Budget& extra_budget, const MoveTeacher& teacher,
                                          const WdlCalibration& calibration, const Clock& clock) {
    const Clock now = clock ? clock : Clock([] { return std::chrono::steady_clock::now(); });
    CounterfactualSet set;
    std::set<std::string> ids;
    for (const auto& item : positions) {
        if (item.history.empty() || !ids.insert(item.id).second)
            throw std::invalid_argument("counterfactual: empty history or duplicate id");
        const auto& position = item.history.back();
        const shogi::SearchRequest request{position, item.limits, {item.history}};
        const auto legal = root_legal_moves(request);
        if (legal.empty())
            continue;
        const auto limited = [&](Budget budget) {
            budget.root_moves = legal;
            if (item.limits.node_limit)
                budget.nodes = std::min(budget.nodes, *item.limits.node_limit);
            return budget;
        };
        const CancelToken cancel(now, item.limits.time_limit);
        auto base_budget = limited(primary_budget);
        if (item.limits.depth_limit)
            base_budget.max_depth = std::min(base_budget.max_depth, *item.limits.depth_limit);
        const auto base = primary.analyze(request, base_budget, cancel);
        const auto base_candidates = fuse_evidence(position, base, calibration);
        if (base_candidates.empty())
            continue;
        const auto judge = [&](const Move& move) {
            const double value = teacher(position, move);
            if (!(value >= 0.0 && value <= 1.0))
                throw std::invalid_argument("counterfactual: teacher value out of range");
            return value;
        };
        const double base_value = judge(base_candidates.front().move);
        auto diagnosis = diagnose(position);
        if (base_candidates.size() > 1)
            diagnosis.candidate_gap = base_candidates[0].win_probability - base_candidates[1].win_probability;
        if (const auto left = cancel.remaining())
            diagnosis.remaining_ms = left->count();
        const auto context = context_key(diagnosis);
        set.diagnoses.emplace(item.id, diagnosis);
        for (Expert* expert : experts) {
            auto evidence = base;
            // expert ごとに同じ持ち時間を与え、順番の影響を受けないようにする
            const CancelToken own(now, item.limits.time_limit);
            const auto before = now();
            try {
                const auto found = expert->analyze(request, limited(extra_budget), own);
                evidence.insert(evidence.end(), found.begin(), found.end());
            } catch (const std::exception&) {
                // 障害は改善なしとして扱う
                evidence = base;
            }
            const auto spent = std::chrono::duration_cast<std::chrono::milliseconds>(now() - before).count();
            const auto fused = fuse_evidence(position, evidence, calibration);
            set.samples.push_back({item.id, context, expert->manifest().id, judge(fused.front().move) - base_value,
                                   std::max(1.0, static_cast<double>(spent))});
        }
    }
    return set;
}

namespace {

/* {"責務": {"require_new_expert": "登録する expert の manifest と ID の重複を検査する"}, "引数": {"expert": "登録対象", "primary": "主探索", "active": "追加 expert", "shadows": "shadow expert"}, "エラー": {"std::invalid_argument": "null・manifest 不正・ID 重複"}} */
void require_new_expert(const Expert* expert, const Expert& primary, const std::vector<std::unique_ptr<Expert>>& active,
                        const std::vector<std::unique_ptr<Expert>>& shadows) {
    if (expert == nullptr || !validate_manifest(expert->manifest()).empty())
        throw std::invalid_argument("invalid expert manifest");
    const auto& id = expert->manifest().id;
    const auto same = [&](const auto& other) { return other->manifest().id == id; };
    if (id == primary.manifest().id || std::any_of(active.begin(), active.end(), same) ||
        std::any_of(shadows.begin(), shadows.end(), same))
        throw std::invalid_argument("duplicate expert id");
}

} // namespace

MerrySlimeEngine::MerrySlimeEngine(std::unique_ptr<Expert> primary, std::unique_ptr<Router> router, Config config,
                                   Clock clock)
    : primary_(std::move(primary)), router_(std::move(router)), config_(std::move(config)),
      clock_(clock ? std::move(clock) : Clock([] { return std::chrono::steady_clock::now(); })) {
    if (!primary_ || !router_ || !validate_manifest(primary_->manifest()).empty())
        throw std::invalid_argument("merry slime needs a valid primary expert and router");
}

void MerrySlimeEngine::add_expert(std::unique_ptr<Expert> expert) {
    require_new_expert(expert.get(), *primary_, experts_, shadows_);
    experts_.push_back(std::move(expert));
}

void MerrySlimeEngine::add_shadow_expert(std::unique_ptr<Expert> expert) {
    require_new_expert(expert.get(), *primary_, experts_, shadows_);
    shadows_.push_back(std::move(expert));
}

std::uint64_t MerrySlimeEngine::rejected_proofs() const noexcept {
    return rejected_proofs_;
}

void MerrySlimeEngine::set_opening(std::shared_ptr<const opening::OpeningProvider> opening) {
    opening_ = std::move(opening);
}

WdlCalibration& MerrySlimeEngine::calibration() noexcept {
    return calibration_;
}

Report MerrySlimeEngine::analyze(const shogi::SearchRequest& request, const std::atomic<bool>* external_stop) {
    Report report;
    const auto start = clock_();
    const auto& position = request.position;
    const auto legal = root_legal_moves(request);
    if (legal.empty()) {
        report.stop_reason = "no_legal_move";
        return report;
    }
    report.move = legal.front(); // 合法 fallback
    std::optional<std::chrono::milliseconds> budget;
    if (request.limits.time_limit && !config_.strict_deterministic)
        budget = std::max(std::chrono::milliseconds(0), *request.limits.time_limit - config_.reserve_ms);
    const CancelToken cancel(clock_, budget, external_stop);
    std::optional<shogi::ai_package::InferenceStopPolicy> stop;
    if (config_.stop)
        stop.emplace(*config_.stop, shogi::ai_package::steady_millisecond_clock());
    std::uint64_t runs = 0;
    std::uint64_t nodes_left = request.limits.node_limit.value_or(UINT64_MAX);

    const auto run = [&](Expert& expert, Budget limit, const std::string& stage) {
        if (cancel.expired() || nodes_left == 0) {
            report.stop_reason = external_stop && *external_stop ? "cancelled" : "deadline";
            return false;
        }
        if (stop) {
            const auto decision = stop->evaluate({runs, std::nullopt});
            if (decision.stop) {
                report.stop_reason = "stop_policy:" + decision.reason;
                return false;
            }
        }
        limit.nodes = std::min(limit.nodes, nodes_left);
        if (limit.root_moves.empty())
            limit.root_moves = legal;
        ++runs;
        const auto before = clock_();
        try {
            auto found = expert.analyze(request, limit, cancel);
            std::uint64_t nodes = 0;
            for (const auto& item : found)
                nodes = std::max(nodes, item.nodes);
            nodes_left -= std::min(nodes_left, nodes);
            const auto spent = std::chrono::duration_cast<std::chrono::milliseconds>(clock_() - before).count();
            report.trace.push_back({stage, expert.manifest().id, nodes, static_cast<std::uint64_t>(spent)});
            report.evidence.insert(report.evidence.end(), found.begin(), found.end());
        } catch (const std::exception& error) {
            // 1つの expert の障害では対局を止めない
            report.trace.push_back({"error", expert.manifest().id + ": " + error.what(), 0, 0});
        }
        report.candidates = fuse_evidence(position, report.evidence, calibration_);
        std::erase_if(report.candidates, [&](const Candidate& c) {
            return std::none_of(legal.begin(), legal.end(), [&](const Move& m) { return same_move(m, c.move); });
        });
        return true;
    };

    Budget primary = config_.primary;
    if (request.limits.depth_limit)
        primary.max_depth = std::min(primary.max_depth, *request.limits.depth_limit);
    run(*primary_, primary, "primary");

    auto diagnosis = diagnose(position);
    if (report.candidates.size() > 1)
        diagnosis.candidate_gap = report.candidates[0].win_probability - report.candidates[1].win_probability;
    if (const auto left = cancel.remaining())
        diagnosis.remaining_ms = left->count();
    std::vector<ExpertCost> available;
    for (const auto& expert : experts_)
        available.push_back({expert->manifest().id, static_cast<double>(expert->manifest().typical_ms)});
    for (const auto& id : router_->route(diagnosis, available)) {
        if (!report.candidates.empty() && report.candidates.front().proven)
            break;
        for (const auto& expert : experts_)
            if (expert->manifest().id == id)
                run(*expert, config_.extra, "expert");
    }

    // 反論: 1位の手への最善の応手を読み、勝率が大きく下がる時だけ上位2手を深く読み直す
    if (report.candidates.size() > 1 && !report.candidates.front().proven && !cancel.expired()) {
        const Candidate top = report.candidates.front();
        const auto child = position.after_move(top.move);
        std::vector<shogi::Position> history(request.history.positions.begin(), request.history.positions.end());
        history.push_back(child);
        Budget reply = config_.extra;
        reply.max_depth = config_.primary.max_depth;
        try {
            const auto replies = primary_->analyze({child, request.limits, {history}}, reply, cancel);
            const auto best = std::max_element(replies.begin(), replies.end(),
                                               [](const auto& a, const auto& b) { return a.score < b.score; });
            if (best != replies.end()) {
                const double after = 1.0 - calibration_.probability(best->score, best->score_type, best->perspective,
                                                                    calibration_group(child, best->nodes));
                if (top.win_probability - after > config_.challenge_margin) {
                    report.refutation = {top.move, best->move};
                    Budget verify = config_.primary;
                    ++verify.max_depth;
                    verify.root_moves = {top.move, report.candidates[1].move};
                    // 読み直した手は、同じ系統の浅い証拠を置き換える
                    const auto saved = report.evidence;
                    std::erase_if(report.evidence, [&](const RootEvidence& e) {
                        return e.expert_id == primary_->manifest().id &&
                               (same_move(e.move, verify.root_moves[0]) || same_move(e.move, verify.root_moves[1]));
                    });
                    const auto size = report.evidence.size();
                    if (!run(*primary_, verify, "verify") || report.evidence.size() == size) {
                        report.evidence = saved;
                        report.candidates = fuse_evidence(position, saved, calibration_);
                    }
                }
            }
        } catch (const std::exception& error) {
            report.trace.push_back({"error", std::string("challenge: ") + error.what(), 0, 0});
        }
    }

    // shadow は着手を確定した後に実行し、統合・停止理由・ノード残量へ影響させない
    const auto finish = [&] {
        for (const auto& item : report.evidence)
            if (item.kind == EvidenceKind::proof &&
                !check_mate_proof(position, item.proof_certificate,
                                  static_cast<unsigned>(item.proof_certificate.size())))
                ++report.rejected_proofs;
        rejected_proofs_ += report.rejected_proofs;
        for (const auto& expert : shadows_) {
            if (cancel.expired())
                break;
            Budget limit = config_.extra;
            limit.root_moves = legal;
            try {
                const auto found = expert->analyze(request, limit, cancel);
                report.shadow_evidence.insert(report.shadow_evidence.end(), found.begin(), found.end());
                report.trace.push_back({"shadow", expert->manifest().id, 0, 0});
            } catch (const std::exception& error) {
                report.trace.push_back({"error", expert->manifest().id + ": " + error.what(), 0, 0});
            }
        }
    };

    if (report.candidates.empty()) {
        report.stop_reason = "fallback";
        finish();
        return report;
    }
    if (opening_ && !report.candidates.front().proven) {
        for (const auto& known : opening_->candidates(position.to_sfen()))
            for (auto& candidate : report.candidates)
                if (same_move(candidate.move, known.move))
                    candidate.win_probability += config_.opening_weight * known.confidence * known.weight;
        std::stable_sort(report.candidates.begin(), report.candidates.end(),
                         [](const auto& a, const auto& b) { return a.win_probability > b.win_probability; });
    }
    report.move = report.candidates.front().move;
    // 近似候補だけを乱択する。証明済みと、票数が異なる候補は混ぜない
    if (config_.randomizer_rate > 0.0 && !report.candidates.front().proven) {
        std::vector<move_selector::ScoredMove> near;
        for (const auto& candidate : report.candidates)
            if (candidate.families == report.candidates.front().families)
                near.push_back({candidate.move, candidate.win_probability});
        move_selector::NearBestRandomizer randomizer(config_.randomizer_threshold, config_.randomizer_rate,
                                                     config_.seed + position.ply());
        if (const auto chosen = randomizer.select(near))
            report.move = *chosen;
    }
    if (report.stop_reason.empty())
        report.stop_reason = report.candidates.front().proven ? "proof" : "completed";
    report.trace.push_back(
        {"select", report.stop_reason, 0,
         static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(clock_() - start).count())});
    finish();
    return report;
}

std::string MerrySlimeEngine::name() const {
    return "merry_slime_meta.v1";
}

bool MerrySlimeEngine::history_aware() const {
    return true;
}

shogi::SearchResult MerrySlimeEngine::search(const shogi::Position& position, const shogi::SearchLimits& limits) {
    const std::vector<shogi::Position> history{position};
    return search(shogi::SearchRequest{position, limits, {history}});
}

shogi::SearchResult MerrySlimeEngine::search(const shogi::SearchRequest& request) {
    const Report report = analyze(request);
    shogi::SearchResult result;
    result.info = "stop=" + report.stop_reason;
    if (!report.move) {
        result.action = shogi::EngineAction::Resign;
        return result;
    }
    result.best_move = *report.move;
    for (const auto& event : report.trace)
        result.nodes += event.nodes;
    for (const auto& item : report.evidence)
        result.depth = std::max(result.depth, item.depth);
    for (const auto& candidate : report.candidates)
        if (same_move(candidate.move, *report.move))
            result.info += " p=" + std::to_string(candidate.win_probability);
    return result;
}

} // namespace kadoka::sage_meta
