#pragma once

// たつまき（Issue #337）の canonical / branch 定跡データの取り込み口と、Pure/Reference の定跡版を定義する。
// 定跡は候補手の供給源（OpeningProvider）として使い、無い局面は探索へ戻す（Book 依存にしない）。
// 定跡データは本リポジトリに無いため、取り込み口と検証だけを作る（#337）。

#include "kadoka/engine.hpp"
#include "kadoka/opening/opening_provider.hpp"
#include "kadoka/position.hpp"
#include "kadoka/tatsumaki/branch_policy.hpp"
#include "kadoka/tatsumaki/tatsumaki_engine.hpp"

#include <cstddef>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace kadoka::shogi::tatsumaki {

/*
{
  "責務": { "CanonicalLine": "定跡の1本の手順（名前・枝の ID・指し手・局面列）を保持する" },
  "フィールド": {
    "name": "手順の名前（空でない。同じ名前は拒否する）",
    "branch_id": "枝の ID（空でない。未割当の枝は unassigned）",
    "usi": "指し手の USI 文字列（初期局面からの順。1 手以上）",
    "history": "初期局面から手順の最後までの局面列（usi.size() + 1 件）"
  }
}
*/
struct CanonicalLine {
    std::string name{};
    std::string branch_id{};
    std::vector<std::string> usi{};
    std::vector<Position> history{};
};

/*
{
  "責務": { "parse_canonical_lines": "定跡の手順を TSV の text から読む（名前\\t枝 ID\\t指し手（空白区切り））" },
  "処理": [
    "空行と # で始まる行を飛ばす。行末の CR を取り除く",
    "タブで区切った 3 項目を求める。指し手は空白で区切る",
    "各指し手を start から合法手として replay する。非合法・空の名前や枝 ID・重複した名前は拒否する"
  ],
  "引数": {
    "text": "手順の TSV 文字列",
    "start": "手順の初期局面（既定は平手）"
  },
  "戻り値": { "lines": "読んだ手順の列（ファイルの順）" },
  "エラー": { "std::invalid_argument": "形式・合法性・名前の重複の違反。メッセージに行番号を含む" }
}
*/
[[nodiscard]] std::vector<CanonicalLine> parse_canonical_lines(std::string_view text,
                                                               const Position& start = Position::startpos());

/*
{
  "責務": { "read_canonical_file": "定跡の TSV ファイルを読んで parse_canonical_lines で検証する" },
  "処理": ["ファイルを開けなければ例外", "内容を parse_canonical_lines へ渡す"],
  "引数": { "path": "定跡ファイルのパス", "start": "手順の初期局面（既定は平手）" },
  "戻り値": { "lines": "読んだ手順の列" },
  "エラー": { "std::runtime_error": "ファイルを開けない", "std::invalid_argument": "内容が不正" }
}
*/
[[nodiscard]] std::vector<CanonicalLine> read_canonical_file(const std::string& path,
                                                             const Position& start = Position::startpos());

/*
{
  "責務": { "build_canonical_book": "手順の列から局面ごとの定跡候補（頻度と件数）を作る" },
  "処理": [
    "各手順の各局面について、指した手の件数を数える",
    "局面ごとに、候補の信頼度 = 件数 / その局面の総件数、重み = 件数 とする",
    "候補は指し手の USI 文字列の順に並べる"
  ],
  "引数": { "lines": "検証済みの手順の列" },
  "戻り値": { "book": "局面の識別子から候補を引ける定跡供給源" },
  "エラー": { "std::invalid_argument": "手順の指し手が合法でない（parse_canonical_lines で検出済みのはず）" }
}
*/
[[nodiscard]] opening::InMemoryOpeningProvider build_canonical_book(const std::vector<CanonicalLine>& lines);

/*
{
  "責務": { "PureBookEngine": "定跡の候補を優先し、無い局面は探索へ戻す Pure/Reference の定跡版 Engine" },
  "処理": [
    "局面の識別子で定跡の候補を引く",
    "候補のうち合法なものを、信頼度が高い順（同じなら重みが大きい順、同じなら先頭）に選ぶ",
    "合法な候補が無ければ fallback の設定で run_tatsumaki を使う（fallback の territory_enabled で領域の有無を決める）"
  ],
  "フィールド": {
    "name_": "Registry 上の個体名（例: pure_kamaitachi_book_v1）",
    "book_": "定跡の供給源（共有して読む）",
    "fallback_": "定跡が無い局面の探索の設定"
  },
  "補足": ["定跡は Book 依存にしない。定跡の終了点は専門性の終了点にしない（探索へ戻す）"]
}
*/
class PureBookEngine final : public Engine {
  public:
    /*
    {
      "責務": { "PureBookEngine": "定跡の供給源と探索へ戻す設定を受けて Engine を作る" },
      "引数": {
        "name": "個体名（空でないこと）",
        "book": "定跡の供給源（null は拒否）",
        "fallback": "定跡が無い局面の探索の設定"
      },
      "エラー": { "std::invalid_argument": "名前が空、定跡が null、または設定が範囲外" }
    }
    */
    PureBookEngine(std::string name, std::shared_ptr<const opening::OpeningProvider> book, TatsumakiConfig fallback);

    /*
    {
      "責務": { "name": "個体名を返す" },
      "戻り値": { "name": "コンストラクタで渡した名前" }
    }
    */
    [[nodiscard]] std::string name() const override;

    /*
    {
      "責務": { "search": "定跡の合法な候補があれば指し、無ければ fallback の探索で指す" },
      "引数": { "position": "探索対象の局面", "limits": "探索の上限" },
      "戻り値": { "result": "探索結果。定跡で指した時は info が book" },
      "副作用": { "なし": "局面は変更しない" },
      "エラー": { "std::invalid_argument": "fallback の探索が受け付けない入力（run_tatsumaki と同じ）" }
    }
    */
    [[nodiscard]] SearchResult search(const Position& position, const SearchLimits& limits) override;

    /*
    {
      "責務": { "history_aware": "fallback の Territory 判定に実対局の履歴を使うため true を返す" },
      "戻り値": { "aware": "true" }
    }
    */
    [[nodiscard]] bool history_aware() const override;

    /*
    {
      "責務": { "search": "定跡を引き、無ければ実対局の履歴つきで fallback の探索をする" },
      "引数": { "request": "局面・上限・履歴。履歴の末尾は局面と一致すること" },
      "戻り値": { "result": "探索結果。定跡で指した時は info が book" },
      "エラー": { "std::invalid_argument": "履歴が空、または末尾が局面と一致しない" }
    }
    */
    [[nodiscard]] SearchResult search(const SearchRequest& request) override;

  private:
    /*
    {
      "責務": { "book_result": "定跡の合法な候補があれば、その探索結果を返す" },
      "引数": { "position": "局面" },
      "戻り値": { "result": "定跡の結果。合法な候補が無ければ空" }
    }
    */
    [[nodiscard]] std::optional<SearchResult> book_result(const Position& position) const;

    std::string name_;
    std::shared_ptr<const opening::OpeningProvider> book_;
    TatsumakiConfig fallback_;
};

} // namespace kadoka::shogi::tatsumaki
