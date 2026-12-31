#pragma once

// たつまき（Issue #337）の Registry 登録と ai_league 対局ハーネス。
// 親和度つきの個体と、同じ探索の generic 基準（親和度なし）を同じ計画で対局させる。

#include "kadoka/best/participant_registry.hpp"
#include "kadoka/engine.hpp"
#include "kadoka/league/match_scheduler.hpp"
#include "kadoka/runtime/headless_match.hpp"
#include "kadoka/tatsumaki/tatsumaki_engine.hpp"

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace kadoka::shogi::tatsumaki {

// Registry 上の識別子。Issue #337 の正式名「たつまき」の ID として固定する。
inline constexpr std::string_view kTatsumakiRegistryId = "tatsumaki";

// generic 基準の Registry 識別子（同じ探索で親和度を使わない対照）。
inline constexpr std::string_view kTatsumakiGenericBaseRegistryId = "tatsumaki_generic_base";

/*
{
  "責務": { "make_tatsumaki_participant": "設定から ParticipantRegistry に登録する競技個体を作る" },
  "処理": [
    "territory_enabled が true なら family を tatsumaki、false なら tatsumaki_generic_base にする",
    "探索の予算・加点・下限・区切りと anchor を search_config_hash に入れる",
    "個体 ID を生成する"
  ],
  "引数": { "config": "個体の設定" },
  "戻り値": { "participant": "config hash と ID を設定した個体" },
  "補足": ["config が変わると search_config_hash と ID が変わる"]
}
*/
[[nodiscard]] best::Participant make_tatsumaki_participant(const TatsumakiConfig& config = {});

/*
{
  "責務": { "register_tatsumaki_participant": "個体を作って共通 ParticipantRegistry へ登録する" },
  "引数": { "registry": "登録先の共通 Registry", "config": "個体の設定" },
  "戻り値": { "participant": "登録した個体" },
  "副作用": { "registry": "個体が追加される" },
  "エラー": { "std::invalid_argument": "同じ ID が登録済み、または個体が不正" }
}
*/
best::Participant register_tatsumaki_participant(best::ParticipantRegistry& registry,
                                                 const TatsumakiConfig& config = {});

// Pure/Reference の 3 版の Registry 識別子（Issue #337 の名前）。
inline constexpr std::string_view kPureKamaitachiBookId = "pure_kamaitachi_book_v1";
inline constexpr std::string_view kPureKamaitachiTerritoryId = "pure_kamaitachi_territory_v1";
inline constexpr std::string_view kPureKamaitachiSpecializationId = "pure_opening_specialization_kamaitachi_v1";

/*
{
  "責務": { "make_pure_participant": "Pure/Reference の版の競技個体を作る" },
  "処理": [
    "family と model_id を版の名前にする",
    "探索の設定と定跡の内容を search_config_hash に入れる"
  ],
  "引数": {
    "name": "3 版の識別子のいずれか",
    "config": "探索の設定。book 版は territory_enabled=false、他の 2 版は true であること",
    "book_text": "定跡の TSV の内容。territory 版は空であること（定跡が空の間の定跡版は空でよい）"
  },
  "戻り値": { "participant": "登録できる個体" },
  "エラー": { "std::invalid_argument": "版の名前・領域の有無・定跡の指定が版の定義と合わない" }
}
*/
[[nodiscard]] best::Participant make_pure_participant(std::string_view name, const TatsumakiConfig& config,
                                                      std::string_view book_text = {});

/*
{
  "責務": { "LeagueEntrant": "対局ハーネスへ渡す個体と、その Engine の組" },
  "フィールド": { "participant": "Registry へ登録する個体", "engine": "対局に使う Engine（寿命は呼び出し側が保証する）" }
}
*/
struct LeagueEntrant {
    best::Participant participant{};
    Engine* engine{nullptr};
};

/*
{
  "責務": { "LeagueGameLog": "1 局の記録を保持する" },
  "フィールド": {
    "match_id": "対局 ID",
    "black_id": "先手の個体 ID",
    "white_id": "後手の個体 ID",
    "seed": "対局の seed",
    "result": "結果名（black_win・white_win・draw など）",
    "plies": "指した手数",
    "black_illegal": "先手の不正出力の回数",
    "white_illegal": "後手の不正出力の回数",
    "history": "開始局面から終局までの局面列（#323 の詳細指標の入力）"
  }
}
*/
struct LeagueGameLog {
    std::string match_id;
    std::string black_id;
    std::string white_id;
    std::uint64_t seed{0};
    std::string result;
    std::size_t plies{0};
    std::uint32_t black_illegal{0};
    std::uint32_t white_illegal{0};
    std::vector<Position> history{};
};

/*
{
  "責務": { "LeagueRun": "対局ハーネスの結果を保持する" },
  "フィールド": { "registry_text": "ParticipantRegistry の保存形式", "games": "対局ログ" }
}
*/
struct LeagueRun {
    std::string registry_text;
    std::vector<LeagueGameLog> games;
};

/*
{
  "責務": { "run_tatsumaki_league": "個体を ParticipantRegistry へ登録し、ai_league の計画どおりに headless 対局する" },
  "処理": [
    "個体数（2 件以上）と Engine の存在を検証し、Registry へ登録する",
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
[[nodiscard]] LeagueRun run_tatsumaki_league(const std::vector<LeagueEntrant>& entrants,
                                             const league::SchedulerOptions& options,
                                             const runtime::MatchLimits& limits, const Position& opening);

} // namespace kadoka::shogi::tatsumaki
