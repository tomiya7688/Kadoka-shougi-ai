#pragma once

#include "kadoka/runtime/game_outcome.hpp"
#include "kadoka/runtime/headless_match.hpp"

#include <cstdint>
#include <optional>
#include <vector>

namespace kadoka::shogi::runtime {

/*
{
  "責務": "対局者（Player A / Player B）を表す。手番の色とは独立した参加者の識別子",
  "フィールド": {
    "PlayerA": "最初の盤で先手を持つ参加者",
    "PlayerB": "最初の盤で後手を持つ参加者"
  }
}
*/
enum class SeriesParticipant : std::uint8_t {
    PlayerA,
    PlayerB,
};

/*
{
  "責務": "指し直し盤での持ち時間の扱いを表す",
  "フィールド": {
    "ResetConfigured": "各参加者の設定された持ち時間と秒読みに戻す",
    "CarryRemainingMain": "残りの持ち時間は参加者に従って引き継ぐ。秒読みは参加者の設定値のまま"
  },
  "補足": "JSA ルールは指し直しの時計をイベント規定に委ねるため、Runtime は解釈を固定しない。既定値は仮の値（#83）"
}
*/
enum class ReplayClockPolicy : std::uint8_t {
    ResetConfigured,
    CarryRemainingMain,
};

/*
{
  "責務": "連盟の対局列（Series）の終了状態を表す",
  "フィールド": {
    "Decided": "勝者が決まった",
    "Draw": "真の引き分けで終わった。勝者は無い",
    "UnresolvedBoard": "盤の結果が未確定で止まった。勝者は無い",
    "ReplayLimit": "max_replays に達し、最後の盤も指し直し（ReplayRequired）のまま。勝者は無い"
  }
}
*/
enum class ReplaySeriesStatus : std::uint8_t {
    Decided,
    Draw,
    UnresolvedBoard,
    ReplayLimit,
};

/*
{
  "責務": "1人の参加者が持つ探索条件と対局時計の設定を保持する",
  "フィールド": {
    "search": "参加者の探索条件。盤をまたいで参加者に従う",
    "time_control": "参加者の持ち時間と秒読み。空なら公式の対局時計を使わない"
  }
}
*/
struct SeriesParticipantSettings {
    SearchLimits search{};
    std::optional<PlayerTimeControl> time_control{};
};

/*
{
  "責務": "Replay Series Orchestrator の実行条件を保持する",
  "フィールド": {
    "player_a": "Player A の探索条件と時計",
    "player_b": "Player B の探索条件と時計",
    "board_rules": "1盤の Headless Match の規則（試行回数・手数上限・持将棋規則など）。black_* / white_* の探索条件と時計は参加者の設定で上書きする",
    "clock_policy": "指し直し盤での持ち時間の扱い。既定値は仮の値（#83）",
    "max_replays": "指し直し盤の上限（最初の盤は数えない）。到達して最後の盤も ReplayRequired なら ReplayLimit で止まる。既定値は仮の値（#83）"
  }
}
*/
struct ReplaySeriesLimits {
    SeriesParticipantSettings player_a{};
    SeriesParticipantSettings player_b{};
    MatchLimits board_rules{};
    ReplayClockPolicy clock_policy{ReplayClockPolicy::ResetConfigured}; // 仮の値（#83）
    std::uint32_t max_replays{10}; // 仮の値（#83）
};

/*
{
  "責務": "1盤の対局記録と、その盤で各参加者がどの色だったかを保持する（対局の出自の記録）",
  "フィールド": {
    "board_index": "盤の番号。0 が最初の盤、1 以降が指し直し盤",
    "black_participant": "この盤で先手を持った参加者",
    "white_participant": "この盤で後手を持った参加者",
    "match": "Headless Match Runtime が返した1盤の結果（MatchResult）"
  }
}
*/
struct ReplayBoardRecord {
    std::uint32_t board_index{0};
    SeriesParticipant black_participant{SeriesParticipant::PlayerA};
    SeriesParticipant white_participant{SeriesParticipant::PlayerB};
    MatchResult match{};
};

/*
{
  "責務": "Series 全体の結果を保持する。勝者は Player A / Player B で表す",
  "フィールド": {
    "status": "Series の終了状態",
    "winner": "勝者の参加者。Decided のときだけ値がある",
    "loser": "敗者の参加者。Decided のときだけ値がある",
    "boards": "実行した盤の記録を実行順に並べたもの。各盤が指し直しの provenance になる"
  }
}
*/
struct ReplaySeriesResult {
    ReplaySeriesStatus status{ReplaySeriesStatus::UnresolvedBoard};
    std::optional<SeriesParticipant> winner{};
    std::optional<SeriesParticipant> loser{};
    std::vector<ReplayBoardRecord> boards{};
};

/*
{
  "責務": "指し直し（ReplayRequired）を繰り返して Series の勝者を決める。盤の裁定は Headless Match Runtime に任せる",
  "処理": [
    "最初の盤を initial_position から始め、Player A を先手に置いて Headless Match を1盤実行する",
    "盤の結果が勝ち負けなら、勝者の盤の色を参加者に戻して Series を終える",
    "真の引き分け・未確定の盤なら、その状態で Series を終える",
    "ReplayRequired で max_replays に達していれば ReplayLimit で終える。勝者は作らない",
    "それ以外は次の盤を標準初期局面から始め、先手後手を入れ替える。CarryRemainingMain なら残り持ち時間を参加者に引き継ぐ"
  ],
  "引数": {
    "player_a_engine": "Player A の探索エンジン",
    "player_b_engine": "Player B の探索エンジン",
    "initial_position": "最初の盤の局面",
    "limits": "Series の実行条件"
  },
  "戻り値": {
    "series": "Series の終了状態、勝者・敗者、盤の記録"
  },
  "副作用": {
    "player_a_engine / player_b_engine": "Headless Match Runtime 経由で探索を呼ぶ。エンジンの内部状態は盤をまたいで保持される"
  },
  "エラー": {
    "std::logic_error": "勝ちの盤に勝者が無い、Headless Match Runtime の不変条件に反する場合（通常は到達しない）"
  },
  "補足": [
    "指し直し盤は常に Position::startpos() から始める",
    "max_replays は最初の盤を数えない",
    "Series 層は着手や勝敗の規則を再実装しない。1盤の裁定は run_headless_match に任せる"
  ]
}
*/
[[nodiscard]] ReplaySeriesResult run_replay_series(
    Engine& player_a_engine,
    Engine& player_b_engine,
    const Position& initial_position,
    const ReplaySeriesLimits& limits = {}
);

} // namespace kadoka::shogi::runtime
