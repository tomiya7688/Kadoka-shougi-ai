#pragma once

#include "kadoka/best/participant_registry.hpp"
#include "kadoka/engine.hpp"
#include "kadoka/league/match_scheduler.hpp"
#include "kadoka/obake_nana/obake_nana.hpp"
#include "kadoka/runtime/headless_match.hpp"

#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace kadoka::shogi::obake_nana {

/*
{
  "責務": { "ObakeNanaGameEngine": "局面だけを渡す対局経路（run_headless_match）で、自分で対局履歴を組み立てて昼夜行動を続ける（#467）" },
  "処理": [
    "直前に受けた局面、自分が指した手、今回の局面から、間の相手の着手を合法手の列挙で確かめて履歴へ足す",
    "手数が 2 手先でない、または合法手で結ばれない局面は新しい対局とみなし、履歴と行動ログを初期化する",
    "同じ局面の再呼び出し（再試行）は履歴を増やさず、直前の行動ログを置き換える",
    "手の選択は ObakeNanaEngine の履歴つき探索へ任せる"
  ],
  "フィールド": {
    "engine_": "手を選ぶ Engine",
    "history_": "対局の開始からの局面列",
    "records_": "この対局の行動ログ（自分の 1 手ごと）",
    "last_move_": "history_ の末尾の局面で自分が選んだ手"
  },
  "補足": ["runtime の対局経路は変更しない。1 個のインスタンスを同じ対局の両側に使わないこと"]
}
*/
class ObakeNanaGameEngine final : public Engine {
  public:
    /*
    {
      "責務": { "ObakeNanaGameEngine": "設定を受けて作る" },
      "引数": { "config": "昼夜と乱数の設定" },
      "エラー": { "std::invalid_argument": "config.period が 0" }
    }
    */
    explicit ObakeNanaGameEngine(ObakeNanaConfig config = {});

    /*
    {
      "責務": { "name": "個体名を返す" },
      "戻り値": { "name": "obake_nana" }
    }
    */
    [[nodiscard]] std::string name() const override;

    /*
    {
      "責務": { "search": "局面を履歴へ足し、昼夜の行動で 1 手選ぶ" },
      "処理": ["observe で履歴を更新する", "履歴つき探索を呼び、行動ログと選んだ手を保存する"],
      "引数": { "position": "自分の手番の局面", "limits": "探索の上限（使わない）" },
      "戻り値": { "result": "選んだ手と trace" },
      "副作用": { "history_ と records_": "更新する" }
    }
    */
    [[nodiscard]] SearchResult search(const Position& position, const SearchLimits& limits) override;

    /*
    {
      "責務": { "search": "呼び出し側が履歴を持つ場合は、その履歴を正本にして 1 手選ぶ" },
      "引数": { "request": "局面と履歴" },
      "戻り値": { "result": "選んだ手と trace" },
      "副作用": { "history_ と records_": "渡された履歴で置き換え、行動ログを 1 件足す" },
      "エラー": { "std::invalid_argument": "ObakeNanaEngine の履歴の検査に反する" }
    }
    */
    [[nodiscard]] SearchResult search(const SearchRequest& request) override;

    /*
    {
      "責務": { "history_aware": "履歴を使うため true を返す" },
      "戻り値": { "aware": "true" }
    }
    */
    [[nodiscard]] bool history_aware() const override;

    /*
    {
      "責務": { "reset": "次の対局のために履歴と行動ログを空にする" },
      "副作用": { "history_ と records_": "空にする" }
    }
    */
    void reset() noexcept;

    /*
    {
      "責務": { "records": "この対局の行動ログを返す" },
      "戻り値": { "records": "自分の手番順の ExcursionRecord" }
    }
    */
    [[nodiscard]] const std::vector<ExcursionRecord>& records() const noexcept;

  private:
    /*
    {
      "責務": { "observe": "受けた局面を履歴へ反映する" },
      "処理": [
        "再試行は直前の行動ログを消すだけにする",
        "相手の 1 手で結ばれれば、自分の手の後の局面と今回の局面を足す",
        "結ばれなければ新しい対局として初期化する"
      ],
      "引数": { "position": "今回の自分の手番の局面" },
      "副作用": { "history_ と records_": "更新する" }
    }
    */
    void observe(const Position& position);

    ObakeNanaEngine engine_;
    std::vector<Position> history_;
    std::vector<ExcursionRecord> records_;
    Move last_move_{};
};

/*
{
  "責務": { "LeagueEntrant": "対局ハーネスへ渡す個体、その Engine、棋譜 metadata の組" },
  "フィールド": {
    "participant": "Registry へ登録する個体",
    "engine": "対局に使う Engine（寿命は呼び出し側が保証する）",
    "metadata": "棋譜へ残す個体の設定。夜のおばけ なな は obake_nana_league_metadata の値を入れる"
  }
}
*/
struct LeagueEntrant {
    best::Participant participant{};
    Engine* engine{nullptr};
    std::map<std::string, std::string> metadata{};
};

/*
{
  "責務": { "LeagueGameLog": "1 局の棋譜と記録を保持する" },
  "フィールド": {
    "match_id": "対局 ID",
    "black_id": "先手の個体 ID",
    "white_id": "後手の個体 ID",
    "seed": "対局計画の seed",
    "result": "結果名（black_win・white_win・draw・replay_required・unresolved）",
    "moves": "受理された着手の列（棋譜）",
    "black_illegal": "先手の不正出力の回数",
    "white_illegal": "後手の不正出力の回数",
    "black_metadata": "先手の設定（周期と初期位相を含む）",
    "white_metadata": "後手の設定（周期と初期位相を含む）",
    "black_actions": "先手が夜のおばけ なな の場合の行動ログ。他は空",
    "white_actions": "後手が夜のおばけ なな の場合の行動ログ。他は空"
  }
}
*/
struct LeagueGameLog {
    std::string match_id;
    std::string black_id;
    std::string white_id;
    std::uint64_t seed{0};
    std::string result;
    std::vector<Move> moves;
    std::uint32_t black_illegal{0};
    std::uint32_t white_illegal{0};
    std::map<std::string, std::string> black_metadata;
    std::map<std::string, std::string> white_metadata;
    std::vector<ExcursionRecord> black_actions;
    std::vector<ExcursionRecord> white_actions;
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
  "責務": { "run_obake_nana_league": "個体を ParticipantRegistry へ登録し、ai_league の計画どおりに headless 対局して、棋譜と特殊行動データを残す（#467）" },
  "処理": [
    "個体数と Engine を検証し、Registry へ登録する",
    "create_schedule で総当たりを作る",
    "各局の前に ObakeNanaGameEngine を reset し、開始局面から run_headless_match で対局する",
    "着手列、個体の metadata、行動ログを対局ログにする"
  ],
  "引数": {
    "entrants": "個体と Engine（2 件以上）",
    "options": "対局計画の方式と seed",
    "limits": "共通の対局上限",
    "opening": "全局共通の開始局面"
  },
  "戻り値": { "run": "Registry の保存形式と対局ログ" },
  "副作用": { "Engine": "search が呼ばれ、ObakeNanaGameEngine の状態が変わる" },
  "エラー": { "std::invalid_argument": "個体が 2 件未満・Engine が空・個体が不正" }
}
*/
[[nodiscard]] LeagueRun run_obake_nana_league(const std::vector<LeagueEntrant>& entrants,
                                              const league::SchedulerOptions& options,
                                              const runtime::MatchLimits& limits, const Position& opening);

} // namespace kadoka::shogi::obake_nana
