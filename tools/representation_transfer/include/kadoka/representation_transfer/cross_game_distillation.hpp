#pragma once

/*
{
  "責務": { "cross_game_distillation": "別ゲームの教師の出力から抽象 head（概念重み）だけを取り出し、抽象 head 同士の差を蒸留の損失として求める純粋部分を提供する" },
  "依存": ["kadoka/representation_transfer/concept_transfer.hpp（Concept・ConceptWeights・concept_id）", "標準ライブラリのみ"]
}
*/

#include "kadoka/representation_transfer/concept_transfer.hpp"

#include <cstddef>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace kadoka::representation_transfer {

/*
{
  "責務": { "TeacherHead": "教師の出力を、名前（キー）と値の組として保持する" },
  "補足": [
    "キーが抽象概念の識別子（concept_id）と一致する項目が抽象 head になる",
    "それ以外のキーはゲーム固有の head とみなし、抽象 head の抽出で捨てる",
    "ゲーム固有の値（例 将棋の指し手の logit）は負や大きな値でもよく、検証しない"
  ]
}
*/
using TeacherHead = std::map<std::string, double>;

/*
{
  "責務": { "AbstractHeadExtraction": "抽象 head の抽出結果と、捨てたゲーム固有の項目を保持する" },
  "フィールド": {
    "head": "Concept の順に並んだ抽象 head（概念重み）",
    "dropped_keys": "抽象 head に含めず捨てたゲーム固有のキー。キーの昇順"
  },
  "補足": ["dropped_keys が空なら教師の出力は最初から抽象 head だけを含んでいた"]
}
*/
struct AbstractHeadExtraction {
    ConceptWeights head{};
    std::vector<std::string> dropped_keys;
};

/*
{
  "責務": { "is_abstract_head_key": "キーが抽象 head の項目（概念の識別子）かを判定する" },
  "処理": ["全ての Concept の concept_id と比べる"],
  "引数": { "key": "判定するキー" },
  "戻り値": { "is_abstract": "抽象概念の識別子ならtrue" },
  "副作用": {},
  "エラー": {},
  "補足": ["ゲーム固有の行動キーは概念の識別子と衝突しない名前を使う前提とする"]
}
*/
[[nodiscard]] bool is_abstract_head_key(std::string_view key);

/*
{
  "責務": { "game_specific_keys": "教師の出力のうち、抽象 head ではないゲーム固有のキーを列挙する" },
  "処理": ["キーごとに is_abstract_head_key で判定し、そうでないキーを集める"],
  "引数": { "teacher_head": "教師の出力" },
  "戻り値": { "keys": "ゲーム固有のキーの一覧（昇順）" },
  "副作用": {},
  "エラー": {}
}
*/
[[nodiscard]] std::vector<std::string> game_specific_keys(const TeacherHead& teacher_head);

/*
{
  "責務": { "extract_abstract_head": "教師の出力からゲーム固有の項目を除き、抽象 head（概念重み）だけを取り出す" },
  "処理": [
    "抽象 head の項目（概念の識別子）の値が0以上の有限値か確かめる",
    "Concept の順に値を並べ、無い概念があれば抽出できないとする",
    "ゲーム固有のキーは値を見ずに捨て、捨てたキーを記録する"
  ],
  "引数": { "teacher_head": "教師の出力（抽象 head とゲーム固有の項目が混在してよい）" },
  "戻り値": { "extraction": "抽出した抽象 head と捨てたキー。全概念が揃わなければnullopt" },
  "副作用": {},
  "エラー": {
    "invalid_argument": "抽象 head の項目に負・NaN・無限大の値がある"
  },
  "補足": ["ゲーム固有の項目の値は検証しない。抽象 head に混ざらないことは型（ConceptWeights）で保証する"]
}
*/
[[nodiscard]] std::optional<AbstractHeadExtraction> extract_abstract_head(const TeacherHead& teacher_head);

/*
{
  "責務": { "abstract_distillation_loss": "生徒と教師の抽象 head の差を、概念ごとの二乗誤差の平均として求める" },
  "処理": [
    "両方の概念重みが0以上の有限値か確かめる",
    "概念ごとに差の二乗を取り、kConceptCount で平均する"
  ],
  "引数": {
    "student": "生徒の抽象 head",
    "teacher": "教師の抽象 head（extract_abstract_head の結果）"
  },
  "戻り値": { "loss": "0以上の損失。両者が一致すると0" },
  "副作用": {},
  "エラー": {
    "invalid_argument": "どちらかに負・NaN・無限大の重みがある"
  },
  "補足": [
    "概念重みの各要素は0〜1の範囲に収まるため、二乗誤差の平均は概念数に依らない同じ尺度になる",
    "学習の重み付けや係数は学習基盤（未実装。依存: 学習基盤, #292）で決める"
  ]
}
*/
[[nodiscard]] double abstract_distillation_loss(const ConceptWeights& student, const ConceptWeights& teacher);

} // namespace kadoka::representation_transfer
