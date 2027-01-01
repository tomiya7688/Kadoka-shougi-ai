#pragma once

/*
{
  "責務": { "concept_transfer": "5ゲーム固有の行動を、ゲーム非依存の抽象概念の重みへ写す対応表と、概念ごとの重みの合成（和と正規化）を提供する" },
  "依存": ["標準ライブラリのみ"]
}
*/

#include <array>
#include <cstddef>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>

namespace kadoka::representation_transfer {

/*
{
  "責務": { "Concept": "Issue #258で定めた抽象概念の候補8種を列挙する" },
  "補足": ["値の順序はConceptWeightsの添字と一致する。増減するときはkConceptCountとconcept_idを同時に直す"]
}
*/
enum class Concept : std::size_t {
    MobilityFutureOptions = 0,
    TempoInitiative = 1,
    Risk = 2,
    Uncertainty = 3,
    ResourcePreservation = 4,
    IrreversibleDamage = 5,
    TacticalForcing = 6,
    LongTermStability = 7,
};

/*
{
  "責務": { "kConceptCount": "抽象概念の個数を表す" },
  "補足": ["ConceptWeightsの要素数とConceptの列挙数に一致させる"]
}
*/
inline constexpr std::size_t kConceptCount = 8;

/*
{
  "責務": { "ConceptWeights": "概念ごとの重みをConceptの値の順に保持する" },
  "補足": ["各要素は0以上の有限値。合成後の結果は総和が1になる"]
}
*/
using ConceptWeights = std::array<double, kConceptCount>;

/*
{
  "責務": { "concept_id": "概念の安定した識別子（対応表や外部データで使う英字名）を返す" },
  "処理": ["列挙値に対応する識別子を選ぶ"],
  "引数": { "label": "対象の概念" },
  "戻り値": { "id": "例 mobility_future_options。範囲外の値は unknown" },
  "副作用": {},
  "エラー": {},
  "補足": ["識別子は外部データとの対応に使うため変更しない"]
}
*/
[[nodiscard]] std::string_view concept_id(Concept label);

/*
{
  "責務": { "ConceptMappingTable": "ゲーム固有の行動を、ゲーム非依存の概念重みへ写す対応表を保持する" },
  "フィールド": {
    "rules_": "(ゲーム名, 行動キー) から概念重みへの対応。同じ組は1つだけ持つ"
  },
  "処理": ["規則を検証して登録する", "組で規則を探す", "登録数を返す"],
  "補足": ["表に無い行動は概念を持たない扱いとし、呼び出し側が決める。既定の規則は持たない"]
}
*/
class ConceptMappingTable {
  public:
    /*
    {
      "責務": { "add": "ゲーム固有の行動に概念重みの規則を1つ登録する" },
      "処理": [
        "ゲーム名と行動キーが空でないか確かめる",
        "重みが0以上の有限値で、合計が0より大きいか確かめる",
        "同じ組の規則が無いか確かめて登録する"
      ],
      "引数": {
        "game": "ゲーム名（例 shogi）",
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
    void add(std::string game, std::string action, const ConceptWeights& weights);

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
    [[nodiscard]] std::optional<ConceptWeights> lookup(std::string_view game, std::string_view action) const;

    /*
    {
      "責務": { "size": "登録されている規則の数を返す" },
      "戻り値": { "count": "規則の数" },
      "副作用": {},
      "エラー": {}
    }
    */
    [[nodiscard]] std::size_t size() const;

  private:
    // (ゲーム名, 行動キー) の組から概念重みへの対応。同じ組は1つだけ持つ。
    std::map<std::pair<std::string, std::string>, ConceptWeights> rules_;
};

/*
{
  "責務": { "compose_concept_weights": "複数の概念重みを概念ごとに足し合わせ、総和が1になるよう正規化する" },
  "処理": [
    "各重みが0以上の有限値か確かめる",
    "概念ごとに和を取る",
    "全体の総和が0なら合成できないとしてnullopt を返す",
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
[[nodiscard]] std::optional<ConceptWeights> compose_concept_weights(std::span<const ConceptWeights> sources);

} // namespace kadoka::representation_transfer
