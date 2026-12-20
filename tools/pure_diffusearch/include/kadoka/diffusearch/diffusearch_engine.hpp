#pragma once

#include "kadoka/best/participant_registry.hpp"
#include "kadoka/diffusearch/denoise.hpp"
#include "kadoka/engine.hpp"
#include "kadoka/league/match_scheduler.hpp"
#include "kadoka/runtime/headless_match.hpp"

#include <atomic>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace kadoka::shogi::diffusearch {

// Registry 上の識別子。「誰も知らないせかい」（Issue #444）を表す。
inline constexpr std::string_view kDiffuSearchRegistryId = "dare_mo_shiranai_sekai";

/*
{
  "責務": { "DiffuSearchEngine": "離散拡散で未来を共同生成して現在手を反復修正する、木探索なしの暗黙探索 Engine（純粋版）" },
  "処理": [
    "現在局面 → MASK の未来 → 反復 denoise → 現在手の分布 → Core の合法手だけから選択",
    "MCTS・αβ は使わない。次の手番では実際の盤面から再生成し、前回の予想経路を使わない",
    "完了済みの順伝播の結果を保持し、中断・時間切れ・回数上限のときもその時点の最有力の合法手を返す"
  ],
  "フィールド": { "model_": "共有するモデル（読み取り専用）", "config_": "推論の設定", "cancel_": "中断旗" },
  "補足": [
    "生成された未来は予想であり、現在手の合法性は Core の合法手マスクだけが保証する",
    "探索の中身は固定 seed と固定 passes で再現する（#444）"
  ]
}
*/
class DiffuSearchEngine final : public Engine {
  public:
    /*
    {
      "責務": { "DiffuSearchEngine": "モデルと推論設定を受けて Engine を作る" },
      "引数": { "model": "モデル（null 不可）", "config": "推論の設定" },
      "エラー": { "std::invalid_argument": "model が null、または passes・samples が 0" }
    }
    */
    explicit DiffuSearchEngine(std::shared_ptr<const DiffusionModel> model, InferenceConfig config = {});

    [[nodiscard]] std::string name() const override;
    [[nodiscard]] SearchResult search(const Position& position, const SearchLimits& limits) override;
    using Engine::search;
    [[nodiscard]] bool history_aware() const override;
    [[nodiscard]] SearchResult search(const SearchRequest& request) override;

    /*
    {
      "責務": { "search_with_outcome": "探索し、診断つきの推論結果も返す（評価・試験用）" },
      "引数": { "request": "局面・上限・履歴" },
      "戻り値": { "outcome": "推論結果。Engine へ返す結果は outcome から作る" },
      "エラー": { "std::invalid_argument": "履歴が空、または末尾が局面と一致しない" }
    }
    */
    [[nodiscard]] DenoiseOutcome search_with_outcome(const SearchRequest& request) const;

    /*
    {
      "責務": { "request_cancel": "実行中または次の探索へ中断を要求する" },
      "副作用": { "cancel_": "true になる" }
    }
    */
    void request_cancel() noexcept;

    /*
    {
      "責務": { "clear_cancel": "中断要求を取り消す" },
      "副作用": { "cancel_": "false になる" }
    }
    */
    void clear_cancel() noexcept;

    /*
    {
      "責務": { "cancel_requested": "中断要求が立っているかを返す" },
      "戻り値": { "requested": "立っていれば true" }
    }
    */
    [[nodiscard]] bool cancel_requested() const noexcept;

  private:
    std::shared_ptr<const DiffusionModel> model_;
    InferenceConfig config_;
    std::atomic<bool> cancel_{false};
};

/*
{
  "責務": { "make_diffusearch_participant": "モデルと推論設定から ParticipantRegistry に登録する競技個体を作る" },
  "処理": ["family と model_id に Registry ID を入れ、種別 experimental・層 raw にする", "モデルの指紋と構成、passes・samples・seed・遮断を search_config_hash に入れる"],
  "引数": { "model": "モデル", "config": "推論の設定" },
  "戻り値": { "participant": "config hash と ID を設定した個体" },
  "補足": ["モデルの重みか設定が変わると ID が変わる"]
}
*/
[[nodiscard]] best::Participant make_diffusearch_participant(const DiffusionModel& model,
                                                             const InferenceConfig& config = {});

/*
{
  "責務": { "register_diffusearch_participant": "個体を作って共通 ParticipantRegistry へ登録する" },
  "引数": { "registry": "登録先", "model": "モデル", "config": "推論の設定" },
  "戻り値": { "participant": "登録した個体" },
  "副作用": { "registry": "個体が追加される" },
  "エラー": { "std::invalid_argument": "同じ ID が登録済み、または個体が不正" }
}
*/
best::Participant register_diffusearch_participant(best::ParticipantRegistry& registry, const DiffusionModel& model,
                                                   const InferenceConfig& config = {});

/*
{
  "責務": { "LeagueEntrant": "対局ハーネスへ渡す個体と Engine の組" },
  "フィールド": { "participant": "個体", "engine": "Engine（寿命は呼び出し側が保証する）" }
}
*/
struct LeagueEntrant {
    best::Participant participant{};
    Engine* engine{nullptr};
};

/*
{
  "責務": { "LeagueGameLog": "1 局の記録を保持する" },
  "フィールド": { "match_id": "対局 ID", "black_id": "先手の個体 ID", "white_id": "後手の個体 ID", "seed": "対局の seed", "result": "結果名", "plies": "手数", "black_illegal": "先手の不正出力数", "white_illegal": "後手の不正出力数" }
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
  "フィールド": { "registry_text": "Registry の保存形式", "games": "対局ログ" }
}
*/
struct LeagueRun {
    std::string registry_text;
    std::vector<LeagueGameLog> games;
};

/*
{
  "責務": { "run_diffusearch_league": "個体を Registry へ登録し、ai_league の計画どおりに headless 対局する" },
  "引数": { "entrants": "個体と Engine（2 件以上）", "options": "対局計画", "limits": "対局上限", "opening": "共通の開始局面" },
  "戻り値": { "run": "Registry の保存形式と対局ログ" },
  "副作用": { "Engine": "search が呼ばれる" },
  "エラー": { "std::invalid_argument": "個体が 2 件未満・Engine が空・個体が不正" }
}
*/
[[nodiscard]] LeagueRun run_diffusearch_league(const std::vector<LeagueEntrant>& entrants,
                                               const league::SchedulerOptions& options,
                                               const runtime::MatchLimits& limits, const Position& opening);

} // namespace kadoka::shogi::diffusearch
