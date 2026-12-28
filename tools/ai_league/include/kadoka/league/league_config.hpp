#pragma once

#include "kadoka/league/match_scheduler.hpp"
#include "kadoka/league/rating_store.hpp"
#include "kadoka/runtime/headless_match.hpp"

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>

namespace kadoka::league {

/* {
  "責務": {"LeagueConfig": "公式・データ生成・benchmark を区別せず使う、リーグ共通の対局規則と対戦配分（#548）"},
  "フィールド": {
    "limits": "手数・再試行・管理上の実行時間（空は無制限、0は0のまま）と500手規則",
    "mutual_impasse_enabled": "合意持将棋の有効・無効",
    "mutual_impasse_policy": "合意持将棋の点数方針",
    "time_control": "両者共通の公式持ち時間。空は公式時計なし",
    "schedule_mode": "対戦配分の方式（規則の識別子には含めない）",
    "seed": "対戦配分の乱数の種（規則の識別子には含めない）"
  },
  "補足": ["参加者ごとの値は持たないため、個別のAIは規則を上書きできない"]
} */
struct LeagueConfig {
    MatchLimitPolicy limits{};
    bool mutual_impasse_enabled{true};
    shogi::MutualImpassePolicy mutual_impasse_policy{shogi::MutualImpassePolicy::Jsa24Point};
    std::optional<shogi::runtime::PlayerTimeControl> time_control{};
    ScheduleMode schedule_mode{ScheduleMode::round_robin};
    std::uint64_t seed{0};
};

/* {
  "責務": {"official_league_config": "公式の規定（上限は無制限、500手規則と合意持将棋は有効、持ち時間あり）を返す"},
  "引数": {},
  "戻り値": {"config": "公式の LeagueConfig"},
  "補足": ["持ち時間の5分と秒読み10秒は D-52 からの仮の値（#548）"]
} */
[[nodiscard]] LeagueConfig official_league_config();

/* {
  "責務": {"benchmark_league_config": "従来の安全上限（512手・3回・公式時計なし）を明示した規則を返す"},
  "引数": {},
  "戻り値": {"config": "benchmark の LeagueConfig"}
} */
[[nodiscard]] LeagueConfig benchmark_league_config();

/* {
  "責務": {"parse_league_config": "league_config.v1 の JSON を厳格に読む"},
  "処理": ["1: profile（official か benchmark、省略は official）を基準にする", "2: 書かれた項目だけを上書きする"],
  "引数": {"json": "設定ファイルの本文"},
  "戻り値": {"config": "実効値の入った LeagueConfig"},
  "エラー": {"std::invalid_argument": "JSON の不正、未知のキー、型や範囲の誤り、null"}
} */
[[nodiscard]] LeagueConfig parse_league_config(std::string_view json);

/* {
  "責務": {"load_league_config": "設定ファイルを読んで LeagueConfig にする"},
  "引数": {"path": "設定ファイルのパス"},
  "戻り値": {"config": "実効値の入った LeagueConfig"},
  "エラー": {"std::invalid_argument": "読めない、または内容が不正"}
} */
[[nodiscard]] LeagueConfig load_league_config(const std::string& path);

/* {
  "責務": {"describe_league_config": "規則の実効値を版付きの正規化 JSON にする"},
  "引数": {"config": "記録する規則"},
  "戻り値": {"text": "parse_league_config で読み直せる1行の JSON（対戦配分は含めない）"},
  "エラー": {"std::invalid_argument": "未知の列挙値"}
} */
[[nodiscard]] std::string describe_league_config(const LeagueConfig& config);

/* {
  "責務": {"league_config_hash": "規則の正規化 JSON の FNV-1a 64bit 識別子を返す"},
  "引数": {"config": "識別する規則"},
  "戻り値": {"hash": "fnv1a64:<16桁の16進数>"},
  "エラー": {"std::invalid_argument": "未知の列挙値"}
} */
[[nodiscard]] std::string league_config_hash(const LeagueConfig& config);

/* {
  "責務": {"to_match_limits": "LeagueConfig だけから runtime の対局上限を作る"},
  "引数": {"config": "リーグの規則", "cancel_requested": "管理上の停止要求（空は要求なし）"},
  "戻り値": {"limits": "探索設定が空の MatchLimits"},
  "エラー": {"std::invalid_argument": "実行時間がミリ秒の範囲を超える"}
} */
[[nodiscard]] shogi::runtime::MatchLimits to_match_limits(const LeagueConfig& config,
                                                          std::function<bool()> cancel_requested = {});

/* {
  "責務": {"match_limit_policy_from": "実際に使う MatchLimits を、対局表へ記録する方針に写す"},
  "引数": {"limits": "runner が使う対局上限"},
  "戻り値": {"policy": "MatchLimitPolicy"}
} */
[[nodiscard]] MatchLimitPolicy match_limit_policy_from(const shogi::runtime::MatchLimits& limits);

/* {
  "責務": {"scheduler_options": "LeagueConfig から対局表の生成条件を作る"},
  "引数": {"config": "リーグの規則"},
  "戻り値": {"options": "SchedulerOptions"}
} */
[[nodiscard]] SchedulerOptions scheduler_options(const LeagueConfig& config);

/* {
  "責務": {"LeagueMatchRecord": "1局の結果と、使った規則の版・識別子・実効値をまとめる"},
  "フィールド": {
    "match": "対局表の1件",
    "result": "runtime の対局結果",
    "config_text": "規則の正規化 JSON",
    "config_hash": "規則の識別子"
  }
} */
struct LeagueMatchRecord {
    MatchConfig match;
    shogi::runtime::MatchResult result;
    std::string config_text;
    std::string config_hash;
};

/* {
  "責務": {"run_league_match": "全リーグ共通の runner として、規則を適用して1局を実行する"},
  "引数": {
    "config": "リーグの規則",
    "match": "scheduler_options(config) で作った対局表の1件",
    "black": "先手の Engine",
    "white": "後手の Engine",
    "opening": "開始局面",
    "cancel_requested": "管理上の停止要求（空は要求なし）",
    "black_search": "先手の探索設定（規則ではない）",
    "white_search": "後手の探索設定（規則ではない）"
  },
  "戻り値": {"record": "結果と規則の記録"},
  "エラー": {"std::invalid_argument": "対局表の上限が config と一致しない"}
} */
[[nodiscard]] LeagueMatchRecord
run_league_match(const LeagueConfig& config, const MatchConfig& match, shogi::Engine& black, shogi::Engine& white,
                 const shogi::Position& opening, std::function<bool()> cancel_requested = {},
                 const shogi::SearchLimits& black_search = {}, const shogi::SearchLimits& white_search = {});

/* {
  "責務": {"serialize_league_match_record": "対局ログ兼棋譜の1行（league_game.v1）にする"},
  "引数": {"record": "1局の記録"},
  "戻り値": {"line": "改行なしの JSON。moves・result・reason・plies は export_games.py が読む"}
} */
[[nodiscard]] std::string serialize_league_match_record(const LeagueMatchRecord& record);

/* {
  "責務": {"record_league_result": "rating pool を規則に結び付けて1局を反映する"},
  "処理": ["1: pool の規則を確かめる", "2: 勝敗と引き分けだけを反映する"],
  "引数": {"store": "rating pool", "record": "1局の記録"},
  "戻り値": {"rated": "反映したら true。指し直しと未解決は false"},
  "エラー": {"std::invalid_argument": "pool の規則が違う、または参加者が未登録"}
} */
bool record_league_result(RatingStore& store, const LeagueMatchRecord& record);

} // namespace kadoka::league
