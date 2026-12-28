#pragma once

// {
//   責務: [夜のおばけ なな を ai_league の対局へ繋ぐ接続口。履歴を渡さない runtime の対局経路でも昼夜と駒追跡が働くよう、対局内の局面履歴を組み立てる Engine と、対局ハーネスを提供する（Issue #467）],
//   依存: [kadoka_shogi_obake_nana, kadoka_shogi_runtime, kadoka_shogi_best_manifest, kadoka_shogi_league_scheduler],
//   補足: [run_headless_match は Engine::search(position, limits) だけを呼ぶ。全AI共通の runtime を変えず、本AI側で履歴を復元する（#467）]
// }
#include "kadoka/best/participant_registry.hpp"
#include "kadoka/engine.hpp"
#include "kadoka/league/match_scheduler.hpp"
#include "kadoka/obake_nana/obake_nana.hpp"
#include "kadoka/runtime/headless_match.hpp"

#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace kadoka::shogi::obake_nana {

/*
{
  "責務": { "ObakeNanaMatchEngine": "局面だけを受け取る対局経路で、対局履歴と行動ログを保持して ObakeNanaEngine を使う" },
  "処理": [
    "前回の局面へ自分の手を適用した局面と、今回の局面が相手の 1 手で繋がれば履歴へ追加する",
    "繋がらない局面は新しい対局とみなし、履歴と行動ログを捨てる"
  ],
  "フィールド": {
    "config_": "昼夜と乱数の設定",
    "engine_": "手を選ぶ本体",
    "history_": "復元した対局履歴。末尾は直前に探索した局面",
    "records_": "この対局の自分の行動ログ（1 手につき 1 件）"
  }
}
*/
class ObakeNanaMatchEngine final : public Engine {
  public:
    /*
    {
      "責務": { "ObakeNanaMatchEngine": "設定を受けて対局用 Engine を作る" },
      "引数": { "config": "昼夜と乱数の設定" },
      "エラー": { "std::invalid_argument": "config.period が 0" }
    }
    */
    explicit ObakeNanaMatchEngine(ObakeNanaConfig config = {});

    /*
    {
      "責務": { "name": "個体名を返す" },
      "戻り値": { "name": "obake_nana" }
    }
    */
    [[nodiscard]] std::string name() const override;

    /*
    {
      "責務": { "search": "局面を対局履歴へ繋いで 1 手選び、行動ログへ残す" },
      "処理": [
        "同じ局面の再要求は、直前のログを置き換える",
        "相手の 1 手で繋がらなければ reset してから、局面を履歴の先頭にする",
        "履歴つきの要求を engine_ へ渡す"
      ],
      "引数": { "position": "探索対象の局面", "limits": "探索の上限（使わない）" },
      "戻り値": { "result": "選んだ手と trace を含む探索結果" },
      "副作用": { "history_": "局面を追加する", "records_": "行動ログを 1 件追加する" }
    }
    */
    [[nodiscard]] SearchResult search(const Position& position, const SearchLimits& limits) override;

    using Engine::search;

    /*
    {
      "責務": { "reset": "対局の切り替えで履歴と行動ログを捨てる" },
      "副作用": { "history_ と records_": "空にする" }
    }
    */
    void reset() noexcept;

    /*
    {
      "責務": { "records": "現在の対局の行動ログを返す" },
      "戻り値": { "records": "手順どおりの行動ログ" }
    }
    */
    [[nodiscard]] const std::vector<ExcursionRecord>& records() const noexcept;

    /*
    {
      "責務": { "config": "この Engine の設定を返す（metadata の材料）" },
      "戻り値": { "config": "昼夜と乱数の設定" }
    }
    */
    [[nodiscard]] const ObakeNanaConfig& config() const noexcept;

  private:
    ObakeNanaConfig config_{};
    ObakeNanaEngine engine_;
    std::vector<Position> history_{};
    std::vector<ExcursionRecord> records_{};
};

/*
{
  "責務": { "LeagueEntrant": "対局ハーネスへ渡す個体と Engine の組" },
  "フィールド": { "participant": "Registry へ登録する個体", "engine": "対局に使う Engine（寿命は呼び出し側が保証する）" }
}
*/
struct LeagueEntrant {
    best::Participant participant{};
    Engine* engine{nullptr};
};

/*
{
  "責務": { "ObakeSideLog": "1 局の なな 側の特殊行動データを保持する" },
  "フィールド": { "metadata": "period と initial_phase", "records": "1 手ごとの行動ログ" }
}
*/
struct ObakeSideLog {
    std::map<std::string, std::string> metadata;
    std::vector<ExcursionRecord> records;
};

/*
{
  "責務": { "LeagueGameLog": "1 局の棋譜と結果を保持する" },
  "フィールド": {
    "match_id": "対局 ID",
    "black_id": "先手の個体 ID",
    "white_id": "後手の個体 ID",
    "seed": "対局の seed",
    "result": "対局結果",
    "moves": "受理された手順",
    "black_illegal": "先手の不正出力の回数",
    "white_illegal": "後手の不正出力の回数",
    "black_obake": "先手が なな の場合の特殊行動データ",
    "white_obake": "後手が なな の場合の特殊行動データ"
  }
}
*/
struct LeagueGameLog {
    std::string match_id;
    std::string black_id;
    std::string white_id;
    std::uint64_t seed{0};
    runtime::GameResult result{};
    std::vector<Move> moves;
    std::uint32_t black_illegal{0};
    std::uint32_t white_illegal{0};
    std::optional<ObakeSideLog> black_obake{};
    std::optional<ObakeSideLog> white_obake{};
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
  "責務": { "run_obake_nana_league": "個体を ParticipantRegistry へ登録し、ai_league の計画どおりに headless 対局する" },
  "処理": [
    "個体数と Engine を検証して Registry へ登録し、create_schedule で対局を作る",
    "各局の前に なな の Engine を reset する",
    "各局の後に手順と、なな 側の周期・位相・行動ログを記録する"
  ],
  "引数": {
    "entrants": "個体と Engine（2 件以上）",
    "options": "対局計画の方式と seed",
    "limits": "共通の対局上限",
    "opening": "全局共通の開始局面"
  },
  "戻り値": { "run": "Registry の保存形式と対局ログ" },
  "副作用": { "Engine": "search が呼ばれ、なな の Engine は reset される" },
  "エラー": { "std::invalid_argument": "個体が 2 件未満・Engine が空・個体が不正" }
}
*/
[[nodiscard]] LeagueRun run_obake_nana_league(const std::vector<LeagueEntrant>& entrants,
                                              const league::SchedulerOptions& options,
                                              const runtime::MatchLimits& limits, const Position& opening);

} // namespace kadoka::shogi::obake_nana
