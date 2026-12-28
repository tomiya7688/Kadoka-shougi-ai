#pragma once

#include "kadoka/diffu_search/tokens.hpp"

#include <cstdint>
#include <iosfwd>
#include <span>

namespace kadoka::diffu_search {

/*
{ "責務": { "SourceKind": "棋譜の出典。誰かのメモ帳（#441）の希少局面は枠だけを持ち、読込は未接続（#441）" } }
*/
enum class SourceKind { self_play, teacher, other_ai, notebook, counterattack };

/*
{ "責務": { "LineKind": "観測された実対局の手順と、教師の読み筋（PV）を区別する" } }
*/
enum class LineKind { observed, teacher_pv };

/*
{ "責務": { "GameRecord": "学習元の1対局（または1本の読み筋）を出典つきで保持する" },
  "フィールド": { "id": "対局ID（分割の単位）", "source": "出典", "line": "実対局か読み筋か", "teacher": "教師の版", "budget": "教師の探索予算", "sfen": "開始局面", "moves": "USI の指し手列", "result": "先手から見た結果（1勝・0引分・-1負け）" } }
*/
struct GameRecord {
    std::string id;
    SourceKind source{SourceKind::self_play};
    LineKind line{LineKind::observed};
    std::string teacher{"none"};
    std::uint64_t budget{0};
    std::string sfen;
    std::vector<std::string> moves;
    int result{0};
};

/*
{ "責務": { "write_record": "GameRecord を1行のタブ区切りで書き出す" }, "処理": ["指し手は空白区切りにする"],
  "引数": { "output": "出力先", "record": "書き出す棋譜" }, "戻り値": [], "エラー": { "std::invalid_argument": "欄にタブか改行がある" } }
*/
void write_record(std::ostream& output, const GameRecord& record);

/*
{ "責務": { "read_records": "write_record の形式を全行読む" }, "処理": ["空行は飛ばす", "欄数・値が不正なら失敗する"],
  "引数": { "input": "入力元" }, "戻り値": { "records": "棋譜の列" }, "エラー": { "std::invalid_argument": "形式が不正" } }
*/
[[nodiscard]] std::vector<GameRecord> read_records(std::istream& input);

/*
{ "責務": { "Split": "対局単位の学習・検証・保留の区分" } }
*/
enum class Split { train, validation, holdout };

/*
{ "責務": { "split_of": "対局IDから区分を決定的に選ぶ" }, "処理": ["FNV-1a の値で 80:10:10 に分ける"],
  "引数": { "game_id": "対局ID" }, "戻り値": { "split": "同じIDは常に同じ区分" } }
*/
[[nodiscard]] Split split_of(const std::string& game_id);

/*
{ "責務": { "ReplayResult": "未来の指し手列を Core で再生した診断" },
  "フィールド": { "legal_prefix": "先頭から連続して合法だった手数", "first_illegal": "最初の不合法位置（無ければ -1）", "state_tokens_checked": "照合した状態token数", "state_mismatches": "再生盤面と違う状態token数", "terminal": "終局（詰み・合法手なし・千日手）に達したか" } }
*/
struct ReplayResult {
    int legal_prefix{0};
    int first_illegal{-1};
    std::size_t state_tokens_checked{0};
    std::size_t state_mismatches{0};
    bool terminal{false};
};

/*
{ "責務": { "is_terminal": "履歴の末尾が終局かを Core の裁定で判定する" }, "処理": ["詰み・合法手なし、次に千日手（連続王手を含む）を調べる"],
  "引数": { "history": "開始から現在までの局面列（空でないこと）" }, "戻り値": { "terminal": "終局なら true" } }
*/
[[nodiscard]] bool is_terminal(std::span<const shogi::Position> history);

/*
{ "責務": { "replay_future": "生成した未来系列を Core で再生し、合法性と盤面整合性を診断する" },
  "処理": ["a_i が合法手（王手放置・二歩・打歩詰めは Core が除く）かを確かめる", "不合法か終局後の手で打ち切る", "生成した s_i を再生盤面と token ごとに比べる"],
  "引数": { "spec": "系列の設定", "history": "現在局面で終わる局面列", "future": "条件部分を除いた未来token列" },
  "戻り値": { "result": "診断結果" }, "エラー": { "std::invalid_argument": "長さが合わない、または履歴が空" } }
*/
[[nodiscard]] ReplayResult replay_future(const SequenceSpec& spec, std::span<const shogi::Position> history,
                                         const std::vector<int>& future);

/*
{ "責務": { "build_condition": "推論と学習で共通の条件tokenを作る。未来の情報は受け取らない" },
  "処理": ["現局面、同一局面の出現回数、直前の着手（新しい順、無い分は PAD）を並べる"],
  "引数": { "spec": "系列の設定", "history": "現在局面で終わる局面列" },
  "戻り値": { "tokens": "条件token列" }, "エラー": { "std::invalid_argument": "履歴が空" } }
*/
[[nodiscard]] std::vector<int> build_condition(const SequenceSpec& spec, std::span<const shogi::Position> history);

/*
{ "責務": { "Example": "系列1件" }, "フィールド": { "condition": "条件token", "future": "復元対象の未来token", "record_id": "元の対局ID" } }
*/
struct Example {
    std::vector<int> condition;
    std::vector<int> future;
    std::string record_id;
};

/*
{ "責務": { "make_examples": "1対局を手ごとの系列例に変換する" },
  "処理": ["開始局面から Core で指し手を再生する", "各手を a0 とした H 手の未来を作る", "棋譜の終わりより先は END（終局mask）にする", "価値は手番側から見た結果にする"],
  "引数": { "spec": "系列の設定", "record": "棋譜" }, "戻り値": { "examples": "系列例の列" },
  "エラー": { "std::invalid_argument": "合法でない手がある" } }
*/
[[nodiscard]] std::vector<Example> make_examples(const SequenceSpec& spec, const GameRecord& record);

} // namespace kadoka::diffu_search
