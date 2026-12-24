#include "kadoka/representation_transfer/cross_game_distillation.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <utility>

namespace kadoka::representation_transfer {
namespace {

/*
{
  "責務": { "is_valid_weight": "1つの重みが0以上の有限値かを判定する" },
  "処理": ["値が有限で、0以上かを調べる"],
  "引数": { "value": "判定する重み" },
  "戻り値": { "valid": "0以上の有限値ならtrue" },
  "副作用": {},
  "エラー": {}
}
*/
bool is_valid_weight(const double value) {
    return std::isfinite(value) && value >= 0.0;
}

/*
{
  "責務": { "validate_head": "概念重みの各要素が0以上の有限値かを確かめる" },
  "処理": ["全要素を is_valid_weight で調べ、1つでも不正なら例外を送出する"],
  "引数": { "weights": "確かめる概念重み" },
  "戻り値": [],
  "副作用": {},
  "エラー": {
    "invalid_argument": "負・NaN・無限大の要素がある"
  }
}
*/
void validate_head(const ConceptWeights& weights) {
    for (const double value : weights) {
        if (!is_valid_weight(value))
            throw std::invalid_argument("abstract head weights must be finite and non-negative");
    }
}

} // namespace

/*
{
  "責務": { "is_abstract_head_key": "キーが抽象 head の項目（概念の識別子）かを判定する" },
  "処理": ["Concept の全値について concept_id と比べ、一致があれば true を返す"],
  "引数": { "key": "判定するキー" },
  "戻り値": { "is_abstract": "抽象概念の識別子ならtrue" },
  "副作用": {},
  "エラー": {}
}
*/
bool is_abstract_head_key(const std::string_view key) {
    // 添字は Concept の値と一致するため、0 から kConceptCount-1 まで全て調べる。
    for (std::size_t index = 0; index < kConceptCount; ++index) {
        if (concept_id(static_cast<Concept>(index)) == key)
            return true;
    }
    return false;
}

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
std::vector<std::string> game_specific_keys(const TeacherHead& teacher_head) {
    std::vector<std::string> keys;
    // std::map は昇順に並ぶため、そのまま順に集めれば昇順の一覧になる。
    for (const auto& entry : teacher_head) {
        if (!is_abstract_head_key(entry.first))
            keys.push_back(entry.first);
    }
    return keys;
}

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
  }
}
*/
std::optional<AbstractHeadExtraction> extract_abstract_head(const TeacherHead& teacher_head) {
    AbstractHeadExtraction extraction;
    std::vector<bool> found(kConceptCount, false);
    for (const auto& [key, value] : teacher_head) {
        if (!is_abstract_head_key(key))
            continue;
        if (!is_valid_weight(value))
            throw std::invalid_argument("abstract head weights must be finite and non-negative");
        for (std::size_t index = 0; index < kConceptCount; ++index) {
            if (concept_id(static_cast<Concept>(index)) == key) {
                extraction.head[index] = value;
                found[index] = true;
                break;
            }
        }
    }
    // 1つでも概念が欠けると、抽象 head として意味を持たないため抽出できないとする。
    if (std::find(found.begin(), found.end(), false) != found.end())
        return std::nullopt;
    extraction.dropped_keys = game_specific_keys(teacher_head);
    return extraction;
}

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
  }
}
*/
double abstract_distillation_loss(const ConceptWeights& student, const ConceptWeights& teacher) {
    validate_head(student);
    validate_head(teacher);
    double sum = 0.0;
    for (std::size_t index = 0; index < kConceptCount; ++index) {
        const double diff = student[index] - teacher[index];
        sum += diff * diff;
    }
    return sum / static_cast<double>(kConceptCount);
}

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
  }
}
*/
ScratchBaselineComparison compare_with_scratch_baseline(const double transfer_loss, const double scratch_loss,
                                                        const double margin) {
    if (!is_valid_weight(transfer_loss) || !is_valid_weight(scratch_loss) || !is_valid_weight(margin))
        throw std::invalid_argument("losses and margin must be finite and non-negative");
    ScratchBaselineComparison comparison;
    comparison.transfer_loss = transfer_loss;
    comparison.scratch_loss = scratch_loss;
    comparison.margin = margin;
    comparison.negative_transfer = transfer_loss > scratch_loss + margin;
    return comparison;
}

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
ScratchBaselineComparison compare_with_scratch_baseline(const double transfer_loss, const double scratch_loss) {
    // 既定の許容差（仮の値。#292）を使って、3引数版と同じ判定を行う
    return compare_with_scratch_baseline(transfer_loss, scratch_loss, kDefaultNegativeTransferMargin);
}

} // namespace kadoka::representation_transfer
