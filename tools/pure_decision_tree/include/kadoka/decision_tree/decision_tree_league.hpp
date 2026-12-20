#pragma once

#include "kadoka/alpha_beta/alpha_beta_search.hpp"
#include "kadoka/best/participant_registry.hpp"
#include "kadoka/engine.hpp"
#include "kadoka/league/match_scheduler.hpp"
#include "kadoka/runtime/headless_match.hpp"

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace kadoka::shogi::decision_tree {

/*
{
  "責務": { "AlphaBetaReferenceEngine": "同予算の対照となる αβ 探索（反復深化・駒得評価）を Engine として動かす" },
  "フィールド": { "node_limit_": "1 手あたりのノード上限", "evaluator_": "駒得の評価関数" },
  "補足": ["決定木と同じ予算で比べる対照。木の個体とは別の Registry 個体として登録する"]
}
*/
class AlphaBetaReferenceEngine final : public Engine {
  public:
    using Engine::search;

    explicit AlphaBetaReferenceEngine(std::int64_t node_limit);

    /*
    {
      "責務": { "name": "対照の表示名を返す" },
      "戻り値": { "name": "alpha_beta_baseline" },
      "副作用": { "なし": "状態を変えない" }
    }
    */
    [[nodiscard]] std::string name() const override;

    /*
    {
      "責務": { "search": "αβ探索で最善手を選ぶ（制限のノード数・時間を上限とする）" },
      "引数": { "position": "局面", "limits": "探索の制限" },
      "戻り値": { "result": "最善手・評価値・ノード数・深さ" },
      "副作用": { "なし": "探索は局面の複製で行う" },
      "エラー": { "なし": "合法手が無い局面は合法 fallback を返さない（呼び出し側は終局を先に判定する）" }
    }
    */
    [[nodiscard]] SearchResult search(const Position& position, const SearchLimits& limits) override;

  private:
    std::int64_t node_limit_;
    kadoka::alpha_beta::MaterialEvaluator evaluator_{};
};

/*
{
  "責務": { "make_alpha_beta_reference_participant": "同予算の αβ 対照を ParticipantRegistry の個体として作る" },
  "処理": [
    "family と model_id に alpha_beta_reference を入れ、種別 classical・層 raw にする",
    "ノード上限と評価名を search_config_hash に入れ、個体 ID を生成する"
  ],
  "引数": { "node_limit": "1 手あたりのノード上限" },
  "戻り値": { "participant": "設定 hash と ID を設定した個体" },
  "エラー": { "std::invalid_argument": "ノード上限が 0 の時" }
}
*/
[[nodiscard]] best::Participant make_alpha_beta_reference_participant(std::int64_t node_limit);

/*
{
  "責務": { "LeagueEntrant": "対局ハーネスへ渡す個体と、その Engine の組を保持する" },
  "フィールド": {
    "participant": "Registry へ登録する個体（family は pure_decision_tree）",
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
  "責務": { "run_decision_tree_league": "決定木の個体を ParticipantRegistry へ登録し、ai_league の計画どおりに headless 対局する" },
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
  "エラー": { "std::invalid_argument": "個体が 2 件未満・Engine が空" }
}
*/
[[nodiscard]] LeagueRun run_decision_tree_league(const std::vector<LeagueEntrant>& entrants,
                                                 const league::SchedulerOptions& options,
                                                 const runtime::MatchLimits& limits, const Position& opening);

} // namespace kadoka::shogi::decision_tree
