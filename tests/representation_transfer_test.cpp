#include "kadoka/representation_transfer/concept_transfer.hpp"

#include <cmath>
#include <iostream>
#include <limits>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using kadoka::representation_transfer::compose_concept_weights;
using kadoka::representation_transfer::Concept;
using kadoka::representation_transfer::concept_id;
using kadoka::representation_transfer::ConceptMappingTable;
using kadoka::representation_transfer::ConceptWeights;
using kadoka::representation_transfer::kConceptCount;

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
  "責務": { "make_weights": "指定した添字だけに重みを置いた概念重みを作る" },
  "処理": ["全要素を0にして指定の添字へ値を置く"],
  "引数": {
    "index": "重みを置く添字",
    "value": "置く重み"
  },
  "戻り値": { "weights": "作った概念重み" },
  "副作用": {},
  "エラー": {}
}
*/
ConceptWeights make_weights(const std::size_t index, const double value) {
    ConceptWeights weights{};
    weights[index] = value;
    return weights;
}

/*
{
  "責務": { "test_concept_ids_are_stable": "概念の数と識別子が仕様どおりであることを検証する" },
  "処理": ["概念の数を確かめる", "代表的な識別子を確かめる"],
  "引数": {},
  "戻り値": [],
  "副作用": {},
  "エラー": {
    "runtime_error": "数または識別子が仕様と違う"
  }
}
*/
void test_concept_ids_are_stable() {
    require(kConceptCount == 8, "concept count must be 8");
    require(concept_id(Concept::MobilityFutureOptions) == "mobility_future_options", "mobility id");
    require(concept_id(Concept::LongTermStability) == "long_term_stability", "long term id");
    require(concept_id(static_cast<Concept>(kConceptCount)) == "unknown", "out of range id");
}

/*
{
  "責務": { "test_lookup_returns_registered_rule": "登録した規則を組で引けることを検証する" },
  "処理": ["規則を登録する", "同じ組で引けることを確かめる", "別のゲームや行動では引けないことを確かめる"],
  "引数": {},
  "戻り値": [],
  "副作用": {},
  "エラー": {
    "runtime_error": "規則が引けない、または別の組で引けてしまう"
  }
}
*/
void test_lookup_returns_registered_rule() {
    ConceptMappingTable table;
    const auto risk = make_weights(static_cast<std::size_t>(Concept::Risk), 1.0);
    table.add("shogi", "drop_into_danger", risk);
    require(table.size() == 1, "size after one add");

    const auto found = table.lookup("shogi", "drop_into_danger");
    require(found.has_value(), "registered rule must be found");
    require(*found == risk, "found weights must equal registered weights");
    require(!table.lookup("othello", "drop_into_danger").has_value(), "other game must not match");
    require(!table.lookup("shogi", "other_action").has_value(), "other action must not match");
}

/*
{
  "責務": { "test_invalid_rules_rejected": "空の名前・不正な重み・重複・全0の規則が拒否されることを検証する" },
  "処理": ["空の名前を拒否する", "負・非有限・全0の重みを拒否する", "同じ組の二重登録を拒否し、表を変えないことを確かめる"],
  "引数": {},
  "戻り値": [],
  "副作用": {},
  "エラー": {
    "runtime_error": "不正な規則が受理された"
  }
}
*/
void test_invalid_rules_rejected() {
    ConceptMappingTable table;
    const auto valid = make_weights(0, 0.5);
    bool rejected = false;

    try {
        table.add("", "action", valid);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "empty game must be rejected");

    rejected = false;
    try {
        table.add("shogi", "", valid);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "empty action must be rejected");

    for (const double bad : {-0.1, std::numeric_limits<double>::quiet_NaN(), std::numeric_limits<double>::infinity()}) {
        rejected = false;
        try {
            table.add("shogi", "bad_weight", make_weights(0, bad));
        } catch (const std::invalid_argument&) {
            rejected = true;
        }
        require(rejected, "negative, NaN, or infinite weight must be rejected");
    }

    rejected = false;
    try {
        table.add("shogi", "all_zero", ConceptWeights{});
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "all-zero weights must be rejected");

    table.add("shogi", "dup", valid);
    rejected = false;
    try {
        table.add("shogi", "dup", make_weights(1, 1.0));
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "duplicate rule must be rejected");
    require(table.size() == 1, "rejected rules must not change the table");
    require(*table.lookup("shogi", "dup") == valid, "duplicate must not overwrite the original rule");
}

/*
{
  "責務": { "test_compose_sums_and_normalizes": "概念ごとの和を取り、総和が1になるよう正規化されることを検証する" },
  "処理": ["2つの重みを合成する", "和と総和1への正規化を確かめる", "同じ入力で同じ結果になることを確かめる"],
  "引数": {},
  "戻り値": [],
  "副作用": {},
  "エラー": {
    "runtime_error": "和または正規化の結果が期待と違う"
  }
}
*/
void test_compose_sums_and_normalizes() {
    ConceptWeights first{};
    first[0] = 2.0;
    ConceptWeights second{};
    second[1] = 1.0;
    const std::vector<ConceptWeights> sources{first, second};

    const auto composed = compose_concept_weights(sources);
    require(composed.has_value(), "composition of valid sources must succeed");
    require(near((*composed)[0], 2.0 / 3.0), "first concept must be 2/3 after normalization");
    require(near((*composed)[1], 1.0 / 3.0), "second concept must be 1/3 after normalization");

    double total = 0.0;
    for (const double value : *composed)
        total += value;
    require(near(total, 1.0), "composed weights must sum to 1");

    require(compose_concept_weights(sources) == composed, "same input must give same output");
}

/*
{
  "責務": { "test_compose_without_usable_weight_is_nullopt": "列が空、または総和が0のとき合成できないことを検証する" },
  "処理": ["空の列でnullopt を確かめる", "全て0の重みでnullopt を確かめる"],
  "引数": {},
  "戻り値": [],
  "副作用": {},
  "エラー": {
    "runtime_error": "合成できない入力で値が返った"
  }
}
*/
void test_compose_without_usable_weight_is_nullopt() {
    require(!compose_concept_weights(std::span<const ConceptWeights>{}).has_value(), "empty list must be nullopt");

    const std::vector<ConceptWeights> zeros{ConceptWeights{}, ConceptWeights{}};
    require(!compose_concept_weights(zeros).has_value(), "zero total must be nullopt");
}

/*
{
  "責務": { "test_compose_rejects_invalid_weights": "負または非有限の重みを含む入力が拒否されることを検証する" },
  "処理": ["負の重みを拒否する", "NaNを拒否する"],
  "引数": {},
  "戻り値": [],
  "副作用": {},
  "エラー": {
    "runtime_error": "不正な重みが受理された"
  }
}
*/
void test_compose_rejects_invalid_weights() {
    bool rejected = false;
    try {
        const std::vector<ConceptWeights> negative{make_weights(0, -1.0)};
        (void)compose_concept_weights(negative);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "negative weight must be rejected");

    rejected = false;
    try {
        const std::vector<ConceptWeights> nan{make_weights(0, std::numeric_limits<double>::quiet_NaN())};
        (void)compose_concept_weights(nan);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "NaN weight must be rejected");
}

} // namespace

int main() {
    try {
        test_concept_ids_are_stable();
        test_lookup_returns_registered_rule();
        test_invalid_rules_rejected();
        test_compose_sums_and_normalizes();
        test_compose_without_usable_weight_is_nullopt();
        test_compose_rejects_invalid_weights();
    } catch (const std::exception& error) {
        std::cerr << "representation_transfer_test failed: " << error.what() << '\n';
        return 1;
    }
    return 0;
}
