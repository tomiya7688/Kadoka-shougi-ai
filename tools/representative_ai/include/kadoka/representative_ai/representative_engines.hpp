#pragma once

// {
//   "責務": "分類 B（Stateful）と E（System）の代表 AI を、Core の Engine I/F と共有契約の上に提供する",
//   "補足": ["A は RomEngine、C は PureBestFirstSearchEngine、D は PureCmaEsEngine を代表とする", "Issue #382"]
// }

#include "kadoka/ai_contracts/league_db_snapshot.hpp"
#include "kadoka/engine.hpp"

#include <memory>
#include <string>

namespace kadoka::representative_ai {

// 駒の価値の差に対して、流れの評価1.0を何点にするか。仮の値。対局で調整する #382
inline constexpr int kFlowBonusCp = 100; // 仮の値 #382

// {
//   "責務": "FlowEpisodeEngine（分類B）: 対局履歴から作った EpisodeState を FlowObjective に渡し、駒の価値と合わせて手を選ぶ",
//   "補足": ["状態は呼び出しごとに履歴から作り直すため、隠れた状態を持たない", "履歴なしの呼び出しは現在局面だけの対局とみなす"]
// }
class FlowEpisodeEngine final : public shogi::Engine {
  public:
    // {"責務": "name: 名前を返す", "戻り値": "flow_episode_v0"}
    [[nodiscard]] std::string name() const override;

    // {"責務": "history_aware: 履歴を使うことを返す", "戻り値": "true"}
    [[nodiscard]] bool history_aware() const override {
        return true;
    }

    // {
    //   "責務": "search: 現在局面だけを履歴にして探索する",
    //   "引数": {"position": "局面", "limits": "使わない（1手読み）"},
    //   "戻り値": "選んだ手（合法手が無ければ投了）"
    // }
    [[nodiscard]] shogi::SearchResult search(const shogi::Position& position,
                                             const shogi::SearchLimits& limits) override;

    // {
    //   "責務": "search: 履歴を再生して選ぶ",
    //   "引数": {"request": "局面・制限・履歴"},
    //   "戻り値": "選んだ手（合法手が無ければ投了）",
    //   "エラー": {"std::invalid_argument": "履歴が空、末尾が局面と不一致、または合法手でつながらない"}
    // }
    [[nodiscard]] shogi::SearchResult search(const shogi::SearchRequest& request) override;
};

// {
//   "責務": "LeagueFrequencyEngine（分類E）: 固定した LeagueDBSnapshot の最頻手を指し、未知の局面は基準 Engine に任せる",
//   "補足": ["DB INDEX（#346）の完全一致部分だけを示す代表。backoff と blend は #346 が実装する"],
//   "フィールド": {"snapshot_": "不変の集計", "fallback_": "基準 Engine"}
// }
class LeagueFrequencyEngine final : public shogi::Engine {
  public:
    // {
    //   "責務": "LeagueFrequencyEngine: 集計と基準 Engine を受け取る",
    //   "引数": {"snapshot": "集計", "fallback": "基準 Engine"},
    //   "エラー": {"std::invalid_argument": "どちらかが null"}
    // }
    LeagueFrequencyEngine(std::shared_ptr<const ai_contracts::LeagueDBSnapshot> snapshot,
                          std::unique_ptr<shogi::Engine> fallback);

    // {"責務": "name: snapshot の識別子を含む名前を返す", "戻り値": "identity"}
    [[nodiscard]] std::string name() const override;

    // {
    //   "責務": "search: 最頻の合法手を選ぶ（同数は USI の辞書順で先の手）",
    //   "引数": {"position": "局面", "limits": "基準 Engine へ渡す制限"},
    //   "戻り値": "選んだ手（未知の局面は基準 Engine の結果）"
    // }
    [[nodiscard]] shogi::SearchResult search(const shogi::Position& position,
                                             const shogi::SearchLimits& limits) override;

  private:
    std::shared_ptr<const ai_contracts::LeagueDBSnapshot> snapshot_;
    std::unique_ptr<shogi::Engine> fallback_;
};

} // namespace kadoka::representative_ai
