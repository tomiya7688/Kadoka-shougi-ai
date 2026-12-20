#pragma once

/*
{
  "責務": "迷宮の入口（公式版と純粋版）の Registry 登録、時間設定ごとの対局上限、ai_league の計画による headless 対局を提供する",
  "依存": ["kadoka_shogi_pure_maze_entrance（Engine と複雑性）", "kadoka_shogi_best_manifest（Registry）", "kadoka_shogi_runtime（headless 対局）", "kadoka_shogi_league_scheduler（対局計画）"]
}
*/

#include "kadoka/best/participant_registry.hpp"
#include "kadoka/engine.hpp"
#include "kadoka/league/match_scheduler.hpp"
#include "kadoka/maze/maze_complexity.hpp"
#include "kadoka/maze/maze_entrance.hpp"
#include "kadoka/runtime/headless_match.hpp"

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace kadoka::maze {

/*
{
  "責務": { "TimeControlProfile": "リーグの時間設定（ultra-fast・fast・normal・long）を表す。Issue #326 の time-control benchmark" },
  "補足": ["各設定の1手の時間は暫定値（#326）。時間の違いで勝率がどう変わるかを比べるための区分"]
}
*/
enum class TimeControlProfile : std::uint8_t {
    UltraFast,
    Fast,
    Normal,
    Long,
};

/*
{
  "責務": { "MazeLeagueEntrant": "対局ハーネスへ渡す個体と、その Engine の組" },
  "フィールド": {
    "participant": "Registry へ登録する個体",
    "engine": "対局に使う Engine（寿命は呼び出し側が保証する）"
  }
}
*/
struct MazeLeagueEntrant {
    best::Participant participant{};
    shogi::Engine* engine{nullptr};
};

/*
{
  "責務": { "MazeLeagueGame": "1局の記録を保持する" },
  "フィールド": {
    "match_id": "対局 ID",
    "black_id": "先手の個体 ID",
    "white_id": "後手の個体 ID",
    "seed": "対局の seed",
    "result": "結果名（black_win・white_win・draw など）",
    "plies": "指した手数",
    "black_illegal": "先手の不正出力の回数",
    "white_illegal": "後手の不正出力の回数"
  }
}
*/
struct MazeLeagueGame {
    std::string match_id;
    std::string black_id;
    std::string white_id;
    std::uint64_t seed{0};
    std::string result;
    std::size_t plies{0};
    std::uint32_t black_illegal{0};
    std::uint32_t white_illegal{0};
};

/*
{
  "責務": { "MazeLeagueRun": "対局ハーネスの結果を保持する" },
  "フィールド": { "registry_text": "ParticipantRegistry の保存形式", "games": "対局ログ" }
}
*/
struct MazeLeagueRun {
    std::string registry_text;
    std::vector<MazeLeagueGame> games;
};

/*
{
  "責務": { "time_control_name": "時間設定の名前を返す" },
  "引数": { "profile": "時間設定" },
  "戻り値": { "name": "固定の英語名（ultra_fast・fast・normal・long）" },
  "副作用": { "なし": true },
  "エラー": { "なし": true }
}
*/
[[nodiscard]] std::string_view time_control_name(TimeControlProfile profile);

/*
{
  "責務": { "search_limits_for": "時間設定の1手の制限を作る（暫定値 #326）" },
  "引数": { "profile": "時間設定" },
  "戻り値": { "limits": "時間上限だけを持つ探索の制限" },
  "副作用": { "なし": true },
  "エラー": { "なし": true }
}
*/
[[nodiscard]] shogi::SearchLimits search_limits_for(TimeControlProfile profile);

/*
{
  "責務": { "match_limits_for": "時間設定の対局上限を作る。先後とも同じ制限にする" },
  "引数": { "profile": "時間設定" },
  "戻り値": { "limits": "headless 対局の上限" },
  "副作用": { "なし": true },
  "エラー": { "なし": true }
}
*/
[[nodiscard]] shogi::runtime::MatchLimits match_limits_for(TimeControlProfile profile);

/*
{
  "責務": { "make_maze_participant": "変種と設定から ParticipantRegistry に登録する競技個体を作る" },
  "処理": [
    "family と model_id に変種の Registry ID を入れ、種別 classical・層 raw にする",
    "設定の各値を search_config_hash に入れる",
    "orchestrator と時間設定の hash を作り、個体 ID を生成する"
  ],
  "引数": { "variant": "変種", "options": "探索の設定（変種は引数の値で上書きする）" },
  "戻り値": { "participant": "設定 hash と ID を設定した個体" },
  "副作用": { "なし": true },
  "エラー": { "なし": true }
}
*/
[[nodiscard]] best::Participant make_maze_participant(MazeVariant variant, const MazeOptions& options = {});

/*
{
  "責務": { "register_maze_participants": "4変種（公式版と純粋版3種）を共通 ParticipantRegistry へ登録する" },
  "引数": { "registry": "登録先の共通 Registry", "options": "探索の設定（変種は各変種で上書きする）" },
  "戻り値": { "participants": "登録した個体の一覧" },
  "副作用": { "registry": "個体が追加される" },
  "エラー": { "std::invalid_argument": "同じ ID が登録済み、または個体が不正" }
}
*/
std::vector<best::Participant> register_maze_participants(best::ParticipantRegistry& registry,
                                                          const MazeOptions& options = {});

/*
{
  "責務": { "run_maze_league": "個体を ParticipantRegistry へ登録し、ai_league の計画どおりに headless 対局する" },
  "処理": [
    "個体数と Engine を検証し、Registry へ登録する",
    "create_schedule で先後バランス済みの総当たりを作る",
    "各局を開始局面から run_headless_match で対局し、ログを作る"
  ],
  "引数": {
    "entrants": "個体と Engine（2 件以上）",
    "options": "対局計画の方式と seed",
    "limits": "共通の対局上限",
    "opening": "全局共通の開始局面"
  },
  "戻り値": { "run": "Registry の保存形式と対局ログ" },
  "副作用": { "Engine": "search が呼ばれる" },
  "エラー": { "std::invalid_argument": "個体が 2 件未満・Engine が空・個体が不正" }
}
*/
[[nodiscard]] MazeLeagueRun run_maze_league(const std::vector<MazeLeagueEntrant>& entrants,
                                            const league::SchedulerOptions& options,
                                            const shogi::runtime::MatchLimits& limits, const shogi::Position& opening);

} // namespace kadoka::maze
