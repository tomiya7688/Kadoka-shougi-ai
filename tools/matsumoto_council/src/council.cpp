#include "kadoka/matsumoto/council.hpp"

#include <cmath>
#include <stdexcept>
#include <utility>

namespace kadoka::matsumoto {
namespace {

/*
{
  "責務": "is_unit_interval: 値が0以上1以下の有限値かを判定する",
  "処理": [
    "有限値かを確かめる",
    "0以上1以下かを確かめる"
  ],
  "引数": { "value": "判定する値" },
  "戻り値": "範囲内なら true",
  "副作用": "なし",
  "エラー": "なし"
}
*/
bool is_unit_interval(const double value) {
    return std::isfinite(value) && value >= 0.0 && value <= 1.0;
}

/*
{
  "責務": "component_bit: 成分の種類を RecheckMask のビットへ変換する",
  "引数": { "component": "成分の種類" },
  "戻り値": "1 << 成分番号",
  "副作用": "なし",
  "エラー": "なし"
}
*/
std::uint32_t component_bit(const EvalComponent component) {
    return std::uint32_t{1} << static_cast<std::uint32_t>(component);
}

/*
{
  "責務": "validate_policy: 採択基準の重大度・信頼度が0以上1以下の有限値かを確かめる",
  "処理": [
    "重大度の基準を検査する",
    "信頼度の基準を検査する"
  ],
  "引数": { "policy": "検査する採択基準" },
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "不正なら invalid_argument"
}
*/
void validate_policy(const JudgePolicy& policy) {
    if (!is_unit_interval(policy.min_severity) || !is_unit_interval(policy.min_confidence))
        throw std::invalid_argument("judge policy thresholds must be finite and within [0, 1]");
}

/*
{
  "責務": "validate_config: 審議の上限が使える値かを確かめる",
  "処理": [
    "周回上限が1以上かを確かめる",
    "計算量の期限が1以上かを確かめる"
  ],
  "引数": { "config": "検査する審議の上限" },
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "不正なら invalid_argument"
}
*/
void validate_config(const CouncilConfig& config) {
    if (config.max_rounds < 1)
        throw std::invalid_argument("council max_rounds must be at least 1");
    if (config.deadline_nodes < 1)
        throw std::invalid_argument("council deadline_nodes must be at least 1");
}

/*
{
  "責務": "validate_objection: 異議の重大度・信頼度が0以上1以下の有限値かを確かめる",
  "処理": [
    "重大度を検査する",
    "信頼度を検査する"
  ],
  "引数": { "objection": "検査する異議" },
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "不正なら invalid_argument"
}
*/
void validate_objection(const Objection& objection) {
    if (!is_unit_interval(objection.severity) || !is_unit_interval(objection.confidence))
        throw std::invalid_argument("objection severity and confidence must be finite and within [0, 1]");
}

} // namespace

/*
{
  "責務": "ObjectionJudge::ObjectionJudge: 採択基準を検査して受け取り、既出の集合を空で始める",
  "処理": [
    "採択基準を検査する",
    "既出の集合を空にする"
  ],
  "引数": { "policy": "採択基準" },
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "基準が不正なら invalid_argument"
}
*/
ObjectionJudge::ObjectionJudge(JudgePolicy policy) : policy_(policy) {
    validate_policy(policy_);
}

/*
{
  "責務": "ObjectionJudge::judge: 1件の異議を値域・重複・根拠・基準の順に判定し、採択なら既出へ登録する",
  "処理": [
    "異議の値域を検査する",
    "型・成分・対象手、または hash が既出なら MergeDuplicate を返す",
    "根拠の識別子・評価版が空、または Counterexample で反例PVが無ければ RequestMoreEvidence を返す",
    "重大度または信頼度が基準未満なら RejectObjection を返す",
    "残りは既出へ登録して AcceptObjection を返す"
  ],
  "引数": { "objection": "判定する異議" },
  "戻り値": "判定結果",
  "副作用": "採択された異議のキーを既出の集合へ登録する",
  "エラー": "値域が不正なら invalid_argument"
}
*/
JudgeResult ObjectionJudge::judge(const Objection& objection) {
    validate_objection(objection);
    auto key = std::make_tuple(objection.type, objection.target, objection.target_move);
    const std::uint64_t hash = objection_hash(objection);
    if (seen_.count(key) != 0 || seen_hashes_.count(hash) != 0)
        return JudgeResult::MergeDuplicate;
    const JudgeResult result = decide_objection_rules(objection, policy_);
    if (result == JudgeResult::AcceptObjection) {
        seen_.insert(std::move(key));
        seen_hashes_.insert(hash);
    }
    return result;
}

/*
{
  "責務": "decide_objection_rules: 根拠・反例PV・基準で異議を判定する。状態を持たないため ObjectionJudge::judge の規則部分として使う（#419）",
  "処理": [
    "採択基準を検査する",
    "異議の値域を検査する",
    "根拠の識別子・評価版が空、または Counterexample で反例PVが無ければ RequestMoreEvidence を返す",
    "重大度または信頼度が基準未満なら RejectObjection を返す",
    "残りは AcceptObjection を返す"
  ],
  "引数": {
    "objection": "判定する異議",
    "policy": "採択基準"
  },
  "戻り値": "判定結果",
  "副作用": "なし",
  "エラー": "値域・採択基準が不正なら invalid_argument"
}
*/
JudgeResult decide_objection_rules(const Objection& objection, const JudgePolicy& policy) {
    validate_policy(policy);
    validate_objection(objection);
    if (objection.evidence_id.empty() || objection.evaluator_version.empty())
        return JudgeResult::RequestMoreEvidence;
    if (objection.type == ObjectionType::Counterexample && objection.counter_pv.empty())
        return JudgeResult::RequestMoreEvidence;
    if (objection.severity < policy.min_severity || objection.confidence < policy.min_confidence)
        return JudgeResult::RejectObjection;
    return JudgeResult::AcceptObjection;
}

/*
{
  "責務": "make_objection_record: 異議の判定と反論の結果を1件の ObjectionRecord にまとめる（#323 の表示元）",
  "処理": [
    "周回が1以上かを確かめる",
    "首位手（反論の前後）が空でないかを確かめる",
    "異議の値域を検査する",
    "異議の hash・型・成分・対象手・根拠と、判定・反論・首位手・計算量を写す"
  ],
  "引数": {
    "round_no": "周回（1以上）",
    "objection": "記録する異議",
    "judge": "判定結果",
    "rebuttal": "反論の結論（無ければ空）",
    "top_before": "再評価の前の首位手",
    "top_after": "再評価の後の首位手",
    "nodes_used": "この周回で使った計算量"
  },
  "戻り値": "異議の記録",
  "副作用": "なし",
  "エラー": "周回が0以下、首位手が空、異議の値域が不正なら invalid_argument"
}
*/
ObjectionRecord make_objection_record(const int round_no, const Objection& objection, const JudgeResult judge,
                                      const std::optional<RebuttalVerdict> rebuttal, const std::string& top_before,
                                      const std::string& top_after, const std::uint64_t nodes_used) {
    if (round_no < 1)
        throw std::invalid_argument("objection record round must be at least 1");
    if (top_before.empty() || top_after.empty())
        throw std::invalid_argument("objection record top moves must not be empty");
    validate_objection(objection);
    ObjectionRecord record;
    record.round_no = round_no;
    record.hash = objection_hash(objection);
    record.type = objection.type;
    record.target = objection.target;
    record.target_move = objection.target_move;
    record.evidence_id = objection.evidence_id;
    record.judge = judge;
    record.rebuttal = rebuttal;
    record.top_before = top_before;
    record.top_after = top_after;
    record.nodes_used = nodes_used;
    return record;
}

/*
{
  "責務": "ObjectionJudge::judge_within_budget: 審議期限の残りが無ければ判定せず DeferDeadline を返し、残りがあれば judge に任せる（#419）",
  "処理": [
    "異議の値域を検査する",
    "残り予算が無ければ既出へ登録せず DeferDeadline を返す",
    "残り予算があれば judge を呼び、その結果を返す"
  ],
  "引数": {
    "objection": "判定する異議",
    "budget_left": "審議期限の残りがあるか"
  },
  "戻り値": "判定結果",
  "副作用": "budget_left が true の時だけ judge の副作用（既出の登録）が起きる",
  "エラー": "値域が不正なら invalid_argument"
}
*/
JudgeResult ObjectionJudge::judge_within_budget(const Objection& objection, bool budget_left) {
    validate_objection(objection);
    if (!budget_left)
        return JudgeResult::DeferDeadline;
    return judge(objection);
}

/*
{
  "責務": "objection_hash: 異議の内容から決定的な 64 ビット hash を作る（FNV-1a）",
  "処理": [
    "型・成分・対象手・根拠・評価版を区切り付きで混ぜる",
    "反例PVの手の数と各手を混ぜる",
    "再検査要求のビットを混ぜる"
  ],
  "引数": { "objection": "hash を作る異議" },
  "戻り値": "異議の hash",
  "副作用": "なし",
  "エラー": "なし"
}
*/
std::uint64_t objection_hash(const Objection& objection) {
    std::uint64_t hash = 14695981039346656037ULL;
    const auto mix_byte = [&hash](const unsigned char byte) {
        hash ^= byte;
        hash *= 1099511628211ULL;
    };
    const auto mix_string = [&mix_byte](const std::string& text) {
        for (const char c : text)
            mix_byte(static_cast<unsigned char>(c));
        mix_byte(0xFF); // 区切り（文字列の境界を曖昧にしない）
    };
    mix_byte(static_cast<unsigned char>(objection.type));
    mix_byte(static_cast<unsigned char>(objection.target));
    mix_string(objection.target_move);
    mix_string(objection.evidence_id);
    mix_string(objection.evaluator_version);
    mix_byte(static_cast<unsigned char>(objection.counter_pv.size()));
    for (const auto& move : objection.counter_pv)
        mix_string(move);
    mix_byte(static_cast<unsigned char>(objection.requested_recheck.bits & 0xFFu));
    return hash;
}

/*
{
  "責務": "ObjectionJudge::policy: 採択基準を返す",
  "処理": [ "保持している採択基準を返す" ],
  "引数": { },
  "戻り値": "採択基準",
  "副作用": "なし",
  "エラー": "なし"
}
*/
const JudgePolicy& ObjectionJudge::policy() const noexcept {
    return policy_;
}

/*
{
  "責務": "make_recheck_mask: 成立した異議の対象成分と要求成分を1つのマスクにまとめる",
  "処理": [
    "各異議の対象成分のビットを立てる",
    "requested_recheck のビットを重ねる",
    "下位8ビットだけを残す"
  ],
  "引数": { "accepted": "成立した異議の列" },
  "戻り値": "再評価対象の成分マスク（異議が無ければ 0）",
  "副作用": "なし",
  "エラー": "なし"
}
*/
RecheckMask make_recheck_mask(const std::vector<Objection>& accepted) {
    RecheckMask mask;
    for (const auto& objection : accepted) {
        mask.bits |= component_bit(objection.target);
        mask.bits |= objection.requested_recheck.bits;
    }
    mask.bits &= 0xFFu;
    return mask;
}

/*
{
  "責務": "validate_report: 答申の候補手・評価値・成分・信頼度が使える値かを確かめる",
  "処理": [
    "候補手が空でなく、各候補手名が空でなく評価値が有限値か確かめる",
    "総合値と成分値が有限値か確かめる",
    "成分が重複していないか確かめる",
    "信頼度が0以上1以下か確かめる"
  ],
  "引数": { "report": "検査する答申" },
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "不正なら invalid_argument"
}
*/
void validate_report(const EvaluationReport& report) {
    if (report.candidates.empty())
        throw std::invalid_argument("evaluation report must have at least one candidate");
    if (!std::isfinite(report.total_value))
        throw std::invalid_argument("total_value must be finite");
    if (!is_unit_interval(report.confidence))
        throw std::invalid_argument("report confidence must be finite and within [0, 1]");
    for (const auto& candidate : report.candidates) {
        if (candidate.move.empty() || !std::isfinite(candidate.score))
            throw std::invalid_argument("candidate must have a move name and a finite score");
    }
    std::uint32_t seen_components = 0;
    for (const auto& component : report.components) {
        if (!std::isfinite(component.value))
            throw std::invalid_argument("component value must be finite");
        if ((seen_components & component_bit(component.component)) != 0)
            throw std::invalid_argument("component must not appear twice in a report");
        seen_components |= component_bit(component.component);
    }
}

/*
{
  "責務": "top_move: 答申の首位手を返す。同点なら先頭の候補を優先する",
  "処理": [
    "先頭の候補を首位の初期値にする",
    "より高い評価値が現れたら入れ替える"
  ],
  "引数": { "report": "答申（検査済みであること）" },
  "戻り値": "首位手の名前",
  "副作用": "なし",
  "エラー": "候補が空なら invalid_argument"
}
*/
std::string top_move(const EvaluationReport& report) {
    if (report.candidates.empty())
        throw std::invalid_argument("top_move requires at least one candidate");
    std::size_t best = 0;
    for (std::size_t i = 1; i < report.candidates.size(); ++i) {
        if (report.candidates[i].score > report.candidates[best].score)
            best = i;
    }
    return report.candidates[best].move;
}

/*
{
  "責務": "run_council: 異議を1回の審議で判定し、成立した異議の成分だけを評価器に再評価させ、周回上限と計算量の期限で止める",
  "処理": [
    "審議の上限・初期答申・全異議の値域を検査する",
    "未判定の異議が無ければ NoAcceptedObjection で止める",
    "周回上限に達していれば MaxRounds で止める",
    "未判定の異議を ObjectionJudge で判定し、成立が無ければ NoAcceptedObjection で止める",
    "成立した異議の成分マスクで再評価関数を呼ぶ",
    "再評価の答申を検査し、計算量を加算する",
    "累計が期限を超えたら、その答申を採用せず Deadline で止める",
    "答申を採用して周回を1つ進め、先頭から繰り返す",
    "首位手が初期から変わったかを反転として記録する。評価値は本関数では書き換えない"
  ],
  "引数": {
    "initial": "強い評価器の初期答申",
    "objections": "Critic が出した異議の列",
    "reevaluate": "評価器自身による再評価関数",
    "policy": "採択基準",
    "config": "審議の上限"
  },
  "戻り値": "審議の結果",
  "副作用": "なし（再評価関数の内部の副作用は呼び出し側の責任）",
  "エラー": "設定・答申・異議の値域が不正なら invalid_argument。再評価関数が空・不正な答申を返した場合も invalid_argument"
}
*/
CouncilResult run_council(const EvaluationReport& initial, const std::vector<Objection>& objections,
                          const ReevaluationFn& reevaluate, const JudgePolicy& policy, const CouncilConfig& config) {
    validate_config(config);
    validate_report(initial);
    for (const auto& objection : objections)
        validate_objection(objection);
    if (!reevaluate)
        throw std::invalid_argument("run_council requires a re-evaluation function");

    ObjectionJudge judge(policy);
    CouncilResult result;
    result.final_report = initial;
    const std::string initial_top = top_move(initial);

    std::size_t cursor = 0;
    while (true) {
        if (cursor >= objections.size()) {
            result.stop = StopReason::NoAcceptedObjection;
            break;
        }
        if (result.rounds_used >= config.max_rounds) {
            result.stop = StopReason::MaxRounds;
            break;
        }
        if (result.nodes_used >= config.deadline_nodes) {
            result.stop = StopReason::Deadline;
            break;
        }

        // 未判定の異議だけを今周回で判定する。既出の異議は MergeDuplicate になり、循環しない。
        std::vector<Objection> accepted_now;
        for (; cursor < objections.size(); ++cursor) {
            if (judge.judge(objections[cursor]) == JudgeResult::AcceptObjection)
                accepted_now.push_back(objections[cursor]);
        }
        if (accepted_now.empty()) {
            result.stop = StopReason::NoAcceptedObjection;
            break;
        }

        // 評価器自身に、成立した異議の成分だけを出し直させる。Critic は値を書き換えない。
        const RecheckMask mask = make_recheck_mask(accepted_now);
        ReevaluationResult revised = reevaluate(result.final_report, accepted_now, mask);
        validate_report(revised.report);
        result.nodes_used += revised.nodes_used;
        if (result.nodes_used > config.deadline_nodes) {
            // 期限を超えた再評価の答申は採用しない。直前の答申を保持する。
            result.stop = StopReason::Deadline;
            break;
        }
        result.final_report = std::move(revised.report);
        result.rounds_used += 1;
        result.accepted.insert(result.accepted.end(), accepted_now.begin(), accepted_now.end());
    }

    result.final_top_move = top_move(result.final_report);
    result.reversal = result.final_top_move != initial_top;
    return result;
}

std::vector<Objection> apply_rebuttals(const std::vector<Objection>& accepted, const std::vector<Rebuttal>& rebuttals) {
    std::vector<bool> rebutted(accepted.size(), false);
    std::vector<bool> overruled(accepted.size(), false);
    for (const auto& rebuttal : rebuttals) {
        if (rebuttal.objection_index >= accepted.size())
            throw std::invalid_argument("rebuttal index is out of range");
        if (rebutted[rebuttal.objection_index])
            throw std::invalid_argument("an objection may be rebutted only once");
        if (rebuttal.verdict != RebuttalVerdict::Sustained && rebuttal.verdict != RebuttalVerdict::Overruled)
            throw std::invalid_argument("unknown rebuttal verdict");
        rebutted[rebuttal.objection_index] = true;
        overruled[rebuttal.objection_index] = rebuttal.verdict == RebuttalVerdict::Overruled;
    }

    std::vector<Objection> surviving;
    for (std::size_t i = 0; i < accepted.size(); ++i) {
        if (!overruled[i])
            surviving.push_back(accepted[i]);
    }
    return surviving;
}

} /* namespace kadoka::matsumoto */
