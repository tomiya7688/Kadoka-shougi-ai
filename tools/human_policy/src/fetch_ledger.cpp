#include "kadoka/human_policy/fetch_ledger.hpp"

#include <stdexcept>

namespace kadoka::human_policy {
namespace {

/* {
  "責務": { "validate_token": "保存形式の1項目として安全な値かを検査する" },
  "処理": [ "改行・復帰・タブを含むかを調べ、含むなら例外にする" ],
  "引数": {
    "value": "検査する値",
    "what": "エラー文に出す項目名"
  },
  "戻り値": {},
  "副作用": [ "なし" ],
  "エラー": { "std::invalid_argument": "区切り文字を含む場合" }
} */
void validate_token(std::string_view value, const char* what) {
    if (value.find_first_of("\t\r\n") != std::string_view::npos)
        throw std::invalid_argument(std::string(what) + " must not contain tab or line break");
}

/* {
  "責務": { "validate_game_id": "対局IDハッシュが空でなく区切り文字を含まないかを検査する" },
  "処理": [ "空文字を拒否する", "区切り文字を拒否する" ],
  "引数": { "game_id_hash": "検査する対局IDハッシュ" },
  "戻り値": {},
  "副作用": [ "なし" ],
  "エラー": { "std::invalid_argument": "空、または区切り文字を含む場合" }
} */
void validate_game_id(std::string_view game_id_hash) {
    if (game_id_hash.empty())
        throw std::invalid_argument("game_id_hash must not be empty");
    validate_token(game_id_hash, "game_id_hash");
}

} // namespace

/* {
  "責務": { "record_if_new": "対局IDが未取得なら記録して true を返し、取得済みなら何もせず false を返す" },
  "処理": [ "対局IDハッシュを検査する", "集合へ挿入し、挿入できたかを返す" ],
  "引数": { "game_id_hash": "対局IDのハッシュ値" },
  "戻り値": { "bool": "新しく記録したなら true" },
  "副作用": [ "取得済みの集合を更新する" ],
  "エラー": { "std::invalid_argument": "対局IDハッシュが不正な場合" }
} */
bool FetchLedger::record_if_new(std::string_view game_id_hash) {
    validate_game_id(game_id_hash);
    return game_ids_.emplace(game_id_hash).second;
}

/* {
  "責務": { "contains": "対局IDが取得済みかを調べる" },
  "処理": [ "対局IDハッシュを検査する", "集合に含まれるかを返す" ],
  "引数": { "game_id_hash": "調べる対局IDのハッシュ値" },
  "戻り値": { "bool": "取得済みなら true" },
  "副作用": [ "なし" ],
  "エラー": { "std::invalid_argument": "対局IDハッシュが不正な場合" }
} */
bool FetchLedger::contains(std::string_view game_id_hash) const {
    validate_game_id(game_id_hash);
    return game_ids_.find(game_id_hash) != game_ids_.end();
}

/* {
  "責務": { "game_count": "取得済みの対局数を返す" },
  "処理": [ "集合の大きさを返す" ],
  "引数": {},
  "戻り値": { "std::size_t": "記録されている対局IDの個数" },
  "副作用": [ "なし" ],
  "エラー": {}
} */
std::size_t FetchLedger::game_count() const {
    return game_ids_.size();
}

/* {
  "責務": { "set_cursor": "再開用カーソルを更新する" },
  "処理": [ "区切り文字を検査する", "カーソルを置き換える" ],
  "引数": { "cursor": "取得元の次ページを指す値。空文字は先頭" },
  "戻り値": {},
  "副作用": [ "カーソルを置き換える" ],
  "エラー": { "std::invalid_argument": "区切り文字を含む場合" }
} */
void FetchLedger::set_cursor(std::string_view cursor) {
    validate_token(cursor, "cursor");
    cursor_.assign(cursor);
}

/* {
  "責務": { "cursor": "現在の再開用カーソルを返す" },
  "処理": [ "保持しているカーソルへの参照を返す" ],
  "引数": {},
  "戻り値": { "std::string": "カーソル（先頭からなら空文字）" },
  "副作用": [ "なし" ],
  "エラー": {}
} */
const std::string& FetchLedger::cursor() const {
    return cursor_;
}

/* {
  "責務": { "serialize": "台帳を保存用のテキストにする" },
  "処理": [
    "先頭行に cursor とタブと値、改行を書く",
    "取得済みの対局IDごとに game とタブと値、改行を昇順で書く"
  ],
  "引数": {},
  "戻り値": { "std::string": "保存用テキスト" },
  "副作用": [ "なし" ],
  "エラー": {}
} */
std::string FetchLedger::serialize() const {
    std::string text = "cursor\t" + cursor_ + "\n";
    for (const auto& id : game_ids_) {
        text += "game\t";
        text += id;
        text += '\n';
    }
    return text;
}

/* {
  "責務": { "deserialize": "保存用テキストから台帳を復元する" },
  "処理": [
    "改行ごとに行を分け、各行の接頭辞で cursor と game を判定する",
    "先頭は必ず cursor 行とし、cursor 行は1回だけ許す",
    "game 行の対局IDは record_if_new と同じ検査をかける",
    "重複した対局IDや未知の接頭辞は拒否する"
  ],
  "引数": { "text": "serialize が出力したテキスト" },
  "戻り値": { "FetchLedger": "復元した台帳" },
  "副作用": [ "なし" ],
  "エラー": { "std::invalid_argument": "形式が一致しない、または対局IDが重複する場合" }
} */
FetchLedger FetchLedger::deserialize(std::string_view text) {
    FetchLedger ledger;
    bool has_cursor = false;
    std::size_t pos = 0;
    while (pos < text.size()) {
        const std::size_t end = text.find('\n', pos);
        if (end == std::string_view::npos)
            throw std::invalid_argument("ledger line must end with a line break");
        const std::string_view line = text.substr(pos, end - pos);
        pos = end + 1;

        if (line.substr(0, 7) == "cursor\t") {
            // cursor 行は先頭に1回だけ許す。game 行は cursor 行の後にしか現れない
            if (has_cursor)
                throw std::invalid_argument("cursor line must appear once, first");
            ledger.set_cursor(line.substr(7));
            has_cursor = true;
        } else if (line.substr(0, 5) == "game\t") {
            if (!has_cursor)
                throw std::invalid_argument("cursor line must come first");
            if (!ledger.record_if_new(line.substr(5)))
                throw std::invalid_argument("duplicate game_id_hash in ledger");
        } else {
            throw std::invalid_argument("unknown ledger line prefix");
        }
    }
    if (!has_cursor)
        throw std::invalid_argument("ledger must start with a cursor line");
    return ledger;
}

} // namespace kadoka::human_policy
