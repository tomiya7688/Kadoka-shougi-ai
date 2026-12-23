#include "kadoka/ai_package/hypothesis_ledger.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <map>
#include <numeric>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace kadoka::shogi::ai_package {
namespace {

/*
{
  "責務": {
    "is_active_status": "有効な主張として扱う状態か（探索予算と順位付けの対象か）を判定する"
  },
  "引数": {
    "status": "判定する状態"
  },
  "戻り値": {
    "active": "PROPOSED・ACTIVE・SUPPORTED・WEAKENEDならtrue"
  },
  "副作用": {
    "なし": "外部状態を使わない"
  }
}
*/
bool is_active_status(HypothesisStatus status) noexcept {
    return status == HypothesisStatus::Proposed || status == HypothesisStatus::Active ||
           status == HypothesisStatus::Supported || status == HypothesisStatus::Weakened;
}

/*
{
  "責務": {
    "require_finite": "値が有限であることを検査し、そうでなければ構造化された例外を投げる"
  },
  "引数": {
    "value": "検査する値",
    "field": "項目名"
  },
  "エラー": {
    "NonFiniteValue": "NaNまたは無限大"
  },
  "副作用": {
    "なし": "外部状態を使わない"
  }
}
*/
void require_finite(double value, const char* field) {
    if (!std::isfinite(value)) {
        throw HypothesisError(HypothesisErrorCode::NonFiniteValue, field, "値は有限である必要があります");
    }
}

/*
{
  "責務": {
    "require_unit_range": "値が有限かつ0以上1以下であることを検査する"
  },
  "引数": {
    "value": "検査する値",
    "field": "項目名"
  },
  "エラー": {
    "NonFiniteValue": "NaNまたは無限大",
    "OutOfRange": "0から1の範囲外"
  },
  "副作用": {
    "なし": "外部状態を使わない"
  }
}
*/
void require_unit_range(double value, const char* field) {
    require_finite(value, field);
    if (value < 0.0 || value > 1.0) {
        throw HypothesisError(HypothesisErrorCode::OutOfRange, field, "値は0以上1以下である必要があります");
    }
}

/*
{
  "責務": {
    "require_nonempty": "文字列が空でないことを検査する"
  },
  "引数": {
    "text": "検査する文字列",
    "code": "空の時の失敗種別",
    "field": "項目名"
  },
  "エラー": {
    "（code）": "空の文字列"
  },
  "副作用": {
    "なし": "外部状態を使わない"
  }
}
*/
void require_nonempty(const std::string& text, HypothesisErrorCode code, const char* field) {
    if (text.empty()) {
        throw HypothesisError(code, field, "空にできません");
    }
}

/*
{
  "責務": {
    "validate_claim_input": "主張・範囲・予測の入力を検査する（台帳は変更しない）"
  },
  "処理": [
    "1: 主張と範囲が空でないかを確かめる",
    "2: 予測が1件以上あり、検査名と期待観測が空でないかを確かめる"
  ],
  "引数": {
    "claim": "主張の文",
    "scope": "範囲",
    "predictions": "予測の一覧"
  },
  "エラー": {
    "EmptyClaim": "主張が空",
    "EmptyScope": "範囲が空",
    "MissingPrediction": "予測が0件",
    "EmptyPredictionText": "予測の文字列が空"
  },
  "副作用": {
    "なし": "外部状態を使わない"
  }
}
*/
void validate_claim_input(const std::string& claim, const std::string& scope,
                          const std::vector<Prediction>& predictions) {
    require_nonempty(claim, HypothesisErrorCode::EmptyClaim, "claim");
    require_nonempty(scope, HypothesisErrorCode::EmptyScope, "scope");
    if (predictions.empty()) {
        throw HypothesisError(HypothesisErrorCode::MissingPrediction, "predictions", "主張には予測が1件以上必要です");
    }
    for (const Prediction& prediction : predictions) {
        require_nonempty(prediction.test, HypothesisErrorCode::EmptyPredictionText, "predictions.test");
        require_nonempty(prediction.expected_observation, HypothesisErrorCode::EmptyPredictionText,
                         "predictions.expected_observation");
    }
}

/*
{
  "責務": {
    "aggregate_direction": "指定方向の証拠を独立グループごとに減衰させながら合計する（相関の補正）"
  },
  "処理": [
    "1: 方向が一致する証拠を群ごとに集める（群の順序は名前順で固定）",
    "2: 各群を強い順に並べ、k件目に decay^k を掛けて加算する"
  ],
  "引数": {
    "evidence": "主張の証拠の一覧",
    "direction": "集計する方向"
  },
  "戻り値": {
    "total": "減衰後の合計（0以上）"
  },
  "副作用": {
    "なし": "外部状態を使わない"
  }
}
*/
double aggregate_direction(const std::vector<Evidence>& evidence, EvidenceDirection direction) {
    std::map<std::string, std::vector<double>> groups;
    for (const Evidence& item : evidence) {
        if (item.direction == direction) {
            groups[item.independence_group].push_back(item.strength);
        }
    }
    double total = 0.0;
    for (auto& entry : groups) {
        std::vector<double>& strengths = entry.second;
        std::sort(strengths.begin(), strengths.end(), [](double lhs, double rhs) { return lhs > rhs; });
        double weight = 1.0;
        for (double strength : strengths) {
            total += strength * weight;
            weight *= kSameGroupDecay;
        }
    }
    return total;
}

/*
{
  "責務": {
    "compute_confidence": "事前信念と減衰後の支持・反証から信念を求める。厳密な事後確率とは呼ばない"
  },
  "処理": [
    "1: 支持の合計Sと反証の合計Rを求める",
    "2: (事前信念 * 事前の重み + S) / (事前の重み + S + R) を返す"
  ],
  "引数": {
    "hypothesis": "信念を求める主張"
  },
  "戻り値": {
    "confidence": "0以上1以下の信念"
  },
  "副作用": {
    "なし": "外部状態を使わない"
  }
}
*/
double compute_confidence(const Hypothesis& hypothesis) {
    const double support = aggregate_direction(hypothesis.evidence, EvidenceDirection::Support);
    const double refute = aggregate_direction(hypothesis.evidence, EvidenceDirection::Refute);
    return (hypothesis.prior * kPriorWeight + support) / (kPriorWeight + support + refute);
}

/*
{
  "責務": {
    "validate_falsification": "反証の記録を検査する（台帳は変更しない）"
  },
  "引数": {
    "record": "検査する反証の記録",
    "predictions_count": "対象の主張の予測の件数",
    "self_id": "反証する主張のid（自己説明を防ぐため）",
    "exists": "説明する主張が存在するかを返す関数"
  },
  "エラー": {
    "InvalidFalsification": "予測の添字が範囲外、反例が空、説明する主張が無い、または自己参照"
  },
  "副作用": {
    "なし": "外部状態を使わない"
  }
}
*/
template <class Exists>
void validate_falsification(const Falsification& record, std::size_t predictions_count, std::uint64_t self_id,
                            Exists&& exists) {
    if (record.failed_prediction >= predictions_count) {
        throw HypothesisError(HypothesisErrorCode::InvalidFalsification, "failed_prediction",
                              "外れた予測の添字が予測の範囲外です");
    }
    if (record.counterexample.empty()) {
        throw HypothesisError(HypothesisErrorCode::InvalidFalsification, "counterexample",
                              "反例の説明は空にできません");
    }
    if (record.explained_by.has_value()) {
        if (*record.explained_by == self_id || !exists(*record.explained_by)) {
            throw HypothesisError(HypothesisErrorCode::InvalidFalsification, "explained_by",
                                  "説明する主張は存在し、自分自身ではない必要があります");
        }
    }
}

} /* namespace */

/*
{
  "責務": "例外の失敗種別・項目名・説明文を保持する",
  "引数": {
    "code": "失敗の種別",
    "field": "項目名",
    "message": "説明文"
  }
}
*/
HypothesisError::HypothesisError(HypothesisErrorCode code, std::string field, const std::string& message)
    : std::invalid_argument(field.empty() ? message : field + ": " + message), code_(code), field_(std::move(field)) {}

/*
{
  "責務": {
    "to_string": "主張の種類を英字の名前へ変換する"
  },
  "引数": {
    "type": "変換する種類"
  },
  "戻り値": {
    "text": "英字の名前（未知の値はunknown）"
  }
}
*/
std::string_view to_string(HypothesisType type) noexcept {
    switch (type) {
    case HypothesisType::Strategic:
        return "strategic";
    case HypothesisType::Tactical:
        return "tactical";
    case HypothesisType::OpponentIntent:
        return "opponent_intent";
    case HypothesisType::Causal:
        return "causal";
    case HypothesisType::Comparative:
        return "comparative";
    }
    return "unknown";
}

/*
{
  "責務": {
    "to_string": "主張の状態を英字の名前へ変換する"
  },
  "引数": {
    "status": "変換する状態"
  },
  "戻り値": {
    "text": "英字の名前（未知の値はunknown）"
  }
}
*/
std::string_view to_string(HypothesisStatus status) noexcept {
    switch (status) {
    case HypothesisStatus::Proposed:
        return "proposed";
    case HypothesisStatus::Active:
        return "active";
    case HypothesisStatus::Supported:
        return "supported";
    case HypothesisStatus::Weakened:
        return "weakened";
    case HypothesisStatus::Falsified:
        return "falsified";
    case HypothesisStatus::Revised:
        return "revised";
    case HypothesisStatus::Dormant:
        return "dormant";
    }
    return "unknown";
}

/*
{
  "責務": {
    "split_budget": "総予算を配分比率で割り、端数を最大剰余法で配分する"
  },
  "処理": [
    "1: 総量を100で割った商と余りから、各役割の床値と剰余を整数だけで求める",
    "2: 不足分を剰余の大きい順（同じなら役割の順）に1ずつ配る"
  ],
  "引数": {
    "total": "配分する総量（0以上）"
  },
  "戻り値": {
    "split": "役割ごとの配分（合計はtotalと一致）"
  },
  "副作用": {
    "なし": "外部状態を使わない"
  }
}
*/
BudgetSplit split_budget(std::uint64_t total) {
    const std::uint64_t sum_percent =
        std::accumulate(kBudgetSplitPercent.begin(), kBudgetSplitPercent.end(), std::uint64_t{0});
    static_assert(kBudgetSplitPercent.size() == 5);
    const std::uint64_t quotient = total / sum_percent;
    const std::uint64_t remainder = total % sum_percent;

    std::array<std::uint64_t, 5> shares{};
    std::array<std::uint64_t, 5> leftovers{};
    std::uint64_t assigned = 0;
    for (std::size_t i = 0; i < shares.size(); ++i) {
        const std::uint64_t percent = kBudgetSplitPercent[i];
        shares[i] = quotient * percent + (remainder * percent) / sum_percent;
        leftovers[i] = (remainder * percent) % sum_percent;
        assigned += shares[i];
    }

    std::vector<std::size_t> order(shares.size());
    std::iota(order.begin(), order.end(), std::size_t{0});
    std::stable_sort(order.begin(), order.end(),
                     [&leftovers](std::size_t lhs, std::size_t rhs) { return leftovers[lhs] > leftovers[rhs]; });
    const std::uint64_t extra = total - assigned;
    for (std::uint64_t k = 0; k < extra; ++k) {
        ++shares[order[static_cast<std::size_t>(k)]];
    }

    BudgetSplit split;
    split.generation = shares[0];
    split.support = shares[1];
    split.falsification = shares[2];
    split.alternatives = shares[3];
    split.synthesis = shares[4];
    return split;
}

/*
{
  "責務": {
    "falsification_value": "反証検査の価値を FalsificationValue = P * Impact * Confidence / Cost で求める"
  },
  "処理": [
    "1: 各値が有限で範囲内かを検査する",
    "2: コストが正かを検査する",
    "3: 式で価値を計算する"
  ],
  "引数": {
    "falsify_probability": "検査が反例を見つける確率（0以上1以下）",
    "decision_impact": "主張が意思決定に与える影響（0以上の有限値）",
    "confidence": "現在の信念（0以上1以下）",
    "test_cost": "検査の費用（正の有限値）"
  },
  "戻り値": {
    "value": "反証検査の価値"
  },
  "エラー": {
    "NonFiniteValue": "有限でない値",
    "OutOfRange": "確率・信念・影響が範囲外",
    "NonPositiveCost": "費用が0以下"
  }
}
*/
double falsification_value(double falsify_probability, double decision_impact, double confidence, double test_cost) {
    require_unit_range(falsify_probability, "falsify_probability");
    require_unit_range(confidence, "confidence");
    require_finite(decision_impact, "decision_impact");
    require_finite(test_cost, "test_cost");
    if (decision_impact < 0.0) {
        throw HypothesisError(HypothesisErrorCode::OutOfRange, "decision_impact", "影響は0以上である必要があります");
    }
    if (test_cost <= 0.0) {
        throw HypothesisError(HypothesisErrorCode::NonPositiveCost, "test_cost", "費用は正である必要があります");
    }
    return falsify_probability * decision_impact * confidence / test_cost;
}

/*
{
  "責務": "同時に有効な主張の上限を受け取って空の台帳を作る",
  "引数": {
    "active_budget": "有効な主張の上限（1以上）"
  },
  "エラー": {
    "OutOfRange": "上限が0"
  }
}
*/
HypothesisLedger::HypothesisLedger(std::size_t active_budget) : active_budget_(active_budget) {
    if (active_budget_ == 0) {
        throw HypothesisError(HypothesisErrorCode::OutOfRange, "active_budget", "有効な主張の上限は1以上が必要です");
    }
}

/*
{
  "責務": "新しい主張を登録する。同一の主張は既存の記録を返し、反証済みの同一主張は再提案として拒否する",
  "処理": [
    "1: 入力を検査する",
    "2: 反証済みの同一（種類・主張・範囲）があれば再提案として返す",
    "3: 同じ種類・主張・範囲の既存があればそのidを返す",
    "4: 有効な主張が上限未満ならPROPOSED、以上ならDORMANTで保存する"
  ],
  "引数": {
    "input": "登録する主張"
  },
  "戻り値": {
    "result": "登録の種別と対象のid"
  },
  "副作用": {
    "hypotheses": "新規の場合に1件追加する"
  },
  "エラー": {
    "EmptyClaim": "主張が空",
    "EmptyScope": "範囲が空",
    "MissingPrediction": "予測が0件",
    "EmptyPredictionText": "予測の検査名または期待観測が空",
    "NonFiniteValue": "事前信念が有限でない",
    "OutOfRange": "事前信念が0から1の範囲外"
  }
}
*/
ProposeResult HypothesisLedger::propose(NewHypothesis input) {
    validate_claim_input(input.claim, input.scope, input.predictions);
    require_unit_range(input.prior, "prior");

    if (const auto falsified = find_falsified(input.type, input.claim, input.scope)) {
        return ProposeResult{ProposeKind::RecalledFalsified, *falsified};
    }
    for (const Hypothesis& existing : hypotheses_) {
        if (existing.type == input.type && existing.claim == input.claim && existing.scope == input.scope &&
            existing.status != HypothesisStatus::Falsified) {
            return ProposeResult{ProposeKind::Duplicate, existing.id};
        }
    }

    std::size_t active_count = 0;
    for (const Hypothesis& existing : hypotheses_) {
        if (is_active_status(existing.status)) {
            ++active_count;
        }
    }

    Hypothesis created;
    created.id = next_id_++;
    created.type = input.type;
    created.claim = std::move(input.claim);
    created.scope = std::move(input.scope);
    created.prior = input.prior;
    created.predictions = std::move(input.predictions);
    created.status = active_count < active_budget_ ? HypothesisStatus::Proposed : HypothesisStatus::Dormant;
    created.created_at_ply = input.created_at_ply;
    created.confidence = compute_confidence(created);
    const std::uint64_t id = created.id;
    hypotheses_.push_back(std::move(created));
    return ProposeResult{ProposeKind::Created, id};
}

/*
{
  "責務": "主張に証拠を1件追加し、信念と状態を更新する",
  "処理": [
    "1: 証拠と対象を検査する（失敗時は変えない）",
    "2: 証拠を追加する",
    "3: 信念を再計算する",
    "4: 休眠以外の有効な主張は、信念に応じてSUPPORTED・WEAKENED・ACTIVEにする"
  ],
  "引数": {
    "id": "対象の主張のid",
    "evidence": "追加する証拠"
  },
  "副作用": {
    "hypotheses": "証拠・信念・状態を更新する"
  },
  "エラー": {
    "UnknownHypothesis": "idが存在しない",
    "InvalidState": "反証済み・改訂済みの主張",
    "NonFiniteValue": "強さが有限でない",
    "OutOfRange": "強さが0から1の範囲外",
    "EmptySource": "出どころが空",
    "EmptyIndependenceGroup": "独立グループが空"
  }
}
*/
void HypothesisLedger::add_evidence(std::uint64_t id, const Evidence& evidence) {
    const auto index = index_of(id);
    if (!index) {
        throw HypothesisError(HypothesisErrorCode::UnknownHypothesis, "id", "主張が存在しません");
    }
    Hypothesis& target = hypotheses_[*index];
    if (target.status == HypothesisStatus::Falsified || target.status == HypothesisStatus::Revised) {
        throw HypothesisError(HypothesisErrorCode::InvalidState, "status",
                              "反証済みまたは改訂済みの主張には証拠を追加できません");
    }
    require_unit_range(evidence.strength, "strength");
    require_nonempty(evidence.source, HypothesisErrorCode::EmptySource, "source");
    require_nonempty(evidence.independence_group, HypothesisErrorCode::EmptyIndependenceGroup, "independence_group");

    target.evidence.push_back(evidence);
    target.confidence = compute_confidence(target);
    if (target.status == HypothesisStatus::Dormant) {
        return;
    }
    if (target.confidence >= kSupportedThreshold) {
        target.status = HypothesisStatus::Supported;
    } else if (target.confidence < kWeakenedThreshold) {
        target.status = HypothesisStatus::Weakened;
    } else {
        target.status = HypothesisStatus::Active;
    }
}

/*
{
  "責務": "主張を反証済みにし、反例の記録を残す（主張は削除しない）",
  "処理": [
    "1: 対象の状態と反証の記録を検査する",
    "2: 反証の記録と状態FALSIFIEDを保存する"
  ],
  "引数": {
    "id": "反証する主張のid",
    "record": "反証の記録"
  },
  "副作用": {
    "hypotheses": "状態と反証の記録を更新する"
  },
  "エラー": {
    "UnknownHypothesis": "idが存在しない",
    "InvalidState": "既に反証済み、または改訂済み",
    "InvalidFalsification": "外れた予測の添字が範囲外、または反例が空、または説明する主張が存在しない"
  }
}
*/
void HypothesisLedger::falsify(std::uint64_t id, const Falsification& record) {
    const auto index = index_of(id);
    if (!index) {
        throw HypothesisError(HypothesisErrorCode::UnknownHypothesis, "id", "主張が存在しません");
    }
    Hypothesis& target = hypotheses_[*index];
    if (target.status == HypothesisStatus::Falsified || target.status == HypothesisStatus::Revised) {
        throw HypothesisError(HypothesisErrorCode::InvalidState, "status",
                              "反証済みまたは改訂済みの主張は反証できません");
    }
    validate_falsification(record, target.predictions.size(), id,
                           [this](std::uint64_t other) { return index_of(other).has_value(); });
    target.falsification = record;
    target.status = HypothesisStatus::Falsified;
}

/*
{
  "責務": "主張を改訂し、条件を狭めた新しい主張を世代つきで作る。元の主張はREVISEDにする",
  "処理": [
    "1: 元の状態を検査し、主張または範囲が変わっていることを確かめる",
    "2: 元の主張をREVISEDにする（有効な数の計算より先に行う）",
    "3: 新しい主張を予測つきで登録し、信念は元の信念を事前値として引き継ぐ",
    "4: 系譜として親idと世代を残す"
  ],
  "引数": {
    "id": "改訂元の主張のid",
    "claim": "改訂後の主張の文",
    "scope": "改訂後の範囲",
    "predictions": "改訂後の予測（1件以上）",
    "ply": "改訂が行われた手数"
  },
  "戻り値": {
    "id": "新しい主張のid"
  },
  "副作用": {
    "hypotheses": "新しい主張を追加し、元の主張の状態を変える"
  },
  "エラー": {
    "UnknownHypothesis": "idが存在しない",
    "InvalidState": "反証済みまたは改訂済み",
    "NoChangeInRevision": "主張と範囲が元と同じ",
    "EmptyClaim": "主張が空",
    "EmptyScope": "範囲が空",
    "MissingPrediction": "予測が0件",
    "EmptyPredictionText": "予測の検査名または期待観測が空"
  }
}
*/
std::uint64_t HypothesisLedger::revise(std::uint64_t id, const std::string& claim, const std::string& scope,
                                       const std::vector<Prediction>& predictions, std::uint32_t ply) {
    const auto index = index_of(id);
    if (!index) {
        throw HypothesisError(HypothesisErrorCode::UnknownHypothesis, "id", "主張が存在しません");
    }
    Hypothesis& parent = hypotheses_[*index];
    if (parent.status == HypothesisStatus::Falsified || parent.status == HypothesisStatus::Revised) {
        throw HypothesisError(HypothesisErrorCode::InvalidState, "status",
                              "反証済みまたは改訂済みの主張は改訂できません");
    }
    validate_claim_input(claim, scope, predictions);
    if (parent.claim == claim && parent.scope == scope) {
        throw HypothesisError(HypothesisErrorCode::NoChangeInRevision, "claim",
                              "改訂は主張または範囲を変える必要があります");
    }

    const double inherited_prior = compute_confidence(parent);
    const HypothesisType type = parent.type;
    const std::uint32_t generation = parent.revision_generation + 1;
    parent.status = HypothesisStatus::Revised;

    std::size_t active_count = 0;
    for (const Hypothesis& existing : hypotheses_) {
        if (is_active_status(existing.status)) {
            ++active_count;
        }
    }

    Hypothesis revised;
    revised.id = next_id_++;
    revised.type = type;
    revised.claim = claim;
    revised.scope = scope;
    revised.prior = inherited_prior;
    revised.predictions = predictions;
    revised.status = active_count < active_budget_ ? HypothesisStatus::Proposed : HypothesisStatus::Dormant;
    revised.parent_id = id;
    revised.revision_generation = generation;
    revised.created_at_ply = ply;
    revised.confidence = compute_confidence(revised);
    const std::uint64_t new_id = revised.id;
    hypotheses_.push_back(std::move(revised));
    return new_id;
}

/*
{
  "責務": "idで主張を取り出す",
  "引数": {
    "id": "主張のid"
  },
  "戻り値": {
    "hypothesis": "主張の参照"
  },
  "エラー": {
    "UnknownHypothesis": "idが存在しない"
  }
}
*/
const Hypothesis& HypothesisLedger::get(std::uint64_t id) const {
    const auto index = index_of(id);
    if (!index) {
        throw HypothesisError(HypothesisErrorCode::UnknownHypothesis, "id", "主張が存在しません");
    }
    return hypotheses_[*index];
}

/*
{
  "責務": "有効な主張（PROPOSED・ACTIVE・SUPPORTED・WEAKENED）のidを信念の高い順に返す",
  "処理": [
    "1: 対象の状態を満たす主張を集める",
    "2: 信念の降順、同じなら id の昇順で並べる"
  ],
  "戻り値": {
    "ids": "有効な主張のid（順位つき）"
  },
  "副作用": {
    "なし": "台帳を変えない"
  }
}
*/
std::vector<std::uint64_t> HypothesisLedger::ranked_active() const {
    std::vector<const Hypothesis*> active;
    for (const Hypothesis& item : hypotheses_) {
        if (is_active_status(item.status)) {
            active.push_back(&item);
        }
    }
    std::stable_sort(active.begin(), active.end(), [](const Hypothesis* lhs, const Hypothesis* rhs) {
        if (lhs->confidence != rhs->confidence) {
            return lhs->confidence > rhs->confidence;
        }
        return lhs->id < rhs->id;
    });
    std::vector<std::uint64_t> ids;
    ids.reserve(active.size());
    for (const Hypothesis* item : active) {
        ids.push_back(item->id);
    }
    return ids;
}

/*
{
  "責務": "最有力の有効な主張を返す。反証予算は先ずこの主張へ向ける",
  "戻り値": {
    "id": "最有力の主張のid（無ければnullopt）"
  },
  "副作用": {
    "なし": "台帳を変えない"
  }
}
*/
std::optional<std::uint64_t> HypothesisLedger::leading() const {
    const std::vector<std::uint64_t> ids = ranked_active();
    if (ids.empty()) {
        return std::nullopt;
    }
    return ids.front();
}

/*
{
  "責務": "同じ種類・主張・範囲の反証済みの主張があるかを調べる（再提案の防止）",
  "引数": {
    "type": "主張の種類",
    "claim": "主張の文",
    "scope": "範囲"
  },
  "戻り値": {
    "id": "反証済みの主張のid（無ければnullopt）"
  },
  "副作用": {
    "なし": "台帳を変えない"
  }
}
*/
std::optional<std::uint64_t> HypothesisLedger::find_falsified(HypothesisType type, const std::string& claim,
                                                              const std::string& scope) const {
    for (const Hypothesis& item : hypotheses_) {
        if (item.status == HypothesisStatus::Falsified && item.type == type && item.claim == claim &&
            item.scope == scope) {
            return item.id;
        }
    }
    return std::nullopt;
}

/*
{
  "責務": "idから台帳内の位置を探す",
  "引数": {
    "id": "主張のid"
  },
  "戻り値": {
    "index": "位置（無ければnullopt）"
  },
  "副作用": {
    "なし": "台帳を変えない"
  },
  "補足": [
    "idは1から連番で払い出し、削除しないため位置はid-1に一致する。念のため照合する"
  ]
}
*/
std::optional<std::size_t> HypothesisLedger::index_of(std::uint64_t id) const {
    if (id == 0 || id > hypotheses_.size()) {
        return std::nullopt;
    }
    const std::size_t index = static_cast<std::size_t>(id - 1);
    if (hypotheses_[index].id != id) {
        return std::nullopt;
    }
    return index;
}

} /* namespace kadoka::shogi::ai_package */
