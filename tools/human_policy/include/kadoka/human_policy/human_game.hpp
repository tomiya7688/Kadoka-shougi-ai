#pragma once

// {
//   責務: [Shougi man（#361）の人間棋譜のデータ型と、human-vs-human の判定を提供する（取得元に依存しない純粋部分）],
//   依存: [標準ライブラリのみ]
// }

#include <optional>
#include <string>
#include <vector>

namespace kadoka::human_policy {

/* {
  "責務": { "GameOrigin": "棋譜の由来を表す。人間同士の対局だけを Human Policy の教師にする判定に使う" },
  "値": {
    "human_vs_human": "人間同士の対局（学習に使ってよい唯一の由来）",
    "self_play": "自己対局の棋譜（教師に混ぜない）",
    "engine_game": "エンジン同士の対局（教師に混ぜない）",
    "ai_record": "Floodgate 等の AI 棋譜（教師に混ぜない）",
    "unknown": "由来が確認できない棋譜（安全側で教師に使わない）"
  },
  "補足": [
    "この列挙に無い由来は作らない。取得元の由来が判別できない場合は unknown とする"
  ]
} */
enum class GameOrigin {
    human_vs_human,
    self_play,
    engine_game,
    ai_record,
    unknown,
};

/* {
  "責務": { "GameResult": "対局結果を表す。手番基準ではなく先手・後手基準で持つ" },
  "値": {
    "sente_win": "先手の勝ち",
    "gote_win": "後手の勝ち",
    "draw": "引き分け",
    "unfinished": "終局していない、または結果が不明"
  }
} */
enum class GameResult {
    sente_win,
    gote_win,
    draw,
    unfinished,
};

/* {
  "責務": { "HumanGame": "1局の人間棋譜のレコードを保持する（Issue #361 の Dataset schema）" },
  "フィールド": {
    "source": "取得元の識別子",
    "game_id_hash": "対局IDのハッシュ値（生のIDは残さない）",
    "origin": "棋譜の由来（GameOrigin）",
    "player_strength_sente": "先手の対局時点の棋力（情報源の尺度。不明なら nullopt）",
    "player_strength_gote": "後手の対局時点の棋力（情報源の尺度。不明なら nullopt）",
    "strength_system": "棋力の尺度の名前（情報源ごとに異なる）",
    "moves": "指し手の列（USI 形式などの文字列。合法手の検証は Core 側）",
    "result": "対局結果（GameResult）",
    "time_control": "持ち時間の表記",
    "date_bucket": "対局日の粗い区分（生の日時を残さない）",
    "human_verified": "人間同士であることを取得元の情報で確認できたか"
  },
  "補足": [
    "不要なプレイヤーIDは学習 dataset に残さない（Issue #361 Dataset schema）",
    "棋力の境界値は取得後の分布で決めるため、この型は境界値を持たない"
  ]
} */
struct HumanGame {
    std::string source;
    std::string game_id_hash;
    GameOrigin origin = GameOrigin::unknown;
    std::optional<double> player_strength_sente;
    std::optional<double> player_strength_gote;
    std::string strength_system;
    std::vector<std::string> moves;
    GameResult result = GameResult::unfinished;
    std::string time_control;
    std::string date_bucket;
    bool human_verified = false;
};

/* {
  "責務": { "is_human_vs_human": "1局の棋譜が人間同士の対局として Human Policy の教師に使えるかを判定する" },
  "処理": [
    "由来が human_vs_human であることを確かめる",
    "取得元で人間同士と確認できている（human_verified）ことを確かめる",
    "指し手が1手以上あることを確かめる"
  ],
  "引数": { "game": "判定する棋譜" },
  "戻り値": { "usable": "教師に使えるならtrue。由来・確認・指し手のいずれかが満たされなければfalse" },
  "副作用": [ "なし" ],
  "エラー": { "なし": "不完全な棋譜は例外にせず false とする" },
  "補足": [
    "棋力の有無は判定しない。棋力が無い手は assign_mover_level が割り当てずに除外する",
    "AI・bot の判定は取得元の情報（human_verified）に依る。取得元の棋譜形式は未確定のため、確認できない棋譜は除外する"
  ]
} */
bool is_human_vs_human(const HumanGame& game);

} // namespace kadoka::human_policy
