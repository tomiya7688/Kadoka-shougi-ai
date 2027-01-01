#include "kadoka/concept_ontology/concept_ontology.hpp"

#include <functional>
#include <iostream>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using kadoka::concept_ontology::ConceptOntology;
using kadoka::concept_ontology::is_valid_concept_id;
using kadoka::concept_ontology::kInitialConcepts;
using kadoka::concept_ontology::register_initial_concepts;

/*
{
  "責務": {
    "require": "回帰条件が偽なら失敗理由を報告する"
  },
  "処理": [
    "条件が偽なら例外を送出する"
  ],
  "引数": {
    "condition": "期待条件",
    "message": "失敗理由"
  },
  "戻り値": [],
  "エラー": {
    "runtime_error": "期待条件が偽のとき"
  }
}
*/
void require(const bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

/*
{
  "責務": {
    "expect_invalid": "操作がinvalid_argumentを送出することを確かめる"
  },
  "処理": [
    "操作を実行する",
    "invalid_argumentが出なければ失敗とする"
  ],
  "引数": {
    "operation": "実行する操作",
    "message": "失敗理由"
  },
  "戻り値": [],
  "エラー": {
    "runtime_error": "invalid_argumentが出なかったとき"
  }
}
*/
void expect_invalid(const std::function<void()>& operation, const std::string& message) {
    try {
        operation();
    } catch (const std::invalid_argument&) {
        return;
    }
    throw std::runtime_error(message);
}

/*
{
  "責務": {
    "test_concept_id_format": "概念IDの形式の判定を検証する"
  },
  "処理": [
    "有効な形式を受理する",
    "空・大文字・記号・数字開始・長すぎる形式を拒否する"
  ],
  "引数": {},
  "戻り値": [],
  "エラー": {
    "runtime_error": "期待と異なる判定のとき"
  }
}
*/
void test_concept_id_format() {
    require(is_valid_concept_id("risk"), "risk must be valid");
    require(is_valid_concept_id("optionality_mobility"), "snake_case must be valid");
    require(is_valid_concept_id("a1_b2"), "digits after the first letter must be valid");
    require(!is_valid_concept_id(""), "empty id must be invalid");
    require(!is_valid_concept_id("Risk"), "upper case must be invalid");
    require(!is_valid_concept_id("local-vs-global"), "hyphen must be invalid");
    require(!is_valid_concept_id("1risk"), "leading digit must be invalid");
    require(!is_valid_concept_id("_risk"), "leading underscore must be invalid");
    require(!is_valid_concept_id("risk x"), "space must be invalid");
    require(!is_valid_concept_id(std::string(65, 'a')), "65 characters must be invalid");
    require(is_valid_concept_id(std::string(64, 'a')), "64 characters must be valid");
}

/*
{
  "責務": {
    "test_initial_dictionary": "初期概念12種の定義が一意で有効かを検証する"
  },
  "処理": [
    "件数を確かめる",
    "IDの形式と説明の空を確かめる",
    "IDの重複が無いか確かめる"
  ],
  "引数": {},
  "戻り値": [],
  "エラー": {
    "runtime_error": "期待と異なるとき"
  }
}
*/
void test_initial_dictionary() {
    require(kInitialConcepts.size() == 12, "initial concepts must be 12");
    for (std::size_t i = 0; i < kInitialConcepts.size(); ++i) {
        require(is_valid_concept_id(kInitialConcepts[i].id), "initial concept id must be valid");
        require(!kInitialConcepts[i].description.empty(), "initial concept description must be non-empty");
        for (std::size_t j = 0; j < i; ++j)
            require(kInitialConcepts[i].id != kInitialConcepts[j].id, "initial concept ids must be unique");
    }
}

/*
{
  "責務": {
    "test_register_and_lookup": "概念の登録と検索、初期概念の一括登録を検証する"
  },
  "処理": [
    "初期概念を2ゲームで登録する",
    "検索と対象ゲームの列挙を確かめる",
    "対象外ゲームは空を返すか確かめる"
  ],
  "引数": {},
  "戻り値": [],
  "エラー": {
    "runtime_error": "期待と異なるとき"
  }
}
*/
void test_register_and_lookup() {
    ConceptOntology ontology;
    register_initial_concepts(ontology, {"shogi", "game_b"});
    require(ontology.concept_count() == 12, "12 concepts must be registered");
    require(ontology.contains("risk"), "risk must be registered");
    require(!ontology.contains("unknown_concept"), "unknown concept must not be registered");

    const auto risk = ontology.find_concept("risk");
    require(risk.has_value(), "risk entry must be found");
    require(risk->games.size() == 2 && risk->games.contains("game_b"), "risk must target both games");
    require(!risk->description.empty(), "risk description must be kept");
    require(!ontology.find_concept("unknown_concept").has_value(), "unknown entry must be nullopt");

    const auto shogi_ids = ontology.concepts_for_game("shogi");
    require(shogi_ids.size() == 12, "shogi must target all 12 concepts");
    for (std::size_t i = 1; i < shogi_ids.size(); ++i)
        require(shogi_ids[i - 1] < shogi_ids[i], "concept ids must be sorted");
    require(ontology.concepts_for_game("other_game").empty(), "undeclared game must have no concepts");
}

/*
{
  "責務": {
    "test_add_concept_rejects": "概念登録の不正入力と重複を拒否することを検証する"
  },
  "処理": [
    "不正なID・空の説明・対象ゲームの不備を拒否する",
    "同じIDの重複を拒否する"
  ],
  "引数": {},
  "戻り値": [],
  "エラー": {
    "runtime_error": "拒否されなかったとき"
  }
}
*/
void test_add_concept_rejects() {
    ConceptOntology ontology;
    expect_invalid([&] { ontology.add_concept("Bad Id", "説明", {"shogi"}); }, "invalid id must be rejected");
    expect_invalid([&] { ontology.add_concept("risk", "", {"shogi"}); }, "empty description must be rejected");
    expect_invalid([&] { ontology.add_concept("risk", "説明", {}); }, "concept without games must be rejected");
    expect_invalid([&] { ontology.add_concept("risk", "説明", {""}); }, "empty game name must be rejected");
    expect_invalid([&] { ontology.add_concept("risk", "説明", {"shogi", "shogi"}); },
                   "duplicate game must be rejected");
    require(ontology.concept_count() == 0, "rejected concepts must not be stored");

    ontology.add_concept("risk", "説明", {"shogi"});
    expect_invalid([&] { ontology.add_concept("risk", "別の説明", {"shogi"}); },
                   "duplicate concept id must be rejected");
    require(ontology.find_concept("risk")->description == "説明", "duplicate must not overwrite the first entry");
}

/*
{
  "責務": {
    "test_game_mapping": "ゲーム固有の要素から概念への写像の登録と検査を検証する"
  },
  "処理": [
    "正しい写像を登録して引く",
    "未登録の概念・対象外のゲーム・空の名前・重複を拒否する"
  ],
  "引数": {},
  "戻り値": [],
  "エラー": {
    "runtime_error": "期待と異なるとき"
  }
}
*/
void test_game_mapping() {
    ConceptOntology ontology;
    ontology.add_concept("risk", "説明", {"shogi"});
    ontology.add_concept("stability", "説明", {"game_b"});

    ontology.add_game_mapping("shogi", "piece_drop", "risk");
    require(ontology.mapping_count() == 1, "one mapping must be registered");
    require(ontology.concept_for("shogi", "piece_drop") == std::optional<std::string>("risk"), "mapping must be found");
    require(!ontology.concept_for("shogi", "unknown_element").has_value(), "unknown element must not be mapped");

    expect_invalid([&] { ontology.add_game_mapping("shogi", "x", "not_registered"); },
                   "unregistered concept must be rejected");
    expect_invalid([&] { ontology.add_game_mapping("game_b", "x", "risk"); },
                   "concept outside the game must be rejected");
    expect_invalid([&] { ontology.add_game_mapping("", "x", "risk"); }, "empty game must be rejected");
    expect_invalid([&] { ontology.add_game_mapping("shogi", "", "risk"); }, "empty element must be rejected");
    expect_invalid([&] { ontology.add_game_mapping("shogi", "piece_drop", "stability"); },
                   "duplicate mapping must be rejected");
    require(ontology.mapping_count() == 1, "rejected mappings must not be stored");
}

/*
{
  "責務": { "test_adapter_support": "Adapterの推定器・教師ラベル源の宣言の登録、検査、宣言に無い概念の判定を検証する" },
  "処理": [
    "正しい宣言が保存され、有無の値が取り出せることを確かめる",
    "宣言の無い概念は使えないと判定されることを確かめる",
    "未登録の概念、対象外のゲーム、空の名前、重複した宣言が拒否され保存されないことを確かめる"
  ],
  "引数": [],
  "戻り値": [],
  "副作用": {},
  "エラー": {
    "runtime_error": "期待と異なるとき"
  }
}
*/
void test_adapter_support() {
    ConceptOntology ontology;
    ontology.add_concept("risk", "説明", {"shogi", "game_b"});
    ontology.add_concept("stability", "説明", {"game_b"});

    ontology.declare_concept_support("shogi", "risk", true, false);
    require(ontology.find_concept_support("shogi", "risk").has_value(), "declared support must be found");
    const auto support = ontology.find_concept_support("shogi", "risk");
    require(support.has_value() && support->has_estimator && !support->has_label_source,
            "estimator and label source flags must be kept");
    require(ontology.is_declared_for_game("shogi", "risk"), "declared concept must be usable");
    require(!ontology.is_declared_for_game("shogi", "stability"), "undeclared concept must not be usable");
    require(!ontology.is_declared_for_game("game_b", "risk"), "concept declared for another game must not be usable");
    require(!ontology.find_concept_support("game_b", "risk").has_value(), "undeclared support must not be found");

    expect_invalid([&] { ontology.declare_concept_support("shogi", "not_registered", true, true); },
                   "unregistered concept must be rejected");
    expect_invalid([&] { ontology.declare_concept_support("game_c", "risk", true, true); },
                   "game outside the concept targets must be rejected");
    expect_invalid([&] { ontology.declare_concept_support("", "risk", true, true); }, "empty game must be rejected");
    expect_invalid([&] { ontology.declare_concept_support("shogi", "risk", false, true); },
                   "duplicate declaration must be rejected");
    require(ontology.find_concept_support("shogi", "risk")->has_estimator,
            "rejected declaration must not overwrite the stored one");
    require(!ontology.is_declared_for_game("game_b", "stability") && ontology.is_declared_for_game("shogi", "risk"),
            "rejected declarations must not be stored");
}

} // namespace

int main() {
    try {
        test_concept_id_format();
        test_initial_dictionary();
        test_register_and_lookup();
        test_add_concept_rejects();
        test_game_mapping();
        test_adapter_support();
    } catch (const std::exception& error) {
        std::cerr << "concept_ontology_test failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "concept_ontology_test passed\n";
    return 0;
}
