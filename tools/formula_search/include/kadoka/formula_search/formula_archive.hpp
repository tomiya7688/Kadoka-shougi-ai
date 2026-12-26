#pragma once

/* {
  "責務": {"formula_archive": "探索式の決定的な生成器と、正規形で重複を除く系譜つきの探索式archiveを提供する"},
  "依存": {"formula_spec": "FormulaSpecとそのAST型を使う。標準ライブラリのみに依存する"},
  "補足": [
    "生成器は自前のsplitmix64で乱数列を作り、処理系の分布実装に依存しない",
    "archiveは正規形の文字列で重複を判定する。ハッシュが一致しても文字列が違えば別の式とする",
    "生成器は実戦で必須にしない。将来の提案器も同じ検証契約（FormulaSpec）を通す"
  ]
} */

#include "kadoka/formula_search/formula_spec.hpp"

#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace kadoka::formula_search {

/* {
  "責務": {"generate_random_formula": "乱数の種から実数型の探索式を決定的に作る"},
  "処理": [
    "max_depthを kMaxDepth で丸める",
    "splitmix64の乱数列で根から再帰的に演算子と葉を選ぶ",
    "型・深さ・残りのノード数を満たせない演算子は選ばず葉にする",
    "出来た木をFormulaSpecで検証して返す"
  ],
  "引数": {"seed": "乱数の種。同じ種と深さには同じ式を返す", "max_depth": "探索式の最大深さ（1以上）"},
  "戻り値": {"spec": "検証済みの探索式"},
  "副作用": {},
  "エラー": {"std::invalid_argument": "max_depthが0の時、または生成結果が検証で拒否された時"},
  "補足": ["ノード数は kMaxNodes 以下に収まる", "生成結果は探索式として必ず有効（検証で保証する）"]
} */
[[nodiscard]] FormulaSpec generate_random_formula(std::uint64_t seed, std::size_t max_depth);

/* {
  "責務": {"ArchiveEntry": "archiveに保存した探索式と、その系譜（親と世代）"},
  "フィールド": {
    "spec": "保存した探索式",
    "canonical_text": "正規形の文字列。重複判定の正本",
    "canonical_hash": "正規形ハッシュ。索引の補助情報として保存する",
    "parent_indices": "親のarchive内の添字。初期生成の式は空",
    "generation": "世代。親が無ければ0、親がいれば親の世代の最大値+1"
  }
} */
struct ArchiveEntry {
    FormulaSpec spec;
    std::string canonical_text;
    std::uint64_t canonical_hash = 0;
    std::vector<std::size_t> parent_indices;
    std::size_t generation = 0;
};

/* {
  "責務": {"InsertResult": "archiveへの追加の結果。既存の重複なら既存の添字を返す"},
  "フィールド": {
    "index": "追加した、または既存の重複の添字",
    "inserted": "新しく追加した場合にtrue"
  }
} */
struct InsertResult {
    std::size_t index = 0;
    bool inserted = false;
};

/* {
  "責務": {"FormulaArchive": "正規形で重複を除き、親子の系譜を保存する探索式の保管庫"},
  "フィールド": {
    "entries_": "保存順の探索式の列",
    "index_by_text_": "正規形の文字列から添字への索引"
  },
  "処理": ["追加時に正規形で既存を探す", "重複は追加せず既存の添字を返す"],
  "補足": ["添字は追加順に0から振られ、取り消さない（rollbackは別Issueで扱う）"]
} */
class FormulaArchive {
  public:
    /* {
      "責務": {"insert": "探索式を親の系譜つきで追加する。正規形が既にあれば追加しない"},
      "処理": [
        "親の添字が範囲内か確かめる",
        "正規形の文字列が既存なら既存の添字を返す",
        "無ければ親の世代の最大値+1（親が無ければ0）を世代として追加する"
      ],
      "引数": {"spec": "追加する探索式", "parent_indices": "親のarchive内の添字の列"},
      "戻り値": {"result": "追加または既存の添字と、新規追加の有無"},
      "副作用": {"entries_": "新規の場合に1件追加する", "index_by_text_": "新規の場合に索引を追加する"},
      "エラー": {"std::out_of_range": "親の添字がarchiveの範囲外"}
    } */
    [[nodiscard]] InsertResult insert(FormulaSpec spec, std::vector<std::size_t> parent_indices);

    /* {
      "責務": {"size": "保存している探索式の件数を返す"},
      "引数": {},
      "戻り値": {"count": "件数"},
      "副作用": {},
      "エラー": {}
    } */
    [[nodiscard]] std::size_t size() const noexcept;

    /* {
      "責務": {"at": "添字の探索式とその系譜を返す"},
      "引数": {"index": "添字"},
      "戻り値": {"entry": "保存された項目への参照"},
      "副作用": {},
      "エラー": {"std::out_of_range": "添字がarchiveの範囲外"}
    } */
    [[nodiscard]] const ArchiveEntry& at(std::size_t index) const;

    /* {
      "責務": {"find": "正規形の文字列から保存された添字を探す"},
      "引数": {"canonical_text": "正規形の文字列"},
      "戻り値": {"index": "見つかった添字。無ければnullopt"},
      "副作用": {},
      "エラー": {}
    } */
    [[nodiscard]] std::optional<std::size_t> find(const std::string& canonical_text) const;

  private:
    std::vector<ArchiveEntry> entries_;
    std::map<std::string, std::size_t> index_by_text_;
};

} // namespace kadoka::formula_search
