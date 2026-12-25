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

/*
{
  "責務": { "ScratchBaselineComparison": "別ゲーム教師からの転移（蒸留）の損失を、scratch baseline（教師なしの学習）の損失と並べて保持する" },
  "フィールド": {
    "transfer_loss": "転移（蒸留）を使った場合の損失。小さいほど良い",
    "scratch_loss": "scratch baseline の損失。小さいほど良い",
    "margin": "負の転移とみなすまでの許容差（0以上）。呼び出し側が明示する",
    "negative_transfer": "転移が scratch baseline より許容差を超えて悪い（負の転移）ならtrue"
  },
  "補足": [
    "scratch_loss を必ず持つため、比較せずに転移の結果だけを記録する型にはならない（#292 の完了条件）",
    "許容差を省略した既定版（compare_with_scratch_baseline の2引数版）は kDefaultNegativeTransferMargin を使う（仮の値。#292）"
  ]
}
*/
struct ScratchBaselineComparison {
    double transfer_loss = 0.0;
    double scratch_loss = 0.0;
    double margin = 0.0;
    bool negative_transfer = false;
};

/*
{
  "責務": { "kDefaultNegativeTransferMargin": "負の転移を判定する既定の許容差を与える（仮の値。#292）" },
  "値": 0.0,
  "補足": [
    "0は厳密比較（転移の損失が scratch を1つでも上回れば負の転移）。負の転移を見逃さない安全側の既定値",
    "仮の値: 学習の揺らぎ（seed 間のばらつき）は学習基盤が未実装のため測れない。測定後に #292 で見直す",
    "退けた案: 0.01 など固定の正値（揺らぎの測定が無く根拠が無い）、相対許容差（scratch の損失の尺度が未確定）"
  ]
}
*/
inline constexpr double kDefaultNegativeTransferMargin = 0.0;

/*
{
  "責務": { "compare_with_scratch_baseline": "転移の損失を scratch baseline の損失と比べ、負の転移かを判定する" },
  "処理": [
    "転移の損失・scratch の損失・許容差が0以上の有限値か確かめる",
    "転移の損失が scratch の損失に許容差を足した値より大きければ負の転移とする"
  ],
  "引数": {
    "transfer_loss": "転移（蒸留）を使った場合の損失",
    "scratch_loss": "scratch baseline の損失",
    "margin": "負の転移とみなす許容差。0で厳密比較になる"
  },
  "戻り値": { "comparison": "両方の損失・許容差・負の転移の判定" },
  "副作用": {},
  "エラー": {
    "invalid_argument": "いずれかが負・NaN・無限大である"
  },
  "補足": ["損失は小さいほど良いため、転移の方が大きいことを負の転移とする（指標の向きは呼び出し側で揃える）"]
}
*/
[[nodiscard]] ScratchBaselineComparison compare_with_scratch_baseline(double transfer_loss, double scratch_loss,
                                                                      double margin);

/*
{
  "責務": { "compare_with_scratch_baseline（既定の許容差版）": "許容差を省略し、kDefaultNegativeTransferMargin で負の転移を判定する" },
  "処理": ["kDefaultNegativeTransferMargin を許容差として、3引数版に委譲する"],
  "引数": {
    "transfer_loss": "転移（蒸留）を使った場合の損失",
    "scratch_loss": "scratch baseline の損失"
  },
  "戻り値": { "comparison": "許容差に既定値を使った比較結果" },
  "副作用": {},
  "エラー": {
    "invalid_argument": "いずれかが負・NaN・無限大である"
  }
}
*/
[[nodiscard]] ScratchBaselineComparison compare_with_scratch_baseline(double transfer_loss, double scratch_loss);

} // namespace kadoka::representation_transfer
