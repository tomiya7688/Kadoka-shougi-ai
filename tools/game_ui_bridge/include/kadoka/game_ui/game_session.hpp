#pragma once

#include "kadoka/position.hpp"
#include "kadoka/runtime/game_outcome.hpp"
#include "kadoka/runtime/match_clock.hpp"

#include <chrono>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace kadoka::game_ui {

/*
{
  "責務": { "GameSession": "人間同士の1局を保持し、画面からの1行の要求を1行の応答へ変える" },
  "フィールド": {
    "position_": "現在の局面（C++ の既存ルールで合法手判定と着手を行う）",
    "moves_": "着手した指し手の USI 文字列の並び",
    "last_move_": "直前の着手の USI 文字列（無ければ空）",
    "outcome_": "終局の結果。対局中は空",
    "clock_": "持ち時間と秒読みの計算（既存の MatchClock）",
    "turn_started_": "現在の手番が始まった時刻（経過時間の基準）"
  },
  "処理": ["要求を JSON として読む", "op に応じて新規対局・着手・投了・状態取得を行う", "結果と状態を1行の JSON にする"],
  "副作用": ["局面・着手履歴・時計・終局結果を変更する（new_game・move・resign）"],
  "補足": [
    "1局は1つの GameSession で扱う。画面からは1つの常駐プロセスとして使う（ADR-0003）",
    "持ち時間は 5 分、秒読みは 10 秒（1 手 10 秒の制限を含む）。MatchClock の規則に従う"
  ]
}
*/
class GameSession {
  public:
    /*
{
  "責務": { "GameSession": "平手の初期局面で、持ち時間 5 分・秒読み 10 秒の対局を始める" },
  "処理": ["初期局面を平手にする", "時計を両者 5 分・秒読み 10 秒で作る", "先手の手番の開始時刻を記録する"],
  "引数": {},
  "戻り値": {},
  "副作用": ["内部状態を初期化する"],
  "エラー": {}
}
    */
    GameSession();

    /*
{
  "責務": { "handle_request": "1行の JSON 要求を処理し、1行の JSON 応答を返す" },
  "処理": [
    "JSON として読み、失敗なら error を返す",
    "op が new_game・move・resign・state のどれかを判定する",
    "対応する処理を行い、状態を添えて返す"
  ],
  "引数": { "line": "1行の JSON 要求（改行を含まない）" },
  "戻り値": { "response": "1行の JSON 応答。ok・accepted・reason・state・error を含む" },
  "副作用": ["op が new_game・move・resign の時は内部状態を変える"],
  "エラー": {
    "invalid_json": "JSON として読めない",
    "unknown_op": "op が未知、または無い",
    "invalid_sfen": "new_game の sfen が読めない",
    "invalid_elapsed": "elapsed_ms が負や整数でない"
  },
  "補足": ["違法手は ok を true、accepted を false、reason を illegal_move として返し、局面は変えない"]
}
    */
    [[nodiscard]] std::string handle_request(std::string_view line);

  private:
    /*
{
  "責務": { "start_game": "指定の局面（省略時は平手）から新しい対局を始める" },
  "処理": ["局面を作る", "履歴・終局・最終着手を消す", "時計を作り直し、先手の手番を始める"],
  "引数": { "sfen": "開始局面の SFEN（空なら平手）" },
  "戻り値": {},
  "副作用": ["局面・履歴・時計・終局結果を置き換える"],
  "エラー": { "std::invalid_argument": "SFEN が読めない" }
}
    */
    void start_game(const std::string& sfen);

    /*
{
  "責務": { "apply_move": "着手の要求を検査し、受理されれば局面を進める" },
  "処理": [
    "終局済みなら game_over を返す",
    "USI を合法手に照合し、無ければ illegal_move を返す",
    "経過時間を手番側の時計に加える。時間切れなら終局させる",
    "着手して終局判定を行う"
  ],
  "引数": {
    "usi": "着手の USI 文字列",
    "elapsed": "この手の経過時間"
  },
  "戻り値": { "reason": "受理されなかった理由（受理時は空）" },
  "副作用": ["局面・着手履歴・時計・終局結果を変える（受理時と時間切れ時）"],
  "エラー": { "illegal_move": "合法手に無い、または形式が不正", "time_forfeit": "持ち時間を超えた" }
}
    */
    std::optional<std::string> apply_move(const std::string& usi, std::chrono::nanoseconds elapsed);

    /*
{
  "責務": { "build_state": "画面に出す局面・合法手・時計・終局結果を1つの JSON オブジェクトにする" },
  "処理": [
    "盤面を 81 マスの駒記号にする（上段の左から）",
    "持ち駒を種類ごとの枚数にする",
    "合法手と着手履歴を USI で並べる",
    "手番側の残り時間は、経過時間を引いて返す"
  ],
  "引数": {},
  "戻り値": { "json": "state オブジェクトの JSON 文字列" },
  "副作用": [],
  "エラー": {}
}
    */
    [[nodiscard]] std::string build_state() const;

    shogi::Position position_{};
    std::vector<std::string> moves_{};
    std::string last_move_{};
    std::optional<shogi::runtime::GameOutcome> outcome_{};
    shogi::runtime::MatchClock clock_;
    std::chrono::steady_clock::time_point turn_started_{};
};

} // namespace kadoka::game_ui
