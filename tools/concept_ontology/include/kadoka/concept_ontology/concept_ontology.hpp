#pragma once

/*
{
  "責務": { "concept_ontology": "5ゲームで共有する抽象概念の辞書を、安定した英字IDと説明・対象ゲームの組として登録し、ゲーム固有の要素から概念への写像を検査付きで保持する" },
  "依存": ["標準ライブラリのみ"]
}
*/

#include <array>
#include <cstddef>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace kadoka::concept_ontology {

/*
{
  "責務": { "ConceptDefinition": "初期概念の安定したIDと説明の組を保持する" },
  "フィールド": {
    "id": "概念の英字ID（snake_case）。外部データとの対応に使うため変更しない",
    "description": "概念の日本語の説明"
  },
  "補足": ["Issue #283 の初期概念12種を kInitialConcepts に並べる"]
}
*/
struct ConceptDefinition {
    std::string_view id;
    std::string_view description;
};

/*
{
  "責務": { "kInitialConcepts": "Issue #283 で定めた初期概念12種の機械可読な定義を並べる" },
  "補足": [
    "対象ゲームは含めない。対象ゲームは登録時に呼び出し側が決める",
    "#258 の Concept 列挙（8種）とは ID が一致しない。対応表は doc/ai/CONCEPT_ONTOLOGY_V1.md に記す"
  ]
}
*/
inline constexpr std::array<ConceptDefinition, 12> kInitialConcepts{{
    {"optionality_mobility", "将来の選択肢の多さと駒の動きやすさ"},
    {"initiative_tempo", "先手を取れているか、手番の勢い"},
    {"risk", "失敗したときに失うものの大きさ"},
    {"uncertainty", "局面の評価や相手の意図がどれだけ不確かか"},
    {"resource", "持ち駒・手札・時間などの使える資源"},
    {"irreversible_commitment", "取り消せない決断をどれだけ含むか"},
    {"forcingness", "相手の応手を限定する強制性の高さ"},
    {"stability", "局面が崩れにくく安定しているか"},
    {"exposure", "自分の弱点や脆い部分が相手から狙える度合い"},
    {"local_global_tradeoff", "局所的な得と全体の方針との釣り合い"},
    {"horizon", "先の見通しを立てる範囲の長さ"},
    {"recovery_potential", "不利になったときに立て直せる余地"},
}};

/*
{
  "責務": { "is_valid_concept_id": "概念IDが英字のsnake_caseの形式かを判定する" },
  "処理": [
    "空でないことと長さの上限（64文字）を確かめる",
    "先頭が英小文字であることを確かめる",
    "以降が英小文字・数字・アンダースコアだけであることを確かめる"
  ],
  "引数": { "id": "検査する概念ID" },
  "戻り値": { "valid": "形式に合うならtrue" },
  "副作用": {},
  "エラー": {},
  "補足": ["ID は外部データとの対応キーになるため、空白や大文字を許さない"]
}
*/
[[nodiscard]] bool is_valid_concept_id(std::string_view id);

/*
{
  "責務": { "ConceptEntry": "辞書に登録された1つの概念の説明と対象ゲームを保持する" },
  "フィールド": {
    "id": "概念の英字ID",
    "description": "概念の説明（空でない）",
    "games": "対象ゲーム名の集合（1つ以上。同じ名前は持たない）"
  },
  "補足": ["登録後は変更しない。変更する場合は辞書を作り直す"]
}
*/
struct ConceptEntry {
    std::string id;
    std::string description;
    std::set<std::string> games;
};

/*
{
  "責務": { "ConceptSupport": "Game Adapter が1つの概念について、推定器と教師ラベル源を持つかの宣言を保持する" },
  "フィールド": {
    "game": "宣言したゲーム名",
    "concept_id": "宣言の対象の概念ID（そのゲームの対象概念であること）",
    "has_estimator": "概念の推定器を持つならtrue",
    "has_label_source": "教師ラベル源を持つならtrue"
  },
  "補足": ["宣言の無い (ゲーム, 概念) の組は、補助学習や分析に使わない（Issue #283）"]
}
*/
struct ConceptSupport {
    std::string game;
    std::string concept_id;
    bool has_estimator;
    bool has_label_source;
};

/*
{
  "責務": { "ConceptOntology": "抽象概念の辞書と、ゲーム固有の要素から概念への写像と、Adapterの宣言を保持し、登録時に検査する" },
  "フィールド": {
    "concepts_": "概念ID から概念の定義への対応。IDは一意",
    "mappings_": "(ゲーム名, ゲーム固有の要素) から概念IDへの対応。同じ組は1つだけ持つ",
    "supports_": "(ゲーム名, 概念ID) から推定器・教師ラベル源の宣言への対応。同じ組は1つだけ持つ"
  },
  "処理": [
    "概念を検査して登録する",
    "ゲーム固有の要素を、そのゲームが対象とする概念へ写像する",
    "写像を組で探す",
    "ゲームごとに対象の概念を返す",
    "Adapterの推定器・教師ラベル源の有無を検査して登録する",
    "宣言の有無を組で判定する"
  ],
  "補足": [
    "個々のゲームの局面への接続と学習は含まない（未実装。依存: Core / 学習基盤）",
    "辞書に無い概念や、ゲームの対象に無い概念への写像は拒否する"
  ]
}
*/
class ConceptOntology {
  public:
    /*
    {
      "責務": { "add_concept": "概念を1つ辞書に登録する" },
      "処理": [
        "IDの形式を確かめる",
        "説明が空でないか確かめる",
        "対象ゲームが1つ以上で、空の名前や重複を含まないか確かめる",
        "同じIDの概念が無いか確かめて登録する"
      ],
      "引数": {
        "id": "英字の概念ID",
        "description": "概念の説明",
        "games": "対象ゲーム名の列"
      },
      "戻り値": [],
      "副作用": { "辞書": "概念を1つ追加する" },
      "エラー": {
        "invalid_argument": "不正なID、空の説明、対象ゲームの不備、重複したID"
      }
    }
    */
    void add_concept(std::string id, std::string description, std::vector<std::string> games);

    /*
    {
      "責務": { "add_game_mapping": "ゲーム固有の要素を、そのゲームが対象とする概念へ写像して登録する" },
      "処理": [
        "ゲーム名と要素名が空でないか確かめる",
        "概念IDが辞書に存在するか確かめる",
        "概念の対象ゲームにゲーム名が含まれるか確かめる",
        "同じ(ゲーム名, 要素)の写像が無いか確かめて登録する"
      ],
      "引数": {
        "game": "ゲーム名",
        "element": "ゲーム固有の要素を表す名前（例 piece_drop）",
        "concept_id": "写像先の概念ID"
      },
      "戻り値": [],
      "副作用": { "対応表": "写像を1つ追加する" },
      "エラー": {
        "invalid_argument": "空の名前、未登録の概念、対象外のゲーム、重複した写像"
      },
      "補足": ["同じ要素を2つの概念へ写すと結果が一意に決まらないため、上書きせず拒否する"]
    }
    */
    void add_game_mapping(std::string game, std::string element, std::string concept_id);

    /*
    {
      "責務": { "contains": "概念IDが辞書に登録されているかを返す" },
      "処理": ["IDで辞書を探す"],
      "引数": { "id": "探す概念ID" },
      "戻り値": { "found": "登録されていればtrue" },
      "副作用": {},
      "エラー": {}
    }
    */
    [[nodiscard]] bool contains(std::string_view id) const;

    /*
    {
      "責務": { "find_concept": "概念IDに対応する登録内容を探す" },
      "処理": ["IDで辞書を探す"],
      "引数": { "id": "探す概念ID" },
      "戻り値": { "entry": "見つかった概念の内容。無ければnullopt" },
      "副作用": {},
      "エラー": {}
    }
    */
    [[nodiscard]] std::optional<ConceptEntry> find_concept(std::string_view id) const;

    /*
    {
      "責務": { "concept_for": "ゲーム固有の要素に対応する概念IDを探す" },
      "処理": ["(ゲーム名, 要素)の組で写像を探す"],
      "引数": {
        "game": "ゲーム名",
        "element": "ゲーム固有の要素名"
      },
      "戻り値": { "concept_id": "写像先の概念ID。無ければnullopt" },
      "副作用": {},
      "エラー": {}
    }
    */
    [[nodiscard]] std::optional<std::string> concept_for(std::string_view game, std::string_view element) const;

    /*
    {
      "責務": { "concepts_for_game": "ゲームが対象とする概念IDを列挙する" },
      "処理": ["辞書を順に見て、対象ゲームに含まれる概念IDを集める"],
      "引数": { "game": "ゲーム名" },
      "戻り値": { "ids": "概念IDの列（IDの昇順）。対象が無ければ空" },
      "副作用": {},
      "エラー": {},
      "補足": ["Adapterが宣言に無い概念を使わないかの検査に使う"]
    }
    */
    [[nodiscard]] std::vector<std::string> concepts_for_game(std::string_view game) const;

    /*
    {
      "責務": { "concept_count": "登録されている概念の数を返す" },
      "戻り値": { "count": "概念の数" },
      "副作用": {},
      "エラー": {}
    }
    */
    [[nodiscard]] std::size_t concept_count() const;

    /*
    {
      "責務": { "mapping_count": "登録されているゲーム固有の写像の数を返す" },
      "戻り値": { "count": "写像の数" },
      "副作用": {},
      "エラー": {}
    }
    */
    [[nodiscard]] std::size_t mapping_count() const;

    /*
    {
      "責務": { "declare_concept_support": "Game Adapter が概念の推定器と教師ラベル源の有無を宣言して登録する" },
      "処理": [
        "ゲーム名が空でないか確かめる",
        "概念IDが辞書に存在し、そのゲームの対象に含まれるか確かめる",
        "同じ(ゲーム名, 概念ID)の宣言が無いか確かめて登録する"
      ],
      "引数": {
        "game": "ゲーム名",
        "concept_id": "宣言する概念ID",
        "has_estimator": "概念の推定器を持つか",
        "has_label_source": "教師ラベル源を持つか"
      },
      "戻り値": [],
      "副作用": { "宣言表": "宣言を1つ追加する" },
      "エラー": {
        "invalid_argument": "空のゲーム名、未登録の概念、対象外のゲーム、重複した宣言"
      },
      "補足": ["宣言は上書きせず拒否する。宣言の変更は辞書を作り直して行う"]
    }
    */
    void declare_concept_support(std::string game, std::string concept_id, bool has_estimator, bool has_label_source);

    /*
    {
      "責務": { "find_concept_support": "(ゲーム名, 概念ID)に対応する推定器・教師ラベル源の宣言を探す" },
      "処理": ["(ゲーム名, 概念ID)の組で宣言を探す"],
      "引数": {
        "game": "ゲーム名",
        "concept_id": "概念ID"
      },
      "戻り値": { "support": "見つかった宣言。無ければnullopt" },
      "副作用": {},
      "エラー": {}
    }
    */
    [[nodiscard]] std::optional<ConceptSupport> find_concept_support(std::string_view game,
                                                                     std::string_view concept_id) const;

    /*
    {
      "責務": { "is_declared_for_game": "ゲームが概念を宣言しているかを返す。宣言に無い概念を補助学習や分析に使わないための検査に使う" },
      "処理": ["(ゲーム名, 概念ID)の宣言が登録されているかを調べる"],
      "引数": {
        "game": "ゲーム名",
        "concept_id": "使おうとする概念ID"
      },
      "戻り値": { "declared": "宣言が登録されていればtrue" },
      "副作用": {},
      "エラー": {}
    }
    */
    [[nodiscard]] bool is_declared_for_game(std::string_view game, std::string_view concept_id) const;

  private:
    // 概念IDから概念の内容への対応。IDは一意。
    std::map<std::string, ConceptEntry, std::less<>> concepts_;
    // (ゲーム名, 要素)から概念IDへの対応。同じ組は1つだけ持つ。
    std::map<std::pair<std::string, std::string>, std::string> mappings_;
    // (ゲーム名, 概念ID)から推定器・教師ラベル源の宣言への対応。同じ組は1つだけ持つ。
    std::map<std::pair<std::string, std::string>, ConceptSupport> supports_;
};

/*
{
  "責務": { "register_initial_concepts": "kInitialConcepts の12種を、指定した対象ゲームつきで辞書へ登録する" },
  "処理": [
    "定義を順に取り出す",
    "各定義を同じ対象ゲームで add_concept へ渡す"
  ],
  "引数": {
    "ontology": "登録先の辞書",
    "games": "全初期概念の対象ゲーム名の列"
  },
  "戻り値": [],
  "副作用": { "辞書": "初期概念を登録する" },
  "エラー": {
    "invalid_argument": "対象ゲームの不備、または辞書に同じIDの概念が既にある"
  },
  "補足": ["途中で失敗した場合、それまでに登録された概念は残る"]
}
*/
void register_initial_concepts(ConceptOntology& ontology, const std::vector<std::string>& games);

} // namespace kadoka::concept_ontology
