#include "kadoka/representation_transfer/concept_transfer.hpp"

#include <cmath>
#include <stdexcept>
#include <utility>

namespace kadoka::representation_transfer {
namespace {

/*
{
  "責務": { "validate_weights": "概念重みの各要素が0以上の有限値かを確かめる" },
  "処理": ["各要素が有限値で0以上か確かめる"],
  "引数": { "weights": "検査する概念重み" },
  "戻り値": [],
  "副作用": {},
  "エラー": {
    "invalid_argument": "負または非有限の要素がある"
  }
}
*/
void validate_weights(const ConceptWeights& weights) {
    for (const double weight : weights) {
        if (!std::isfinite(weight) || weight < 0.0)
            throw std::invalid_argument("concept weight must be finite and non-negative");
    }
}

/*
{
  "責務": { "sum_weights": "概念重みの全要素の総和を返す" },
  "処理": ["各要素を足し合わせる"],
  "引数": { "weights": "総和を求める概念重み" },
  "戻り値": { "total": "全要素の和" },
  "副作用": {},
  "エラー": {}
}
*/
double sum_weights(const ConceptWeights& weights) {
    double total = 0.0;
    for (const double weight : weights)
        total += weight;
    return total;
}

} // namespace

/*
{
  "責務": { "concept_id": "概念の安定した識別子を返す" },
  "処理": ["列挙値を添字に変換して識別子を選ぶ"],
  "引数": { "label": "対象の概念" },
  "戻り値": { "id": "概念の識別子。範囲外はunknown" },
  "副作用": {},
  "エラー": {},
  "補足": ["識別子はConceptの順序と対応させる"]
}
*/
std::string_view concept_id(Concept label) {
    switch (label) {
    case Concept::MobilityFutureOptions:
        return "mobility_future_options";
    case Concept::TempoInitiative:
        return "tempo_initiative";
    case Concept::Risk:
        return "risk";
    case Concept::Uncertainty:
        return "uncertainty";
    case Concept::ResourcePreservation:
        return "resource_preservation";
    case Concept::IrreversibleDamage:
        return "irreversible_damage";
    case Concept::TacticalForcing:
        return "tactical_forcing";
    case Concept::LongTermStability:
        return "long_term_stability";
    }
    return "unknown";
}

/*
{
  "責務": { "add": "ゲーム固有の行動に概念重みの規則を1つ登録する" },
  "処理": [
    "ゲーム名と行動キーが空でないか確かめる",
    "重みが有効で、合計が0より大きいか確かめる",
    "同じ組の規則が無いか確かめて登録する"
  ],
  "引数": {
    "game": "ゲーム名",
    "action": "ゲーム固有の行動キー",
    "weights": "概念ごとの重み"
  },
  "戻り値": [],
  "副作用": { "対応表": "規則を1つ追加する" },
  "エラー": {
    "invalid_argument": "空の名前、不正な重み、重複した組"
  }
}
*/
void ConceptMappingTable::add(std::string game, std::string action, const ConceptWeights& weights) {
    if (game.empty() || action.empty())
        throw std::invalid_argument("game and action must be non-empty");
    validate_weights(weights);
    // 全て0の規則は概念を1つも指さないため登録しない。
    if (sum_weights(weights) <= 0.0)
        throw std::invalid_argument("concept weights must not sum to zero");
    auto key = std::make_pair(std::move(game), std::move(action));
    // 同じ行動を2つの規則で写すと結果が一意に決まらないため、上書きせず拒否する。
    if (rules_.contains(key))
        throw std::invalid_argument("duplicate concept mapping rule");
    rules_.emplace(std::move(key), weights);
}

/*
{
  "責務": { "lookup": "ゲーム固有の行動に対応する概念重みを探す" },
  "処理": ["(ゲーム名, 行動キー)の組で規則を探す"],
  "引数": {
    "game": "ゲーム名",
    "action": "行動キー"
  },
  "戻り値": { "weights": "見つかった概念重み。無ければnullopt" },
  "副作用": {},
  "エラー": {}
}
*/
std::optional<ConceptWeights> ConceptMappingTable::lookup(std::string_view game, std::string_view action) const {
    const auto found = rules_.find(std::make_pair(std::string(game), std::string(action)));
    if (found == rules_.end())
        return std::nullopt;
    return found->second;
}

/*
{
  "責務": { "size": "登録されている規則の数を返す" },
  "戻り値": { "count": "規則の数" },
  "副作用": {},
  "エラー": {}
}
*/
std::size_t ConceptMappingTable::size() const {
    return rules_.size();
}

/*
{
  "責務": { "compose_concept_weights": "複数の概念重みを概念ごとに足し合わせ、総和が1になるよう正規化する" },
  "処理": [
    "各重みが有効か確かめる",
    "概念ごとに和を取る",
    "全体の総和が0なら nullopt を返す",
    "総和で割って返す"
  ],
  "引数": { "sources": "合成する概念重みの列" },
  "戻り値": { "composed": "総和1に正規化した概念重み。合成できなければnullopt" },
  "副作用": {},
  "エラー": {
    "invalid_argument": "負または非有限の重みがある"
  },
  "補足": ["列が空、または総和が0のときは0で割らずnullopt を返す"]
}
*/
std::optional<ConceptWeights> compose_concept_weights(std::span<const ConceptWeights> sources) {
    ConceptWeights summed{};
    for (const auto& source : sources) {
        validate_weights(source);
        // 概念ごとに同じ添字の重みを足す。
        for (std::size_t i = 0; i < kConceptCount; ++i)
            summed[i] += source[i];
    }
    const double total = sum_weights(summed);
    // 総和が0のときは正規化できないため、0で割らずに合成不能を返す。
    if (total <= 0.0)
        return std::nullopt;
    for (auto& value : summed)
        value /= total;
    return summed;
}

} // namespace kadoka::representation_transfer
