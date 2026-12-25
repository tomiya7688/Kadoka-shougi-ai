#pragma once

#include "kadoka/best/participant_registry.hpp"
#include "kadoka/engine.hpp"
#include "kadoka/league/match_scheduler.hpp"
#include "kadoka/runtime/headless_match.hpp"
#include "kadoka/successor/sf_gpi_engine.hpp"

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace kadoka::shogi::successor {

// Registry 上の識別子。Issue #552 の Registry ID として固定する。
inline constexpr std::string_view kSuccessorFeatureGpiRegistryId = "pure_successor_features_gpi";

/*
{
  "責務": { "make_gpi_participant": "設定から ParticipantRegistry に登録する競技個体を作る" },
  "処理": [
    "family と model_id に Registry ID を入れ、種別 classical・層 raw にする",
    "policy の M_i と報酬の重み w を search_config_hash に入れる（値が変われば ID が変わる）",
    "orchestrator と時間設定の hash を作り、個体 ID を生成する"
  ],
  "引数": { "config": "policy の集合と報酬の重み" },
  "戻り値": { "participant": "config hash と ID を設定した個体" },
  "補足": ["既定値は暫定 preset（#552）。学習の recipe と provenance は未実装のため、ここでは扱わない"]
}
*/
[[nodiscard]] best::Participant make_gpi_participant(const SuccessorFeatureGpiConfig& config = {});

/*
{
  "責務": { "register_gpi_participant": "個体を作って共通 ParticipantRegistry へ登録する" },
  "引数": { "registry": "登録先の共通 Registry", "config": "個体の設定" },
  "戻り値": { "participant": "登録した個体" },
  "副作用": { "registry": "個体が追加される" },
  "エラー": { "std::invalid_argument": "同じ ID が登録済み、または個体が不正" }
}
*/
best::Participant register_gpi_participant(best::ParticipantRegistry& registry,
                                           const SuccessorFeatureGpiConfig& config = {});

/*
{
  "責務": { "GpiLeagueEntrant": "対局ハーネスへ渡す個体と、その Engine の組" },
  "フィールド": {
    "participant": "Registry へ登録する個体",
    "engine": "対局に使う Engine（寿命は呼び出し側が保証する）"
  }
}
*/
struct GpiLeagueEntrant {
    best::Participant participant{};
    Engine* engine{nullptr};
};

/*
{
  "責務": { "GpiLeagueGameLog": "1 局の記録を保持する" },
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
struct GpiLeagueGameLog {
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
  "責務": { "GpiLeagueRun": "対局ハーネスの結果を保持する" },
  "フィールド": { "registry_text": "ParticipantRegistry の保存形式", "games": "対局ログ" }
}
*/
struct GpiLeagueRun {
    std::string registry_text;
    std::vector<GpiLeagueGameLog> games;
};

/*
{
  "責務": { "run_gpi_league": "個体を ParticipantRegistry へ登録し、ai_league の計画どおりに headless 対局する" },
  "処理": [
    "個体数と Engine を検証し、Registry へ登録する",
    "create_schedule で先後バランス済みの総当たりを作る（先後交換の対局を含む）",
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
[[nodiscard]] GpiLeagueRun run_gpi_league(const std::vector<GpiLeagueEntrant>& entrants,
                                          const league::SchedulerOptions& options, const runtime::MatchLimits& limits,
                                          const Position& opening);

/*
{
  "責務": { "GpiProvenance": "GPI 個体の由来を保持する。設定の hash と、学習 recipe の hash の接続点" },
  "フィールド": {
    "source": "由来の種別。学習 recipe が無ければ preset（暫定 preset、#552）、あれば trained",
    "gpi_config_hash": "個体の search_config_hash（policy の M_i と w の hash）",
    "recipe_config_hash": "学習 recipe の config_hash。preset では空"
  },
  "補足": ["学習の目的関数・データ・recipe の形式は #552 の本文に無いため、ここでは hash の接続だけを定める"]
}
*/
struct GpiProvenance {
    std::string source;
    std::string gpi_config_hash;
    std::string recipe_config_hash;
};

/*
{
  "責務": { "make_gpi_provenance": "設定と学習 recipe の hash から、個体の由来を作る" },
  "処理": [
    "gpi_config_hash に、make_gpi_participant の search_config_hash を入れる",
    "recipe_config_hash が空なら source を preset にし、空でなければ trained にして入れる"
  ],
  "引数": {
    "config": "policy の集合と報酬の重み",
    "recipe_config_hash": "学習 recipe の config_hash。省略時は暫定 preset（#552）"
  },
  "戻り値": { "provenance": "個体の由来" },
  "補足": ["同じ設定なら gpi_config_hash は同じ。w または M_i が変われば変わる"]
}
*/
[[nodiscard]] GpiProvenance make_gpi_provenance(const SuccessorFeatureGpiConfig& config = {},
                                                std::string_view recipe_config_hash = {});

} // namespace kadoka::shogi::successor
