#pragma once

// {
//   責務: [Shougi man（#361）の Gentle Fetcher が使う取得台帳（取得済みの対局IDハッシュと再開用カーソル）を提供する（通信を行わない純粋な部分）],
//   依存: [標準ライブラリのみ]
// }

#include <cstddef>
#include <functional>
#include <set>
#include <string>
#include <string_view>

namespace kadoka::human_policy {

/* {
  "責務": { "FetchLedger": "取得済みの対局ID（ハッシュ値）と再開用のカーソルを保持し、同じ対局の重複取得を防ぐ。通信は行わない" },
  "フィールド": {
    "game_ids": "取得済みの対局ID（ハッシュ値）の集合。生の対局IDやプレイヤーIDは保持しない",
    "cursor": "取得元の次ページを指す再開用カーソル。空なら先頭から始まる"
  },
  "補足": [
    "保存形式は1行1項目のテキストで、先頭行が cursor、続く行が game を表す（serialize と deserialize を参照）",
    "改行・タブ・空文字を含む値は保存できないため拒否する（行の区切りを壊さないため）",
    "Issue #361 の Gentle Fetcher の resumable cursor / checkpoint と dedupe に対応する"
  ]
} */
class FetchLedger {
  public:
    /* {
      "責務": { "record_if_new": "対局IDが未取得なら記録して true を返し、取得済みなら何もせず false を返す" },
      "処理": [
        "対局IDハッシュを検査する（空・改行・タブ・復帰を含むものは拒否）",
        "集合に無ければ追加して true を返す",
        "既にあれば false を返す"
      ],
      "引数": { "game_id_hash": "対局IDのハッシュ値" },
      "戻り値": { "bool": "新しく記録したなら true、既に取得済みなら false" },
      "副作用": [ "取得済みの集合を更新する" ],
      "エラー": { "std::invalid_argument": "対局IDハッシュが空、または区切り文字を含む場合" }
    } */
    bool record_if_new(std::string_view game_id_hash);

    /* {
      "責務": { "contains": "対局IDが取得済みかを調べる" },
      "引数": { "game_id_hash": "調べる対局IDのハッシュ値" },
      "戻り値": { "bool": "取得済みなら true" },
      "副作用": [ "なし" ],
      "エラー": { "std::invalid_argument": "対局IDハッシュが空、または区切り文字を含む場合" }
    } */
    bool contains(std::string_view game_id_hash) const;

    /* {
      "責務": { "game_count": "取得済みの対局数を返す" },
      "戻り値": { "std::size_t": "記録されている対局IDの個数" },
      "副作用": [ "なし" ],
      "エラー": {}
    } */
    std::size_t game_count() const;

    /* {
      "責務": { "set_cursor": "再開用カーソルを更新する" },
      "引数": { "cursor": "取得元の次ページを指す値。空文字は先頭を表す" },
      "戻り値": {},
      "副作用": [ "カーソルを置き換える" ],
      "エラー": { "std::invalid_argument": "改行・タブ・復帰を含む場合" }
    } */
    void set_cursor(std::string_view cursor);

    /* {
      "責務": { "cursor": "現在の再開用カーソルを返す" },
      "戻り値": { "std::string": "カーソル（先頭からなら空文字）" },
      "副作用": [ "なし" ],
      "エラー": {}
    } */
    const std::string& cursor() const;

    /* {
      "責務": { "serialize": "台帳を保存用のテキストにする" },
      "処理": [
        "先頭行に cursor とタブと値を書く",
        "続けて取得済みの対局IDごとに game とタブと値を書く（順序は集合の昇順）"
      ],
      "戻り値": { "std::string": "保存用テキスト（各行は改行で終わる）" },
      "副作用": [ "なし" ],
      "エラー": {}
    } */
    std::string serialize() const;

    /* {
      "責務": { "deserialize": "保存用テキストから台帳を復元する" },
      "処理": [
        "各行を読み、cursor 行は1回だけ許し、game 行は対局IDとして記録する",
        "空行・未知の接頭辞・cursor 行の重複・不正な値は拒否する"
      ],
      "引数": { "text": "serialize が出力したテキスト" },
      "戻り値": { "FetchLedger": "復元した台帳" },
      "副作用": [ "なし" ],
      "エラー": { "std::invalid_argument": "形式が serialize の出力と一致しない場合" }
    } */
    static FetchLedger deserialize(std::string_view text);

  private:
    std::set<std::string, std::less<>> game_ids_;
    std::string cursor_;
};

} // namespace kadoka::human_policy
