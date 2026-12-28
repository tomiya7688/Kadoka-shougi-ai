#pragma once

#include "kadoka/runtime/headless_match.hpp"

#include <chrono>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>

namespace kadoka::league {

// {
//   "責務": {"LeagueProfile": "単一の League 機能を使う目的の区分"},
//   "補足": ["区分で処理は分岐しない。違いは設定値だけで表す"]
// }
enum class LeagueProfile : std::uint8_t { Official, DataGeneration, Benchmark };

// {
//   "責務": {"LeagueConfig": "リーグの対局規則を1か所にまとめる"},
//   "フィールド": {
//     "profile": "運用目的の区分",
//     "max_engine_attempts_per_turn": "再試行上限。std::nullopt は無制限",
//     "max_plies": "管理上の手数上限。std::nullopt は無制限",
//     "max_match_duration": "管理上の実行時間の上限。std::nullopt は無制限",
//     "automatic_impasse_rule": "JSA 500手規則",
//     "mutual_impasse_enabled": "合意持将棋の受け付け",
//     "mutual_impasse_policy": "合意持将棋の点数方針",
//     "time_control": "先後共通の公式持ち時間。std::nullopt は公式時計なし"
//   },
//   "補足": [
//     "既定値は公式リーグ（上限は無制限、500手規則は有効）",
//     "公式持ち時間の値は未決定のため仮の値を置かず未設定とする（#548）"
//   ]
// }
struct LeagueConfig {
    LeagueProfile profile{LeagueProfile::Official};
    std::optional<std::uint32_t> max_engine_attempts_per_turn{};
    std::optional<std::uint32_t> max_plies{};
    std::optional<std::chrono::milliseconds> max_match_duration{};
    shogi::runtime::AutomaticImpasseRule automatic_impasse_rule{shogi::runtime::AutomaticImpasseRule::Jsa500Moves};
    bool mutual_impasse_enabled{true};
    shogi::MutualImpassePolicy mutual_impasse_policy{shogi::MutualImpassePolicy::Jsa24Point};
    std::optional<shogi::runtime::PlayerTimeControl> time_control{};
};

// {
//   "責務": {"make_match_limits": "リーグ設定だけから runtime の対局上限を作る"},
//   "処理": ["1: 規則の項目を写す", "2: 持ち時間は先後に同じ値を写す", "3: 探索予算と停止要求は設定しない"],
//   "引数": {"config": "リーグ設定"},
//   "戻り値": {"limits": "対局上限"},
//   "副作用": [],
//   "エラー": {},
//   "補足": ["個別の AI の設定を受け取らないため、AI は規則を上書きできない"]
// }
[[nodiscard]] shogi::runtime::MatchLimits make_match_limits(const LeagueConfig& config);

// {
//   "責務": {"serialize_league_config": "リーグ設定を設定ファイルの本文にする"},
//   "処理": ["1: schema 行と全項目を固定の順で書く"],
//   "引数": {"config": "リーグ設定"},
//   "戻り値": {"text": "kadoka.league_config.v1 の本文"},
//   "副作用": [],
//   "エラー": {"std::invalid_argument": "未知の列挙値の時"}
// }
[[nodiscard]] std::string serialize_league_config(const LeagueConfig& config);

// {
//   "責務": {"parse_league_config": "設定ファイルの本文をリーグ設定にする"},
//   "処理": ["1: schema 行を確かめる", "2: 各行を key=value として読む", "3: 欠落・重複・未知の項目を拒否する"],
//   "引数": {"text": "設定ファイルの本文"},
//   "戻り値": {"config": "リーグ設定"},
//   "副作用": [],
//   "エラー": {"std::invalid_argument": "形式か値が不正な時"},
//   "補足": ["無制限は unlimited と書く。0 は 0 のまま扱う"]
// }
[[nodiscard]] LeagueConfig parse_league_config(std::string_view text);

} // namespace kadoka::league
