#pragma once

// 技能判定つき探索器の League Registry 登録と対局ハーネス（Issue #335）。
// 要約: pure_skill_check_reasoner_v1 などの参照個体を共通 ParticipantRegistry へ登録し、
// ai_league の対局計画どおりに headless 対局を回す。技能成長と #323 向けの出力は skill_check_analysis.hpp が担当する。

#include "kadoka/best/participant_registry.hpp"
#include "kadoka/engine.hpp"
#include "kadoka/league/match_scheduler.hpp"
#include "kadoka/runtime/headless_match.hpp"
#include "kadoka/skill_check/skill_check_engine.hpp"

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace kadoka::shogi::skill_check {

/*
{
  "責務": { "make_skill_check_participant": "参照個体の名前と設定から ParticipantRegistry に登録する競技個体を作る" },
  "処理": [
    "参照個体の名前を family と model_id に入れ、種別 classical・層 raw にする",
    "seed・node_budget・critical_bonus_nodes・ゲートの有無・技能表・判定規則を search_config_hash に入れる",
    "orchestrator と時間設定の hash を作り、個体 ID を生成する"
  ],
  "引数": { "reference": "参照個体の名前（pure_skill_check_reasoner_v1 など）", "config": "探索器の設定" },
  "戻り値": { "participant": "config hash と ID を設定した個体" },
  "エラー": { "std::invalid_argument": "未知の参照個体名の場合（make_reasoner_config が拒否する）" },
  "補足": ["技能表の既定値（50、暫定値 #335）と判定規則は hash に入る。学習で技能表が変われば ID も変わる（成長は run_skill_growth が行う。#335）"]
}
*/
[[nodiscard]] best::Participant make_skill_check_participant(std::string_view reference,
                                                             const SkillCheckReasonerConfig& config);

/*
{
  "責務": { "register_skill_check_participant": "個体を作って共通 ParticipantRegistry へ登録する" },
  "引数": { "registry": "登録先の共通 Registry", "reference": "参照個体の名前", "config": "探索器の設定" },
  "戻り値": { "participant": "登録した個体" },
  "副作用": { "registry": "個体が追加される" },
  "エラー": { "std::invalid_argument": "同じ ID が登録済み、または参照個体名が未知" }
}
*/
best::Participant register_skill_check_participant(best::ParticipantRegistry& registry, std::string_view reference,
                                                   const SkillCheckReasonerConfig& config);

/*
{
  "責務": { "SkillCheckLeagueEntrant": "対局ハーネスへ渡す個体と、その Engine の組" },
  "フィールド": {
    "participant": "Registry へ登録する個体",
    "engine": "対局に使う Engine（寿命は呼び出し側が保証する）"
  }
}
*/
struct SkillCheckLeagueEntrant {
    best::Participant participant{};
    Engine* engine{nullptr};
};

/*
{
  "責務": { "SkillCheckLeagueGameLog": "1 局の記録を保持する" },
  "フィールド": {
    "match_id": "対局 ID",
    "black_id": "先手の個体 ID",
    "white_id": "後手の個体 ID",
    "seed": "対局の seed",
    "result": "結果名（black_win・white_win・draw など）",
    "plies": "指した手数",
    "black_illegal": "先手の不正出力の回数",
    "white_illegal": "後手の不正出力の回数"
  },
  "補足": ["思考経路と判定の詳細表示は #323 の担当（画面は未接続）。ここでは結果と手数だけを残す"]
}
*/
struct SkillCheckLeagueGameLog {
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
  "責務": { "SkillCheckLeagueRun": "対局ハーネスの結果を保持する" },
  "フィールド": { "registry_text": "ParticipantRegistry の保存形式", "games": "対局ログ" }
}
*/
struct SkillCheckLeagueRun {
    std::string registry_text;
    std::vector<SkillCheckLeagueGameLog> games;
};

/*
{
  "責務": { "run_skill_check_league": "個体を ParticipantRegistry へ登録し、ai_league の計画どおりに headless 対局する" },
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
  "副作用": { "Engine": "search が呼ばれ、判定の出目が進む" },
  "エラー": { "std::invalid_argument": "個体が 2 件未満・Engine が空・個体が不正" },
  "補足": ["同じ seed・同じ計画なら同じ結果になる（決定性は探索器の seed に依存）"]
}
*/
[[nodiscard]] SkillCheckLeagueRun run_skill_check_league(const std::vector<SkillCheckLeagueEntrant>& entrants,
                                                         const league::SchedulerOptions& options,
                                                         const runtime::MatchLimits& limits, const Position& opening);

} // namespace kadoka::shogi::skill_check
