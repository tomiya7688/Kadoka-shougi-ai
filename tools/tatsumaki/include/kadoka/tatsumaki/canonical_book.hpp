#pragma once

// たつまき（Issue #337）の canonical / branch 定跡データの取り込み口と、Pure/Reference の定跡版を定義する。
// 定跡は候補手の供給源（OpeningProvider）として使い、無い局面は探索へ戻す（Book 依存にしない）。
// 定跡データは本リポジトリに無いため、取り込み口と検証だけを作る（#337）。

#include "kadoka/best/participant_registry.hpp"
#include "kadoka/engine.hpp"
#include "kadoka/opening/opening_provider.hpp"
#include "kadoka/position.hpp"
#include "kadoka/tatsumaki/tatsumaki_engine.hpp"

#include <cstddef>
#include <memory>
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
  "責務": { "position_key": "局面の識別子（盤面・持ち駒・手番）を返す。手数は含めない" },
  "処理": ["to_sfen の先頭 3 項目（盤面・手番・持ち駒）を使う"],
  "引数": { "position": "識別する局面" },
  "戻り値": { "key": "局面の識別子" }
}
*/
[[nodiscard]] std::string position_key(const Position& position);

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

  private:
    std::string name_;
    std::shared_ptr<const opening::OpeningProvider> book_;
    TatsumakiConfig fallback_;
};

// Pure/Reference の定跡版の Registry 上の個体名（Issue #337 の正式名）。
// 定跡あり・領域なしの探索（pure_kamaitachi_book_v1）。
inline constexpr std::string_view kPureKamaitachiBookV1 = "pure_kamaitachi_book_v1";
// 定跡あり・領域つきの探索（pure_opening_specialization_kamaitachi_v1）。
inline constexpr std::string_view kPureOpeningSpecializationKamaitachiV1 = "pure_opening_specialization_kamaitachi_v1";
// 定跡なし・領域つきの探索（pure_kamaitachi_territory_v1）。
inline constexpr std::string_view kPureKamaitachiTerritoryV1 = "pure_kamaitachi_territory_v1";

/*
{
  "責務": { "make_pure_variant_engine": "Pure/Reference の個体名に対応する定跡版 Engine を作る" },
  "処理": [
    "pure_kamaitachi_book_v1 は lines の定跡と territory_enabled=false の fallback を使う",
    "pure_opening_specialization_kamaitachi_v1 は lines の定跡と territory_enabled=true の fallback を使う",
    "pure_kamaitachi_territory_v1 は定跡を空にし territory_enabled=true の fallback を使う（定跡なしの領域つき探索）",
    "個体名が上の 3 件以外なら拒否する"
  ],
  "引数": { "variant": "Pure/Reference の個体名", "lines": "取り込み済みの定跡の手順" },
  "戻り値": { "engine": "PureBookEngine。name() は個体名と同じ" },
  "エラー": { "std::invalid_argument": "個体名が未知、または lines の定跡が不正" }
}
*/
[[nodiscard]] std::unique_ptr<PureBookEngine> make_pure_variant_engine(std::string_view variant,
                                                                       const std::vector<CanonicalLine>& lines);

/*
{
  "責務": { "make_pure_participant": "Pure/Reference の個体を Registry 用に作る（定跡の内容と fallback 設定を config hash に入れる）" },
  "処理": [
    "make_pure_variant_engine と同じ定跡の内容（領域なし版でも定跡を使う版でも、定跡なし版は空）を使う",
    "family と model_id に個体名を入れる",
    "定跡の手順と fallback 設定を search_config_hash に入れ、ID を設定する"
  ],
  "引数": { "variant": "Pure/Reference の個体名", "lines": "取り込み済みの定跡の手順" },
  "戻り値": { "participant": "config hash と ID を設定した個体" },
  "エラー": { "std::invalid_argument": "個体名が未知" },
  "補足": ["定跡の内容が変わると ID も変わる。定跡なし版の ID は定跡の内容に依らない"]
}
*/
[[nodiscard]] best::Participant make_pure_participant(std::string_view variant,
                                                      const std::vector<CanonicalLine>& lines);

} // namespace kadoka::shogi::tatsumaki
