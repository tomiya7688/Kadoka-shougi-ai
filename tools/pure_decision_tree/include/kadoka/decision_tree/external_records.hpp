#pragma once

#include "kadoka/decision_tree/training.hpp"
#include "kadoka/training/parser.hpp"

#include <cstddef>
#include <cstdint>
#include <istream>
#include <vector>

namespace kadoka::shogi::decision_tree {

/*
{
  "責務": { "ExternalImportReport": "外部棋譜の取り込みで使った対局数・除外した対局数・行数を保持する" },
  "フィールド": {
    "games_imported": "取り込んだ対局数",
    "games_skipped": "除外した対局数（開始局面が読めない、または合法手でない手を含む）",
    "rows": "追加した行数"
  }
}
*/
struct ExternalImportReport {
    std::size_t games_imported{0};
    std::size_t games_skipped{0};
    std::size_t rows{0};
};

/*
{
  "責務": { "read_core_history": "Core の盤面 JSONL と補助 JSONL（棋譜の手と結果）を読み、対局の記録の列にする" },
  "処理": [
    "training の CoreHistoryParser で 2 つの入力を結合する",
    "解析エラーが 1 件でもあれば例外にし、壊れた棋譜を黙って混ぜない"
  ],
  "引数": {
    "board": "盤面 JSONL（schema kadoka.board_state）",
    "aux": "補助 JSONL（schema kadoka.game_aux）"
  },
  "戻り値": { "records": "対局ごとの解析結果（記録順）" },
  "エラー": { "std::invalid_argument": "解析エラーがある、または入力が読めない" }
}
*/
[[nodiscard]] std::vector<training::ParsedRecord> read_core_history(std::istream& board, std::istream& aux);

/*
{
  "責務": { "append_external_records": "外部棋譜の対局を、手番視点の行にして学習・検証データへ対局単位で追加する" },
  "処理": [
    "game_id が続く盤面記録を 1 対局にまとめ、先頭の SFEN から Accepted の手を Core の合法手で確かめながら指し、各局面の特徴を記録する",
    "投了・終局の結果があれば勝ち +1・負け -1 を付け、無ければ探索の評価 search_value_of を付ける（自己生成と同じ規則）",
    "対局の番号（記録の順）が heldout_modulo の倍数なら検証データ、それ以外は学習データへ入れる",
    "合法でない手や読めない開始局面を含む対局は、行を作らず除外する"
  ],
  "引数": {
    "split": "追加先の学習・検証データ",
    "records": "外部棋譜の盤面記録（read_core_history の結果）",
    "heldout_modulo": "対局番号がこの値の倍数の対局を検証データにする（2 以上）",
    "first_group": "この棋譜の先頭対局の group 番号（自己生成の対局番号と重ならない値）"
  },
  "戻り値": { "report": "取り込みの件数" },
  "副作用": { "split": "行が増える" },
  "エラー": { "std::invalid_argument": "heldout_modulo が 2 未満" },
  "補足": ["外部棋譜の未決着の目標値は暫定の探索設定を使う（#476）"]
}
*/
[[nodiscard]] ExternalImportReport append_external_records(SplitDataset& split,
                                                           const std::vector<training::ParsedRecord>& records,
                                                           std::uint32_t heldout_modulo, std::uint32_t first_group);

} // namespace kadoka::shogi::decision_tree
