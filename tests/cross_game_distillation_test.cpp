#include "kadoka/representation_transfer/cross_game_distillation.hpp"

#include <cmath>
#include <iostream>
#include <limits>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using kadoka::representation_transfer::abstract_distillation_loss;
using kadoka::representation_transfer::AbstractHeadExtraction;
using kadoka::representation_transfer::compare_with_scratch_baseline;
using kadoka::representation_transfer::Concept;
using kadoka::representation_transfer::concept_id;
using kadoka::representation_transfer::ConceptWeights;
using kadoka::representation_transfer::extract_abstract_head;
using kadoka::representation_transfer::game_specific_keys;
using kadoka::representation_transfer::is_abstract_head_key;
using kadoka::representation_transfer::kConceptCount;
using kadoka::representation_transfer::kDefaultNegativeTransferMargin;
using kadoka::representation_transfer::TeacherHead;

/*
{
  "責務": { "require": "Releaseでも回帰条件を評価し、失敗理由を報告する" },
  "処理": ["条件が偽なら例外を送出する"],
  "引数": {
    "condition": "期待条件",
    "message": "失敗理由"
  },
  "戻り値": [],
  "副作用": {},
  "エラー": {
    "runtime_error": "期待条件が偽"
  }
}
*/
void require(const bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

/*
{
  "責務": { "near": "2つの浮動小数が許容誤差内で等しいかを判定する" },
  "処理": ["差の絶対値を許容誤差と比べる"],
  "引数": {
    "lhs": "比較値",
    "rhs": "比較値"
  },
  "戻り値": { "same": "許容誤差内ならtrue" },
  "副作用": {},
  "エラー": {}
}
*/
bool near(const double lhs, const double rhs) {
    return std::abs(lhs - rhs) < 1e-12;
}

/*
{
  "責務": { "full_head": "全概念に同じ値を置いた抽象 head を作る" },
  "処理": ["kConceptCount 個の要素を value で埋める"],
  "引数": { "value": "全要素に置く値" },
  "戻り値": { "head": "全要素が value の概念重み" },
  "副作用": {},
  "エラー": {}
}
*/
ConceptWeights full_head(const double value) {
    ConceptWeights head{};
    head.fill(value);
    return head;
}

/*
{
  "責務": { "abstract_entries": "全概念の識別子を持つ抽象 head の項目を教師の出力へ書き込む" },
  "処理": ["Concept の順に concept_id をキーとして値を登録する"],
  "引数": {
    "head": "登録する概念重み",
    "teacher": "書き込む教師の出力"
  },
  "戻り値": [],
  "副作用": { "teacher": "抽象 head の項目を追加する" },
  "エラー": {}
}
*/
void abstract_entries(const ConceptWeights& head, TeacherHead& teacher) {
    for (std::size_t index = 0; index < kConceptCount; ++index)
        teacher[std::string(concept_id(static_cast<Concept>(index)))] = head[index];
}

/*
{
  "責務": { "test_concept_keys_are_abstract": "概念の識別子だけが抽象 head のキーとして判定されることを確かめる" },
  "処理": ["各概念の識別子は true、ゲーム固有の行動キーと未知の名前は false になることを確かめる"],
  "引数": [],
  "戻り値": [],
  "副作用": {},
  "エラー": {
    "runtime_error": "判定が仕様と異なる"
  }
}
*/
void test_concept_keys_are_abstract() {
    for (std::size_t index = 0; index < kConceptCount; ++index)
        require(is_abstract_head_key(concept_id(static_cast<Concept>(index))), "concept id must be an abstract key");
    require(!is_abstract_head_key("shogi:move:7g7f"), "game specific action must not be an abstract key");
    require(!is_abstract_head_key("unknown"), "unknown name must not be an abstract key");
    require(!is_abstract_head_key(""), "empty key must not be an abstract key");
}

/*
{
  "責務": { "test_extract_drops_game_specific_keys": "ゲーム固有の項目を捨て、抽象 head だけを取り出すことを確かめる" },
  "処理": [
    "抽象 head と将棋・チェスの固有項目を混ぜた教師の出力を作る",
    "抽出結果の概念重みが抽象の値と一致し、捨てたキーが固有項目だけであることを確かめる"
  ],
  "引数": [],
  "戻り値": [],
  "副作用": {},
  "エラー": {
    "runtime_error": "抽出結果が仕様と異なる"
  }
}
*/
void test_extract_drops_game_specific_keys() {
    ConceptWeights abstract{};
    for (std::size_t index = 0; index < kConceptCount; ++index)
        abstract[index] = static_cast<double>(index) / 100.0;

    TeacherHead teacher;
    abstract_entries(abstract, teacher);
    // 固有項目は負の値や大きな値でもよい（検証しない）ことも同時に確かめる。
    teacher["shogi:move:7g7f"] = -3.5;
    teacher["chess:move:e2e4"] = 1000.0;

    const std::optional<AbstractHeadExtraction> extraction = extract_abstract_head(teacher);
    require(extraction.has_value(), "complete abstract head must be extracted");
    for (std::size_t index = 0; index < kConceptCount; ++index)
        require(near(extraction->head[index], abstract[index]), "extracted head must match abstract values");
    const std::vector<std::string> expected{"chess:move:e2e4", "shogi:move:7g7f"};
    require(extraction->dropped_keys == expected, "dropped keys must be exactly the game specific keys");
    require(game_specific_keys(teacher) == expected, "game_specific_keys must list the same keys");
}

/*
{
  "責務": { "test_extract_rejects_incomplete_head": "概念が欠けた教師の出力では抽象 head を取り出せないことを確かめる" },
  "処理": ["1つの概念だけ欠けた出力で nullopt になることを確かめる", "固有項目だけの出力でも nullopt になることを確かめる"],
  "引数": [],
  "戻り値": [],
  "副作用": {},
  "エラー": {
    "runtime_error": "欠けた出力が受理された"
  }
}
*/
void test_extract_rejects_incomplete_head() {
    TeacherHead teacher;
    abstract_entries(full_head(0.1), teacher);
    teacher.erase(std::string(concept_id(Concept::Risk)));
    require(!extract_abstract_head(teacher).has_value(), "missing concept must not be extracted");

    TeacherHead only_game{{"shogi:move:7g7f", 0.5}};
    require(!extract_abstract_head(only_game).has_value(), "game specific only output must not be extracted");
}

/*
{
  "責務": { "test_extract_rejects_invalid_abstract_values": "抽象 head の項目に不正な値があれば拒否することを確かめる" },
  "処理": ["負・NaN・無限大の抽象の値で invalid_argument になることを確かめる"],
  "引数": [],
  "戻り値": [],
  "副作用": {},
  "エラー": {
    "runtime_error": "不正な値が拒否されない"
  }
}
*/
void test_extract_rejects_invalid_abstract_values() {
    const std::vector<double> bad{-0.1, std::numeric_limits<double>::quiet_NaN(),
                                  std::numeric_limits<double>::infinity()};
    for (const double value : bad) {
        TeacherHead teacher;
        abstract_entries(full_head(0.1), teacher);
        teacher[std::string(concept_id(Concept::Risk))] = value;
        bool rejected = false;
        try {
            (void)extract_abstract_head(teacher);
        } catch (const std::invalid_argument&) {
            rejected = true;
        }
        require(rejected, "invalid abstract value must be rejected");
    }
}

/*
{
  "責務": { "test_distillation_loss": "抽象 head の差が二乗誤差の平均として求まり、一致で0になることを確かめる" },
  "処理": [
    "同じ抽象 head の損失が0になることを確かめる",
    "全概念で差が0.1のとき損失が0.01になることを確かめる",
    "負の重みと非有限の重みが拒否されることを確かめる"
  ],
  "引数": [],
  "戻り値": [],
  "副作用": {},
  "エラー": {
    "runtime_error": "損失の値または拒否が仕様と異なる"
  }
}
*/
void test_distillation_loss() {
    const ConceptWeights same = full_head(0.125);
    require(near(abstract_distillation_loss(same, same), 0.0), "identical heads must have zero loss");

    const ConceptWeights student = full_head(0.2);
    const ConceptWeights teacher = full_head(0.1);
    require(near(abstract_distillation_loss(student, teacher), 0.01), "uniform 0.1 difference must give 0.01");
    require(near(abstract_distillation_loss(teacher, student), 0.01), "loss must be symmetric");

    bool rejected = false;
    try {
        ConceptWeights negative = full_head(0.1);
        negative[0] = -0.5;
        (void)abstract_distillation_loss(negative, teacher);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "negative weight must be rejected");

    rejected = false;
    try {
        ConceptWeights infinite = full_head(0.1);
        infinite[1] = std::numeric_limits<double>::infinity();
        (void)abstract_distillation_loss(student, infinite);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "infinite weight must be rejected");
}

/*
{
  "責務": { "test_scratch_baseline_comparison": "転移の損失を scratch baseline と比べ、負の転移の判定と不正値の拒否を検証する" },
  "処理": ["比較の判定と許容差の効き方、0以上の有限値以外の拒否を確かめる"],
  "引数": {},
  "戻り値": [],
  "副作用": {},
  "エラー": {
    "runtime_error": "期待する判定と異なる"
  }
}
*/
void test_scratch_baseline_comparison() {
    const auto worse = compare_with_scratch_baseline(0.3, 0.2, 0.0);
    require(worse.negative_transfer, "transfer worse than scratch must be negative transfer");
    require(near(worse.transfer_loss, 0.3) && near(worse.scratch_loss, 0.2), "losses must be kept in the result");

    require(!compare_with_scratch_baseline(0.2, 0.3, 0.0).negative_transfer,
            "transfer better than scratch must not be negative");
    require(!compare_with_scratch_baseline(0.2, 0.2, 0.0).negative_transfer, "tie must not be negative transfer");
    require(!compare_with_scratch_baseline(0.25, 0.2, 0.1).negative_transfer,
            "difference within margin must not be negative");
    require(compare_with_scratch_baseline(0.35, 0.2, 0.1).negative_transfer,
            "difference beyond margin must be negative");

    const std::vector<std::vector<double>> invalid = {
        {-0.1, 0.2, 0.0},
        {0.2, -0.1, 0.0},
        {0.2, 0.2, -0.1},
        {std::numeric_limits<double>::quiet_NaN(), 0.2, 0.0},
        {0.2, std::numeric_limits<double>::infinity(), 0.0},
        {0.2, 0.2, std::numeric_limits<double>::infinity()},
    };
    for (const auto& values : invalid) {
        bool rejected = false;
        try {
            (void)compare_with_scratch_baseline(values[0], values[1], values[2]);
        } catch (const std::invalid_argument&) {
            rejected = true;
        }
        require(rejected, "negative, NaN or infinite input must be rejected");
    }

    // 既定の許容差（仮の値。#292）は0で、厳密比較になる
    require(kDefaultNegativeTransferMargin == 0.0, "default margin must be the strict comparison (#292)");
    require(compare_with_scratch_baseline(0.2001, 0.2).negative_transfer,
            "default margin must flag any worse transfer");
    require(!compare_with_scratch_baseline(0.2, 0.2).negative_transfer, "default margin must not flag a tie");
    require(near(compare_with_scratch_baseline(0.3, 0.2).margin, kDefaultNegativeTransferMargin),
            "default overload must report the default margin");
}

} // namespace

int main() {
    try {
        test_concept_keys_are_abstract();
        test_extract_drops_game_specific_keys();
        test_extract_rejects_incomplete_head();
        test_extract_rejects_invalid_abstract_values();
        test_distillation_loss();
        test_scratch_baseline_comparison();
    } catch (const std::exception& error) {
        std::cerr << "cross_game_distillation_test failed: " << error.what() << '\n';
        return 1;
    }
    return 0;
}
