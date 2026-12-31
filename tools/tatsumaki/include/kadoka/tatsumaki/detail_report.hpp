#pragma once

// たつまき（Issue #337）の対局結果から、#323 の詳細画面が使う指標を集計する。
// 専門領域の成績と領域外の成績は混ぜずに別々に数える。GUI への接続は #323 の実装が行う。

#include "kadoka/tatsumaki/tatsumaki_league.hpp"
#include "kadoka/tatsumaki/territory.hpp"

#include <cstddef>
#include <map>
#include <string>
#include <vector>

namespace kadoka::shogi::tatsumaki {

/*
{
  "責務": { "Tally": "1 つの層の対局数と勝敗を保持する" },
  "フィールド": { "games": "対局数", "wins": "勝ち", "losses": "負け（残りは引分・未決着）" }
}
*/
struct Tally {
    std::size_t games{0};
    std::size_t wins{0};
    std::size_t losses{0};
};

/*
{
  "責務": { "DetailReport": "たつまき詳細の指標を保持する" },
  "フィールド": {
    "total": "全対局",
    "retained": "領域に入り、一度も外れなかった対局",
    "exited": "領域に入った後に外れた対局（強制離脱）",
    "never_entered": "領域に一度も入らなかった対局（領域外の対照）",
    "recovery_attempts": "外れた対局の数",
    "recovery_successes": "外れた後に CORE か BRANCH へ戻った対局の数",
    "descendant": "DESCENDANT の局面があった対局",
    "deviation_plies": "最初の逸脱の手数（添字）→ 対局数",
    "unique_positions": "Territory State の固定名 → 重複を除いた局面数（枝の coverage）",
    "timelines": "対局ごとの Territory State の固定名の列（対局ログの順）"
  }
}
*/
struct DetailReport {
    Tally total{};
    Tally retained{};
    Tally exited{};
    Tally never_entered{};
    std::size_t recovery_attempts{0};
    std::size_t recovery_successes{0};
    Tally descendant{};
    std::map<std::size_t, std::size_t> deviation_plies{};
    std::map<std::string, std::size_t> unique_positions{};
    std::vector<std::vector<std::string>> timelines{};
};

/*
{
  "責務": { "summarize_games": "対局ログから 1 個体の詳細指標を集計する" },
  "処理": [
    "participant_id が先手か後手の対局だけを、その手番の側で判定する",
    "履歴の各局面を classify_territory で判定し、層・逸脱・復帰・子孫・局面数を数える"
  ],
  "引数": { "games": "対局ログ", "participant_id": "集計する個体の ID", "model": "anchor の集合", "thresholds": "区切り" },
  "戻り値": { "report": "詳細指標" },
  "エラー": { "std::invalid_argument": "対象の対局の履歴が空、または区切り・anchor が不正" }
}
*/
[[nodiscard]] DetailReport summarize_games(const std::vector<LeagueGameLog>& games, const std::string& participant_id,
                                           const AffinityModel& model, const TerritoryThresholds& thresholds);

/*
{
  "責務": { "to_json": "詳細指標を #323 へ渡す JSON 文字列にする" },
  "引数": { "report": "詳細指標" },
  "戻り値": { "json": "1 行の JSON。採用率は total に対する（retained + exited）の割合（0 局なら 0）" }
}
*/
[[nodiscard]] std::string to_json(const DetailReport& report);

} // namespace kadoka::shogi::tatsumaki
