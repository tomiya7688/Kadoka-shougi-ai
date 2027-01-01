#include "kadoka/melancholy/evidence.hpp"

#include <algorithm>
#include <cmath>
#include <map>
#include <stdexcept>
#include <utility>

namespace kadoka::melancholy {

namespace {

/*
{
  "責務": { "validate_config": "信念更新の設定が有効な範囲にあるかを検査する" },
  "引数": { "config": "検査する設定" },
  "エラー": { "std::invalid_argument": "減衰が (0,1] の外、尺度が正でない、または信念の範囲が不正" }
}
*/
void validate_config(const LedgerConfig& config) {
    if (!(config.correlation_decay > 0.0 && config.correlation_decay <= 1.0)) {
        throw std::invalid_argument("correlation_decay は (0,1] である必要があります（#418）");
    }
    if (!(config.logit_scale > 0.0)) {
        throw std::invalid_argument("logit_scale は正である必要があります（#418）");
    }
    if (!(config.min_confidence > 0.0 && config.max_confidence < 1.0 &&
          config.min_confidence < config.max_confidence)) {
        throw std::invalid_argument("信念の範囲は (0,1) の中で min < max である必要があります（#418）");
    }
}

/*
{
  "責務": { "validate_evidence": "1つの証拠の強さと独立性グループを検査する" },
  "引数": { "item": "検査する証拠" },
  "エラー": { "std::invalid_argument": "strength が [0,1] の外、または独立性グループが空" }
}
*/
void validate_evidence(const Evidence& item) {
    if (!(item.strength >= 0.0 && item.strength <= 1.0)) {
        throw std::invalid_argument("証拠の強さは [0,1] である必要があります（#418）");
    }
    if (item.independence_group.empty()) {
        throw std::invalid_argument("証拠には独立性グループが必要です（#418）");
    }
}

} /* namespace */

/*
{
  "責務": { "update_confidence": "事前の信念と証拠から、相関を減衰させた信念を計算する" },
  "処理": [
    "設定と各証拠を検査する",
    "独立性グループごとに強さの降順で decay^k を掛けて符号付きに合計する",
    "prior のロジットに尺度を掛けた正味値を加え、シグモイドで戻して範囲に収める"
  ],
  "引数": {
    "prior": "事前の信念。(0,1) の開区間",
    "evidence": "対象仮説（#418）の証拠の列",
    "config": "信念更新の設定"
  },
  "戻り値": { "confidence": "更新後の信念" },
  "エラー": { "std::invalid_argument": "prior・証拠・設定のいずれかが不正" },
  "副作用": ["なし"]
}
*/
double update_confidence(double prior, std::span<const Evidence> evidence, const LedgerConfig& config) {
    if (!(prior > 0.0 && prior < 1.0)) {
        throw std::invalid_argument("事前の信念は (0,1) の開区間である必要があります（#418）");
    }
    validate_config(config);

    /* 独立性グループ名で分けて、同じ根拠の証拠をまとめる（std::map で順序を固定する）。 */
    std::map<std::string, std::vector<const Evidence*>> groups;
    for (const Evidence& item : evidence) {
        validate_evidence(item);
        groups[item.independence_group].push_back(&item);
    }

    double net = 0.0;
    for (auto& group : groups) {
        auto& items = group.second;
        std::stable_sort(items.begin(), items.end(),
                         [](const Evidence* lhs, const Evidence* rhs) { return lhs->strength > rhs->strength; });
        double weight = 1.0;
        for (const Evidence* item : items) {
            const double sign = item->direction == EvidenceDirection::Support ? 1.0 : -1.0;
            net += sign * item->strength * weight;
            weight *= config.correlation_decay;
        }
    }

    const double prior_logit = std::log(prior / (1.0 - prior));
    const double logit = prior_logit + config.logit_scale * net;
    const double confidence = 1.0 / (1.0 + std::exp(-logit));
    return std::clamp(confidence, config.min_confidence, config.max_confidence);
}

/*
{
  "責務": { "EvidenceLedger::add": "証拠を検査して台帳へ追加する" },
  "引数": { "evidence": "追加する証拠" },
  "エラー": { "std::invalid_argument": "strength が [0,1] の外、または独立性グループが空" },
  "副作用": ["台帳へ追加する"]
}
*/
void EvidenceLedger::add(Evidence evidence) {
    validate_evidence(evidence);
    items_.push_back(std::move(evidence));
}

/*
{
  "責務": { "EvidenceLedger::for_hypothesis": "1仮説（#418）の証拠を追加された順に返す" },
  "引数": { "hypothesis_id": "対象の仮説（#418）の識別子" },
  "戻り値": { "evidence": "その仮説（#418）の証拠の列（コピー）" }
}
*/
std::vector<Evidence> EvidenceLedger::for_hypothesis(std::uint32_t hypothesis_id) const {
    std::vector<Evidence> result;
    for (const Evidence& item : items_) {
        if (item.hypothesis_id == hypothesis_id) {
            result.push_back(item);
        }
    }
    return result;
}

/*
{
  "責務": { "EvidenceLedger::counterexamples": "1仮説（#418）の反証の数を返す" },
  "引数": { "hypothesis_id": "対象の仮説（#418）の識別子" },
  "戻り値": { "count": "Refute の証拠の数" }
}
*/
std::size_t EvidenceLedger::counterexamples(std::uint32_t hypothesis_id) const {
    return static_cast<std::size_t>(std::count_if(items_.begin(), items_.end(), [hypothesis_id](const Evidence& item) {
        return item.hypothesis_id == hypothesis_id && item.direction == EvidenceDirection::Refute;
    }));
}

} /* namespace kadoka::melancholy */
