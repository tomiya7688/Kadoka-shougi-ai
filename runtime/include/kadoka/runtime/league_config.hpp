#pragma once

#include "kadoka/runtime/headless_match.hpp"

#include <cstdint>
#include <string>
#include <string_view>

namespace kadoka::shogi::runtime {

/* {
  "責務": {"LeagueProfile": "リーグの用途を区別する"},
  "補足": ["Official は公式リーグ、DataGeneration はデータ生成、Benchmark は計測"]
} */
enum class LeagueProfile : std::uint8_t { Official, DataGeneration, Benchmark };

/* {
  "責務": {"LeagueConfig": "リーグ全体で共通の対局規則と管理上限をまとめる"},
  "フィールド": {
    "profile": "用途",
    "rules": "対局規則と管理上限。探索設定と停止要求は保存対象外"
  },
  "補足": ["個別の AI は rules を変更できない。to_match_limits で全局に同じ値を渡す"]
} */
struct LeagueConfig {
    LeagueProfile profile{LeagueProfile::Benchmark};
    MatchLimits rules{};

    /* {
      "責務": {"to_match_limits": "探索設定と停止要求を加えて対局上限を作る"},
      "処理": ["1: rules を複製する", "2: 探索設定と停止要求だけを差し込む"],
      "引数": {"black_search": "先手の探索設定", "white_search": "後手の探索設定", "cancel": "停止要求（空可）"},
      "戻り値": {"limits": "run_headless_match に渡す上限"},
      "副作用": [],
      "エラー": {},
      "補足": ["規則と管理上限は呼び出し側から上書きできない"]
    } */
    [[nodiscard]] MatchLimits to_match_limits(const SearchLimits& black_search = {},
                                              const SearchLimits& white_search = {},
                                              std::function<bool()> cancel = {}) const;
};

/* {
  "責務": {"make_league_config": "用途ごとの既定設定を作る"},
  "処理": ["1: Official は手数と再試行を無制限、500手規則を有効にする", "2: 他の用途は従来の安全上限（512手・3回）を保つ"],
  "引数": {"profile": "用途"},
  "戻り値": {"config": "既定設定"},
  "副作用": [],
  "エラー": {},
  "補足": ["データ生成と benchmark は、戻り値の rules を有限値か無制限へ明示して変えられる"]
} */
[[nodiscard]] LeagueConfig make_league_config(LeagueProfile profile);

/* {
  "責務": {"serialize_league_config": "設定を版付きの正規化した設定ファイル文にする"},
  "処理": ["1: kadoka.league_config.v1 の全キーを固定順の key=value で書く"],
  "引数": {"config": "保存する設定"},
  "戻り値": {"text": "設定ファイルの本文"},
  "副作用": [],
  "エラー": {"std::invalid_argument": "未知の列挙値の時"},
  "補足": ["探索設定と停止要求は保存しない"]
} */
[[nodiscard]] std::string serialize_league_config(const LeagueConfig& config);

/* {
  "責務": {"parse_league_config": "設定ファイル文を厳密に読み戻す"},
  "処理": ["1: 版と全キーを検査する", "2: 欠落、重複、未知のキー、不正な値を拒否する"],
  "引数": {"text": "設定ファイルの本文。空行と # で始まる行は無視する"},
  "戻り値": {"config": "読み戻した設定"},
  "副作用": [],
  "エラー": {"std::invalid_argument": "形式が不正な時"},
  "補足": ["無制限は unlimited と書く。0 は 0 のまま扱う"]
} */
[[nodiscard]] LeagueConfig parse_league_config(std::string_view text);

/* {
  "責務": {"load_league_config": "設定ファイルを読み込む"},
  "処理": ["1: ファイルを読み parse_league_config へ渡す"],
  "引数": {"path": "設定ファイルのパス"},
  "戻り値": {"config": "読み込んだ設定"},
  "副作用": ["ファイルを読む"],
  "エラー": {"std::runtime_error": "開けない時", "std::invalid_argument": "形式が不正な時"},
  "補足": []
} */
[[nodiscard]] LeagueConfig load_league_config(const std::string& path);

} // namespace kadoka::shogi::runtime
