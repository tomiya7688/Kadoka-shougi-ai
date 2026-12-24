#pragma once

#include <string>
#include <string_view>
#include <vector>

namespace kadoka::datagen {

/* {
  "責務": "RestoredHistory: 初期局面と指し手列を合法に再生して得た履歴（手数ごとの SFEN 列）を保持する",
  "フィールド": {
    "sfen_by_ply": "0手目（初期局面）から最終手後までの SFEN。要素数は指し手数 + 1"
  },
  "補足": "中断した対局の再開では、ここで得た最終局面から続きの指し手を合法に再生する（#500）"
} */
struct RestoredHistory {
    std::vector<std::string> sfen_by_ply;
};

/* {
  "責務": "restore_history: 初期局面と USI の指し手列から、各手後の局面を合法再生して復元する",
  "引数": "initial_sfen: 開始局面の SFEN / usi_moves: 先頭から順の USI 指し手列",
  "戻り値": "各手番後の SFEN 列を持つ RestoredHistory",
  "処理": "初期局面を解析し、各指し手を合法手の中から USI 文字列で探して適用する。見つからない手は拒否する",
  "補足": "不正な SFEN・非合法な指し手は std::invalid_argument（手数の位置を含む）。空の指し手列は初期局面だけを返す（#500）"
} */
[[nodiscard]] RestoredHistory restore_history(std::string_view initial_sfen, const std::vector<std::string>& usi_moves);

} // namespace kadoka::datagen
