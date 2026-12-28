#pragma once

// {
//   責務: [夜のおばけ なな を ai_league の計画で対局させ、周期と位相の metadata つきの棋譜と特殊行動データを作る（Issue #467）],
//   依存: [kadoka_shogi_obake_nana_registration] [kadoka_shogi_runtime] [kadoka_shogi_league_scheduler],
//   補足: [runtime の対局経路は局面だけを渡すため、連続する局面から履歴を組み立てる。共通の runtime は変更しない（#467）]
// }
#include "kadoka/engine.hpp"
#include "kadoka/league/match_scheduler.hpp"
#include "kadoka/obake_nana/obake_nana_registration.hpp"
#include "kadoka/runtime/headless_match.hpp"

#include <map>
#include <optional>
#include <string>
#include <vector>

namespace kadoka::shogi::obake_nana {

/*
{
  "責務": { "ObakeNanaHistoryEngine": "局面だけを渡す対局経路で、対局履歴を組み立てて ObakeNanaEngine を使う" },
  "処理": [
    "受け取った局面を、直前の履歴末尾から相手の 1 手、または自分の直前の手と相手の 1 手で結ぶ",
    "同じ局面の再要求では履歴を変えない",
    "結べない局面は新しい対局とみなし、その局面から追跡し直す"
  ],
  "フィールド": {
    "engine_": "履歴つき探索を行う Engine",
    "history_": "組み立てた時系列の履歴",
    "last_move_": "直前に返した手。まだ返していなければ空"
  },
  "補足": ["1 個体を同時に複数の対局へ使わない。対局の前に reset を呼ぶ"]
}
*/
class ObakeNanaHistoryEngine final : public Engine {
  public:
    /*
    {
      "責務": { "ObakeNanaHistoryEngine": "設定を受けて作る" },
      "引数": { "config": "昼夜と乱数の設定" },
      "エラー": { "std::invalid_argument": "config.period が 0" }
    }
    */
    explicit ObakeNanaHistoryEngine(const ObakeNanaConfig& config = {});

    /*
    {
      "責務": { "name": "個体名を返す" },
      "戻り値": { "name": "obake_nana" }
    }
    */
    [[nodiscard]] std::string name() const override;

    using Engine::search;

    /*
    {
      "責務": { "search": "局面を履歴へつなぎ、履歴つきで 1 手選ぶ" },
      "引数": { "position": "自分の手番の局面", "limits": "探索の上限（使わない）" },
      "戻り値": { "result": "選んだ手と trace を含む探索結果" },
      "副作用": { "履歴": "受け取った局面と選んだ手を記録する" }
    }
    */
    [[nodiscard]] SearchResult search(const Position& position, const SearchLimits& limits) override;

    /*
    {
      "責務": { "reset": "開始局面を起点にして、次の対局を始める" },
      "引数": { "opening": "次の対局の開始局面。ここにある駒の升が住処になる" },
      "副作用": { "履歴": "前の対局の履歴と直前の手を捨てる" }
    }
    */
    void reset(const Position& opening);

    /*
    {
      "責務": { "last_decision": "直前の選択結果を返す" },
      "戻り値": { "decision": "直前の選択結果" }
    }
    */
    [[nodiscard]] const ObakeNanaDecision& last_decision() const noexcept;

  private:
    /*
    {
      "責務": { "extend_history": "受け取った局面までの着手を履歴へ足す" },
      "引数": { "position": "今回の局面" },
      "副作用": { "history_": "結べれば追記し、結べなければ position だけにする" }
    }
    */
    void extend_history(const Position& position);

    ObakeNanaEngine engine_;
    std::vector<Position> history_{};
    std::optional<Move> last_move_{};
};

/*
{
  "責務": { "ObakeNanaOpponent": "対戦相手の個体と Engine の組" },
  "フィールド": { "participant": "Registry へ登録する個体", "engine": "対局に使う Engine（寿命は呼び出し側が保証する）" }
}
*/
struct ObakeNanaOpponent {
    best::Participant participant{};
    Engine* engine{nullptr};
};

/*
{
  "責務": { "ObakeNanaLeagueGame": "なな が参加した 1 局の棋譜と特殊行動データを保持する" },
  "フィールド": {
    "match_id": "対局 ID",
    "black_id": "先手の個体 ID",
    "white_id": "後手の個体 ID",
    "seed": "対局計画の seed",
    "metadata": "period と initial_phase",
    "record": "開始局面・着手列・なな の色・結果・非合法出力数",
    "behavior": "行動ログと固有評価の件数",
    "special_data": "format_game_report の文字列"
  }
}
*/
struct ObakeNanaLeagueGame {
    std::string match_id{};
    std::string black_id{};
    std::string white_id{};
    std::uint64_t seed{0};
    std::map<std::string, std::string> metadata{};
    ObakeNanaGame record{};
    ObakeNanaGameReport behavior{};
    std::string special_data{};
};

/*
{
  "責務": { "ObakeNanaLeagueRun": "リーグの結果を保持する" },
  "フィールド": {
    "registry_text": "ParticipantRegistry の保存形式",
    "games": "なな が参加した対局",
    "totals": "全局の件数の合計"
  }
}
*/
struct ObakeNanaLeagueRun {
    std::string registry_text{};
    std::vector<ObakeNanaLeagueGame> games{};
    ObakeNanaMetrics totals{};
};

/*
{
  "責務": { "run_obake_nana_league": "なな と相手を Registry へ登録し、ai_league の計画のうち なな が参加する対局を行う" },
  "処理": [
    "相手を検証して、なな と相手を登録する",
    "create_schedule の対局から、なな が参加する対局だけを選ぶ",
    "各局の前に履歴を reset し、run_headless_match で対局する",
    "棋譜を analyze_game で解析し、metadata と特殊行動データを付ける"
  ],
  "引数": {
    "config": "なな の設定",
    "opponents": "相手（1 件以上）",
    "options": "対局計画の方式と seed",
    "limits": "共通の対局上限",
    "opening": "全局共通の開始局面"
  },
  "戻り値": { "run": "Registry の保存形式・対局ごとの記録・合計" },
  "副作用": { "Engine": "相手の search が呼ばれる" },
  "エラー": { "std::invalid_argument": "相手が無い・Engine が空・個体が不正または重複・config.period が 0" }
}
*/
[[nodiscard]] ObakeNanaLeagueRun run_obake_nana_league(const ObakeNanaConfig& config,
                                                       const std::vector<ObakeNanaOpponent>& opponents,
                                                       const league::SchedulerOptions& options,
                                                       const runtime::MatchLimits& limits, const Position& opening);

} // namespace kadoka::shogi::obake_nana
