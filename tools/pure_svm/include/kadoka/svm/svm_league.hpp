#pragma once

#include "kadoka/best/participant_registry.hpp"
#include "kadoka/engine.hpp"
#include "kadoka/league/match_scheduler.hpp"
#include "kadoka/runtime/headless_match.hpp"
#include "kadoka/svm/svm_engine.hpp"
#include "kadoka/svm/svm_model.hpp"

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace kadoka::shogi::svm {

// Registry 上の識別子。Issue #479 の Registry ID として固定する。
inline constexpr std::string_view kSvmRegistryId = "pure_svm";

/*
{
  "責務": { "make_svm_participant": "学習済みモデルと Engine 設定から ParticipantRegistry に登録する競技個体を作る" },
  "処理": [
    "family と model_id に Registry ID を入れ、種別 classical・層 raw にする",
    "カーネル・次元・bias・重み・support vector・双対係数・gamma を連結して model_digest を作る",
    "特徴 schema 名、評価値の写し方、model_digest を search_config_hash に入れ、個体 ID を生成する"
  ],
  "引数": {
    "model": "固定する学習済みモデル",
    "config": "評価値の写し方"
  },
  "戻り値": { "participant": "config hash と ID を設定した個体" },
  "補足": ["モデルの係数が 1 つでも変わると search_config_hash と ID が変わる。浮動小数は hexfloat で写す"]
}
*/
[[nodiscard]] best::Participant make_svm_participant(const SvmModel& model, const SvmEngineConfig& config = {});

/*
{
  "責務": { "register_svm_participant": "個体を作って共通 ParticipantRegistry へ登録する" },
  "引数": {
    "registry": "登録先の共通 Registry",
    "model": "固定する学習済みモデル",
    "config": "評価値の写し方"
  },
  "戻り値": { "participant": "登録した個体" },
  "副作用": { "registry": "個体が追加される" },
  "エラー": { "std::invalid_argument": "同じ ID が登録済み、または個体が不正" }
}
*/
best::Participant register_svm_participant(best::ParticipantRegistry& registry, const SvmModel& model,
                                           const SvmEngineConfig& config = {});

/*
{
  "責務": { "LeagueEntrant": "対局ハーネスへ渡す個体と、その Engine の組" },
  "フィールド": {
    "participant": "Registry へ登録する個体",
    "engine": "対局に使う Engine（寿命は呼び出し側が保証する）"
  }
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
    "white_illegal": "後手の不正出力の回数"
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
  "責務": { "ParticipantSummary": "対局ログから 1 個体の勝敗・勝率・合法手違反数を集計した結果を保持する" },
  "フィールド": {
    "participant_id": "集計した個体の Registry ID",
    "games": "その個体が出場した対局数（未決着・再生要求を含む）",
    "wins": "勝ちの対局数",
    "losses": "負けの対局数",
    "draws": "引き分けの対局数",
    "undecided": "未決着・再生要求の対局数",
    "win_rate": "勝率。(勝ち + 0.5 × 引き分け) ÷ 対局数。対局数が 0 のときは 0",
    "illegal_moves": "その個体が出した不正手の合計回数"
  },
  "補足": ["勝率は未決着を負けとして扱わず、対局数の分母にだけ含める（#479 の記録項目）"]
}
*/
struct ParticipantSummary {
    std::string participant_id;
    std::size_t games{0};
    std::size_t wins{0};
    std::size_t losses{0};
    std::size_t draws{0};
    std::size_t undecided{0};
    double win_rate{0.0};
    std::uint64_t illegal_moves{0};
};

/*
{
  "責務": { "summarize_participant": "対局ログから指定した個体の勝敗・勝率・不正手の回数を集計する" },
  "処理": [
    "対局の先後と ID から、指定の個体が先手か後手かを決める。出場しない対局は数えない",
    "結果が勝ち負けなら、その個体の側に対して勝ちか負けかを数える。引き分けは draws に数える",
    "未決着・再生要求は undecided に数える。先後が同じ個体の自己対局は勝敗を決めず undecided に数える",
    "勝率 = (勝ち + 0.5 × 引き分け) ÷ 対局数。不正手は個体の側の回数を合計する"
  ],
  "引数": {
    "games": "league 対局ログ",
    "participant_id": "集計する個体の Registry ID"
  },
  "戻り値": { "summary": "集計結果" },
  "副作用": { "状態": "なし" },
  "エラー": { "std::invalid_argument": "participant_id が空のとき" }
}
*/
[[nodiscard]] ParticipantSummary summarize_participant(const std::vector<LeagueGameLog>& games,
                                                       const std::string& participant_id);

/*
{
  "責務": { "run_svm_league": "個体を ParticipantRegistry へ登録し、ai_league の計画どおりに headless 対局する" },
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
[[nodiscard]] LeagueRun run_svm_league(const std::vector<LeagueEntrant>& entrants,
                                       const league::SchedulerOptions& options, const runtime::MatchLimits& limits,
                                       const Position& opening);

} // namespace kadoka::shogi::svm
