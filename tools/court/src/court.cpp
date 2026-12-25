#include "kadoka/court/court.hpp"

#include <algorithm>
#include <cmath>
#include <map>
#include <set>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>

namespace kadoka::court {
namespace {

/*
{
  "責務": { "require_unit_interval": "値が有限かつ0以上1以下であることを確認する" },
  "処理": ["1: 有限性と範囲を検査する"],
  "引数": { "value": "検査する値", "name": "エラーに含める項目名" },
  "戻り値": {},
  "エラー": { "std::invalid_argument": "非有限、または範囲外" }
}
*/
void require_unit_interval(const double value, const std::string_view name) {
    if (!std::isfinite(value) || value < 0.0 || value > 1.0)
        throw std::invalid_argument(std::string(name) + " must be finite and within [0, 1]");
}

/*
{
  "責務": { "require_nonempty": "文字列が空でないことを確認する" },
  "処理": ["1: 空なら例外を送出する"],
  "引数": { "value": "検査する文字列", "name": "エラーに含める項目名" },
  "戻り値": {},
  "エラー": { "std::invalid_argument": "空文字列" }
}
*/
void require_nonempty(const std::string& value, const std::string_view name) {
    if (value.empty())
        throw std::invalid_argument(std::string(name) + " must not be empty");
}

/*
{
  "責務": { "representation_name": "説明表現を判例の型の文字列へ変換する" },
  "引数": { "representation": "変換する表現" },
  "戻り値": { "name": "表現名" }
}
*/
std::string_view representation_name(const ExplanationRepresentation representation) {
    switch (representation) {
    case ExplanationRepresentation::structured_claims:
        return "structured_claims";
    case ExplanationRepresentation::pv_variation:
        return "pv_variation";
    case ExplanationRepresentation::tactical_certificate:
        return "tactical_certificate";
    case ExplanationRepresentation::causal_relation:
        return "causal_relation";
    case ExplanationRepresentation::value_decomposition:
        return "value_decomposition";
    case ExplanationRepresentation::latent_rationale:
        return "latent_rationale";
    case ExplanationRepresentation::hybrid:
        return "hybrid";
    }
    throw std::invalid_argument("unknown explanation representation");
}

/*
{
  "責務": { "objection_name": "異議の種類を判例の型の文字列へ変換する" },
  "引数": { "kind": "変換する異議の種類" },
  "戻り値": { "name": "異議の種類名" }
}
*/
std::string_view objection_name(const ObjectionKind kind) {
    switch (kind) {
    case ObjectionKind::false_premise:
        return "false_premise";
    case ObjectionKind::omitted_reply:
        return "omitted_reply";
    case ObjectionKind::tactical_refutation:
        return "tactical_refutation";
    case ObjectionKind::horizon_failure:
        return "horizon_failure";
    case ObjectionKind::counterexample:
        return "counterexample";
    case ObjectionKind::rule_history_oversight:
        return "rule_history_oversight";
    case ObjectionKind::value_inconsistency:
        return "value_inconsistency";
    case ObjectionKind::overconfidence:
        return "overconfidence";
    }
    throw std::invalid_argument("unknown objection kind");
}

/*
{
  "責務": { "validate_identity": "役割の identity の必須項目を確認する" },
  "処理": ["1: 役割の識別子・版・checkpoint が空でないか確認する"],
  "引数": { "identity": "検査する identity" },
  "戻り値": {},
  "エラー": { "std::invalid_argument": "必須項目が空" }
}
*/
void validate_identity(const RoleIdentity& identity) {
    require_nonempty(identity.role_id, "role_id");
    require_nonempty(identity.version, "version");
    require_nonempty(identity.checkpoint_id, "checkpoint_id");
}

/*
{
  "責務": { "validate_candidate": "作業者の候補が契約を満たすか確認する" },
  "処理": [
    "1: 手と確信度の値域を検査する",
    "2: 差し戻し済みの手の再提出を拒否する",
    "3: 次点候補の空・重複・自手との重複を拒否する"
  ],
  "引数": { "candidate": "検査する候補", "rejected": "差し戻し済みの手" },
  "戻り値": {},
  "エラー": { "std::logic_error": "作業者が契約に反する候補を返した" }
}
*/
void validate_candidate(const Candidate& candidate, const std::vector<std::string>& rejected) {
    if (candidate.move.empty())
        throw std::logic_error("worker returned an empty move");
    if (!std::isfinite(candidate.confidence) || candidate.confidence < 0.0 || candidate.confidence > 1.0)
        throw std::logic_error("worker confidence must be finite and within [0, 1]");
    if (std::find(rejected.begin(), rejected.end(), candidate.move) != rejected.end())
        throw std::logic_error("worker resubmitted a rejected move");
    std::set<std::string> seen{candidate.move};
    for (const auto& alternative : candidate.alternatives) {
        if (alternative.empty() || !seen.insert(alternative).second)
            throw std::logic_error("alternatives must be nonempty and unique");
    }
}

/*
{
  "責務": { "validate_explanation": "説明者の主張の識別子が一意で空でないか確認する" },
  "処理": ["1: 主張の識別子を集め、空と重複を拒否する"],
  "引数": { "explanation": "検査する説明" },
  "戻り値": {},
  "エラー": { "std::logic_error": "説明者が契約に反する主張を返した" }
}
*/
void validate_explanation(const Explanation& explanation) {
    std::set<std::string> ids;
    for (const auto& claim : explanation.claims) {
        if (claim.claim_id.empty() || !ids.insert(claim.claim_id).second)
            throw std::logic_error("claim_id must be nonempty and unique");
    }
}

/*
{
  "責務": { "validate_objections": "評価者の異議の識別子が一意で空でないか確認する" },
  "処理": ["1: 異議の識別子を集め、空と重複を拒否する"],
  "引数": { "objections": "検査する異議の一覧" },
  "戻り値": {},
  "エラー": { "std::logic_error": "評価者が契約に反する異議を返した" }
}
*/
void validate_objections(const std::vector<Objection>& objections) {
    std::set<std::string> ids;
    for (const auto& objection : objections) {
        if (objection.objection_id.empty() || !ids.insert(objection.objection_id).second)
            throw std::logic_error("objection_id must be nonempty and unique");
    }
}

/*
{
  "責務": { "Limits": "審理の深さごとの候補数と説明の再提出上限を保持する" },
  "フィールド": {
    "attempts": "候補を提出させる上限",
    "revisions": "説明を再提出させる上限（初回を除く）"
  }
}
*/
struct Limits {
    std::size_t attempts = 1;
    std::size_t revisions = 0;
};

/*
{
  "責務": { "limits_for": "審理の深さに応じた上限を返す" },
  "処理": [
    "1: Summary Judgment と One Hearing は候補1件・再提出なし",
    "2: Full Trial は設定の上限を使う",
    "3: Appeal は再提出を1回だけ許す"
  ],
  "引数": { "tier": "審理の深さ", "settings": "審理設定" },
  "戻り値": { "limits": "上限の組" }
}
*/
Limits limits_for(const CourtTier tier, const CourtSettings& settings) {
    switch (tier) {
    case CourtTier::summary_judgment:
    case CourtTier::one_hearing:
        return Limits{1, 0};
    case CourtTier::full_trial:
        return Limits{settings.full_trial_max_attempts, settings.full_trial_max_revisions};
    case CourtTier::appeal:
        return Limits{1, 1};
    }
    throw std::invalid_argument("unknown court tier");
}

/* 1回の審理の結果。 */
enum class HearingOutcome { accept, move_remand, explanation_exhausted, deadline };

/*
{
  "責務": { "Trial": "1局面の審理で共有する入力・論理時間の計上・記録を保持する" },
  "フィールド": {
    "request": "審理の入力",
    "costs": "論理時間コスト",
    "spent": "消費した論理時間（ミリ秒）",
    "record": "書き込み先の Case Record"
  }
}
*/
struct Trial {
    const CourtRequest& request;
    const CourtCosts& costs;
    std::uint64_t spent = 0;
    CaseRecord& record;

    /*
    {
      "責務": { "charge": "予算内なら論理時間を計上し、超えるなら計上せず false を返す" },
      "引数": { "ms": "計上する論理時間（ミリ秒）" },
      "戻り値": { "charged": "計上できたかどうか" }
    }
    */
    bool charge(const std::uint64_t ms) {
        /* 予算を超える計上は行わず、呼び出し側に打切りを知らせる */
        if (spent > request.deadline_ms || ms > request.deadline_ms - spent)
            return false;
        spent += ms;
        return true;
    }
};

/*
{
  "責務": { "hear": "1候補について説明・検証・反対尋問を行い、差戻しか採用かを決める" },
  "処理": [
    "1: 説明者に根拠を提出させ、識別子と契約を検査する",
    "2: 主張を検証器で判定する。証拠参照が無い主張は unverifiable とし、検証器を呼ばない",
    "3: 評価者に反対尋問させ、反証線は盤面で再生する。反証線の無い異議は説明への異議として扱う",
    "4: 盤面反証が成立すれば MOVE_REMAND とし、説明の再提出は行わない",
    "5: 説明できない・検証済み主張が無い・矛盾する主張があれば EXPLANATION_REMAND として再提出する",
    "6: 再提出の上限を超えれば説明が成立しなかった候補として返す"
  ],
  "引数": {
    "trial": "審理の共有状態",
    "candidate": "審理中の候補",
    "attempt": "候補の番号（0始まり）",
    "critic": "反対尋問を行う評価者",
    "max_revisions": "説明の再提出上限"
  },
  "戻り値": { "outcome": "審理の結果" },
  "副作用": { "record": "説明・主張・異議・差戻しを追記する" },
  "エラー": { "std::logic_error": "役割が契約に反する応答を返した" }
}
*/
HearingOutcome hear(Trial& trial, const Candidate& candidate, const std::size_t attempt, const CriticRole& critic,
                    const std::size_t max_revisions) {
    const CourtRequest& request = trial.request;
    const CourtCosts& costs = trial.costs;
    for (std::size_t revision = 0; revision <= max_revisions; ++revision) {
        /* 説明者の提出を記録する */
        if (!trial.charge(costs.explainer_ms))
            return HearingOutcome::deadline;
        const Explanation explanation = request.explainer->explain(request.position_key, candidate, revision);
        validate_explanation(explanation);
        trial.record.explanations.push_back(explanation);

        /* 主張を検証する。証拠参照が無い主張は検証器に渡さず unverifiable とする */
        std::map<std::string, ClaimStatus> claim_status;
        for (const auto& claim : explanation.claims) {
            if (!trial.charge(costs.verifier_ms))
                return HearingOutcome::deadline;
            const ClaimStatus status = claim.evidence_ref.empty()
                                           ? ClaimStatus::unverifiable
                                           : request.claim_verifier->verify(request.position_key, claim);
            claim_status[claim.claim_id] = status;
            trial.record.claim_checks.push_back(ClaimCheck{claim.claim_id, status});
        }

        /* 評価者の反対尋問を受け、異議を分類する */
        if (!trial.charge(costs.critic_ms))
            return HearingOutcome::deadline;
        const std::vector<Objection> objections = critic.cross_examine(request.position_key, candidate, explanation);
        validate_objections(objections);
        bool proven_refutation = false;
        bool explanation_flaw = false;
        for (const auto& objection : objections) {
            if (!objection.refutation_line.empty()) {
                /* 盤面反証は再生の結果だけで判定する。提出数は数えない */
                if (!trial.charge(costs.verifier_ms))
                    return HearingOutcome::deadline;
                const RefutationStatus status =
                    request.refutation_verifier->replay(request.position_key, candidate, objection);
                if (status == RefutationStatus::proven)
                    proven_refutation = true;
                trial.record.objections.push_back(ObjectionRecord{objection, status});
                continue;
            }
            /* 反証線の無い異議は、対象主張が refuted の時だけ説明への決定的な異議になる */
            RefutationStatus status = RefutationStatus::unproven;
            if (!objection.target_claim_id.empty()) {
                const auto found = claim_status.find(objection.target_claim_id);
                if (found == claim_status.end()) {
                    status = RefutationStatus::invalid;
                } else if (found->second == ClaimStatus::refuted) {
                    explanation_flaw = true;
                }
            }
            trial.record.objections.push_back(ObjectionRecord{objection, status});
        }

        /* 盤面反証が成立したら手を差し戻す。説明の再提出では救わない */
        if (proven_refutation) {
            trial.record.remands.push_back(RemandRecord{Verdict::move_remand, RemandTarget::worker, attempt, revision});
            return HearingOutcome::move_remand;
        }

        /* 説明が成立しないか、矛盾する主張があれば説明だけを差し戻す */
        const bool any_verified = std::any_of(claim_status.begin(), claim_status.end(),
                                              [](const auto& entry) { return entry.second == ClaimStatus::verified; });
        const bool any_refuted = std::any_of(claim_status.begin(), claim_status.end(),
                                             [](const auto& entry) { return entry.second == ClaimStatus::refuted; });
        const bool insufficient = !explanation.can_explain || !any_verified || any_refuted;
        if (insufficient || explanation_flaw) {
            trial.record.remands.push_back(
                RemandRecord{Verdict::explanation_remand, RemandTarget::explainer, attempt, revision});
            continue;
        }
        return HearingOutcome::accept;
    }
    return HearingOutcome::explanation_exhausted;
}

} /* namespace */

/*
{
  "責務": { "to_string(Verdict)": "判決を記録用の名前へ変換する" },
  "引数": { "verdict": "変換する判決" },
  "戻り値": { "name": "判決名" },
  "エラー": { "std::invalid_argument": "定義されていない値" }
}
*/
std::string_view to_string(const Verdict verdict) {
    switch (verdict) {
    case Verdict::accept:
        return "ACCEPT";
    case Verdict::explanation_remand:
        return "EXPLANATION_REMAND";
    case Verdict::move_remand:
        return "MOVE_REMAND";
    case Verdict::escalate:
        return "ESCALATE";
    case Verdict::deadline_accept_best_so_far:
        return "DEADLINE_ACCEPT_BEST_SO_FAR";
    }
    throw std::invalid_argument("unknown verdict");
}

/*
{
  "責務": { "to_string(FailureKind)": "失敗分類を記録用の名前へ変換する" },
  "引数": { "kind": "変換する失敗分類" },
  "戻り値": { "name": "失敗分類名" },
  "エラー": { "std::invalid_argument": "定義されていない値" }
}
*/
std::string_view to_string(const FailureKind kind) {
    switch (kind) {
    case FailureKind::worker_unjustifiable:
        return "WORKER_UNJUSTIFIABLE";
    case FailureKind::explainer_hallucination:
        return "EXPLAINER_HALLUCINATION";
    case FailureKind::explanation_not_faithful:
        return "EXPLANATION_NOT_FAITHFUL";
    case FailureKind::critic_false_conviction:
        return "CRITIC_FALSE_CONVICTION";
    case FailureKind::critic_missed_refutation:
        return "CRITIC_MISSED_REFUTATION";
    case FailureKind::persuasive_bad_move:
        return "PERSUASIVE_BAD_MOVE";
    case FailureKind::correct_move_wrong_reason:
        return "CORRECT_MOVE_WRONG_REASON";
    case FailureKind::easy_to_explain_bias:
        return "EASY_TO_EXPLAIN_BIAS";
    case FailureKind::court_collusion:
        return "COURT_COLLUSION";
    case FailureKind::historical_overfit:
        return "HISTORICAL_OVERFIT";
    case FailureKind::remand_loop:
        return "REMAND_LOOP";
    case FailureKind::appeal_explosion:
        return "APPEAL_EXPLOSION";
    case FailureKind::deadline_collapse:
        return "DEADLINE_COLLAPSE";
    case FailureKind::precedent_misuse:
        return "PRECEDENT_MISUSE";
    case FailureKind::fast_court_distillation_loss:
        return "FAST_COURT_DISTILLATION_LOSS";
    }
    throw std::invalid_argument("unknown failure kind");
}

/*
{
  "責務": { "select_tier": "残り時間と局面重要度から開始する審理の深さを選ぶ" },
  "処理": [
    "1: 重要度を検査する",
    "2: 残り時間が summary_below_ms 未満なら Summary Judgment",
    "3: 重要度が下限未満なら One Hearing",
    "4: 残り時間が十分なら Full Trial、足りなければ One Hearing"
  ],
  "引数": { "remaining_ms": "残り時間（ミリ秒）", "importance": "局面重要度（0から1）", "settings": "審理設定" },
  "戻り値": { "tier": "開始する審理の深さ" },
  "エラー": { "std::invalid_argument": "重要度が有限でないか0から1の範囲外" }
}
*/
CourtTier select_tier(const std::uint64_t remaining_ms, const double importance, const CourtSettings& settings) {
    require_unit_interval(importance, "importance");
    if (remaining_ms < settings.summary_below_ms)
        return CourtTier::summary_judgment;
    if (importance < settings.full_trial_min_importance)
        return CourtTier::one_hearing;
    if (remaining_ms >= settings.full_trial_min_remaining_ms)
        return CourtTier::full_trial;
    return CourtTier::one_hearing;
}

/*
{
  "責務": { "classify_quadrant": "手の正誤と理由の成立で4象限へ分類する" },
  "処理": ["1: 正解手かどうかと理由の成立の組で象限を決める"],
  "引数": {
    "move_correct": "教師または検索の証拠で手が正しいか",
    "reason_supported": "説明に矛盾する主張と盤面反証が無かったか"
  },
  "戻り値": { "quadrant": "4象限のいずれか" }
}
*/
Quadrant classify_quadrant(const bool move_correct, const bool reason_supported) {
    if (move_correct)
        return reason_supported ? Quadrant::correct_move_correct_reason : Quadrant::correct_move_wrong_reason;
    return reason_supported ? Quadrant::wrong_move_persuasive_reason : Quadrant::wrong_move_obviously_wrong_reason;
}

/*
{
  "責務": { "select_critic": "評価者の候補から、seed で再現可能に1体を選ぶ" },
  "処理": [
    "1: 空の候補群と割合の不正を拒否する",
    "2: seed % 100 で held-out・過去世代・現行の群を選ぶ。該当群が空なら他の群へ戻す",
    "3: 群内の位置を seed / 100 で選ぶ"
  ],
  "引数": {
    "pool": "評価者の候補",
    "seed": "選択の seed",
    "held_out_percent": "held-out を選ぶ割合（0から100）",
    "historical_percent": "過去世代を選ぶ割合（0から100）。合計は100以下"
  },
  "戻り値": { "identity": "選ばれた評価者の identity" },
  "エラー": { "std::invalid_argument": "候補が空、割合が不正、identity の必須項目が空" }
}
*/
RoleIdentity select_critic(const std::vector<RoleIdentity>& pool, const std::uint64_t seed,
                           const std::uint32_t held_out_percent, const std::uint32_t historical_percent) {
    if (pool.empty())
        throw std::invalid_argument("critic pool must not be empty");
    if (held_out_percent > 100 || historical_percent > 100 || held_out_percent + historical_percent > 100)
        throw std::invalid_argument("selection percentages must be within [0, 100] and sum to at most 100");

    /* 群ごとに分け、現行（過去世代でも held-out でもない）評価者を既定の群とする */
    std::vector<RoleIdentity> held_out;
    std::vector<RoleIdentity> historical;
    std::vector<RoleIdentity> current;
    for (const auto& identity : pool) {
        validate_identity(identity);
        if (identity.held_out)
            held_out.push_back(identity);
        else if (identity.historical)
            historical.push_back(identity);
        else
            current.push_back(identity);
    }

    /* seed の下2桁で群を決める。該当群が空なら他の群へ戻す */
    const auto bucket = static_cast<std::uint32_t>(seed % 100);
    const std::vector<RoleIdentity>* group = nullptr;
    if (bucket < held_out_percent && !held_out.empty())
        group = &held_out;
    else if (bucket < held_out_percent + historical_percent && !historical.empty())
        group = &historical;
    else if (!current.empty())
        group = &current;
    else if (!historical.empty())
        group = &historical;
    else
        group = &held_out;

    /* 群内の位置は seed の残りで決める */
    return (*group)[static_cast<std::size_t>((seed / 100) % group->size())];
}

/*
{
  "責務": { "PrecedentMemory::add": "Case Record から判例の型を作って保存する" },
  "処理": ["1: 説明表現と異議の種類から型の文字列を作る", "2: 判決と失敗分類を添えて保存する"],
  "引数": { "record": "保存する Case Record" },
  "戻り値": {},
  "副作用": { "entries_": "判例を1件追加する" }
}
*/
void PrecedentMemory::add(const CaseRecord& record) {
    /* 型は最後の説明表現と、提出された異議の種類を並べたもの */
    std::string pattern = record.explanations.empty()
                              ? std::string("none")
                              : std::string(representation_name(record.explanations.back().representation));
    std::set<std::string> kinds;
    for (const auto& entry : record.objections)
        kinds.insert(std::string(objection_name(entry.objection.kind)));
    for (const auto& kind : kinds)
        pattern += "|" + kind;
    entries_.push_back(PrecedentHint{pattern, record.verdict, record.failure_tags, true});
}

/*
{
  "責務": { "PrecedentMemory::find": "同じ型の判例を保存順に返す" },
  "引数": { "pattern_key": "検索する型" },
  "戻り値": { "hints": "参考情報の一覧。requires_revalidation は常に true" }
}
*/
std::vector<PrecedentHint> PrecedentMemory::find(const std::string& pattern_key) const {
    std::vector<PrecedentHint> hints;
    for (const auto& entry : entries_) {
        if (entry.pattern_key == pattern_key)
            hints.push_back(entry);
    }
    return hints;
}

/*
{
  "責務": { "PrecedentMemory::size": "保存した判例の件数を返す" },
  "戻り値": { "count": "判例の件数" }
}
*/
std::size_t PrecedentMemory::size() const {
    return entries_.size();
}

/*
{
  "責務": { "Court": "設定とコストを受け取って審理器を作る" },
  "処理": ["1: 設定の値域と試行回数を検査する", "2: 設定とコストを保存する"],
  "引数": { "settings": "審理設定", "costs": "論理時間コスト" },
  "戻り値": {},
  "エラー": { "std::invalid_argument": "割合・重要度・試行回数が不正" }
}
*/
Court::Court(const CourtSettings& settings, const CourtCosts& costs) : settings_(settings), costs_(costs) {
    require_unit_interval(settings.full_trial_min_importance, "full_trial_min_importance");
    if (settings.full_trial_max_attempts == 0)
        throw std::invalid_argument("full_trial_max_attempts must be at least 1");
}

/*
{
  "責務": { "Court::judge": "1局面の審理を行い、判決と記録を返す" },
  "処理": [
    "1: 入力を検証し、残り時間から審理の深さを選ぶ",
    "2: 候補を提出させ、説明と反対尋問を行う。説明差戻しは再提出、着手差戻しは次候補へ進む",
    "3: 候補が採用されれば ACCEPT を返す",
    "4: 予算切れなら盤面反証の成立していない最善候補、無ければ合法 fallback を返す",
    "5: 予算内で決まらなければ上訴審理を1回行い、なお決まらなければ ESCALATE を返す"
  ],
  "引数": { "request": "審理の入力" },
  "戻り値": { "result": "判決、採用手、Case Record" },
  "副作用": { "なし": "状態を持たず、同じ入力と役割の応答なら同じ結果を返す" },
  "エラー": {
    "std::invalid_argument": "入力の欠落、重要度の範囲外、役割の identity の欠落",
    "std::logic_error": "役割の応答が契約に反する場合"
  }
}
*/
CourtResult Court::judge(const CourtRequest& request) const {
    /* 1: 入力を検証し、審理の深さを選ぶ */
    require_nonempty(request.position_key, "position_key");
    require_nonempty(request.legal_fallback_move, "legal_fallback_move");
    if (request.worker == nullptr || request.explainer == nullptr || request.critic == nullptr ||
        request.claim_verifier == nullptr || request.refutation_verifier == nullptr)
        throw std::invalid_argument("worker, explainer, critic, and verifiers are required");
    require_unit_interval(request.importance, "importance");

    CourtResult result;
    CaseRecord& record = result.record;
    record.position_key = request.position_key;
    record.deadline_ms = request.deadline_ms;
    record.tier = select_tier(request.deadline_ms, request.importance, settings_);
    record.roles = {request.worker->identity(), request.explainer->identity(), request.critic->identity()};
    for (const auto& identity : record.roles)
        validate_identity(identity);

    Trial trial{request, costs_, 0, record};
    const Limits limits = limits_for(record.tier, settings_);
    std::vector<std::string> rejected;
    std::optional<Candidate> best_open;
    std::size_t best_open_attempt = 0;
    bool deadline_hit = false;
    std::optional<Candidate> accepted;

    /* 2: 候補ごとに審理する。盤面反証された手は再提出させない */
    for (std::size_t attempt = 0; attempt < limits.attempts && !accepted && !deadline_hit; ++attempt) {
        if (!trial.charge(costs_.worker_ms)) {
            deadline_hit = true;
            break;
        }
        Candidate candidate = request.worker->propose(request.position_key, attempt, rejected);
        validate_candidate(candidate, rejected);
        record.candidates.push_back(candidate);

        const HearingOutcome outcome = hear(trial, candidate, attempt, *request.critic, limits.revisions);
        switch (outcome) {
        case HearingOutcome::accept:
            accepted = candidate;
            break;
        case HearingOutcome::move_remand:
            rejected.push_back(candidate.move);
            break;
        case HearingOutcome::explanation_exhausted:
            rejected.push_back(candidate.move);
            break;
        case HearingOutcome::deadline:
            deadline_hit = true;
            break;
        }
        /* 盤面反証が成立していない候補のうち確信度最大（同点は先に提出されたもの）を最善候補とする */
        if (outcome != HearingOutcome::move_remand && (!best_open || candidate.confidence > best_open->confidence)) {
            best_open = candidate;
            best_open_attempt = attempt;
        }
    }

    /* 3: 採用された場合 */
    if (accepted) {
        result.verdict = Verdict::accept;
        result.move = accepted->move;
    } else if (deadline_hit) {
        /* 4: 予算切れは最善候補か合法 fallback で打ち切る */
        result.verdict = Verdict::deadline_accept_best_so_far;
        if (best_open) {
            result.move = best_open->move;
        } else {
            result.move = request.legal_fallback_move;
            record.fallback_used = true;
        }
    } else if (request.appeal_critic != nullptr && best_open) {
        /* 5: 予算内で決まらなければ上訴審理を1回だけ行う */
        validate_identity(request.appeal_critic->identity());
        record.roles.push_back(request.appeal_critic->identity());
        record.appeal_used = true;
        const Limits appeal = limits_for(CourtTier::appeal, settings_);
        const HearingOutcome outcome =
            hear(trial, *best_open, best_open_attempt, *request.appeal_critic, appeal.revisions);
        if (outcome == HearingOutcome::accept) {
            result.verdict = Verdict::accept;
            result.move = best_open->move;
        } else if (outcome == HearingOutcome::deadline) {
            result.verdict = Verdict::deadline_accept_best_so_far;
            result.move = best_open->move;
        } else {
            result.verdict = Verdict::escalate;
        }
    } else {
        result.verdict = Verdict::escalate;
    }

    record.verdict = result.verdict;
    record.final_move = result.move;
    record.compute_ms = trial.spent;
    return result;
}

} /* namespace kadoka::court */
