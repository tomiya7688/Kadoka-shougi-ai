#pragma once

// {
//   責務: [戦略探索（#542 の実験版）を将棋の局面へ接続する。Registry には登録しない（採用は比較の後）],
//   依存: [kadoka_shogi_core] [kadoka_shogi_alpha_beta（駒得評価と詰み点）]
// }

#include "kadoka/engine.hpp"
#include "kadoka/tabu/strategy_search.hpp"

#include <string>
#include <vector>

namespace kadoka::tabu {

// {
//   責務: [StrategyOutcome: 局面への戦略探索の結果], フィールド: [search: Engine の結果] [stats: 計測値]
//   [exact_values: 根手ごとの3手minimax値（要求した時だけ。比較の正解に使う）]
// }
struct StrategyOutcome {
    shogi::SearchResult search{};
    StrategyResult stats{};
    std::vector<int> exact_values{};
};

/* {
  "責務": { "search_strategy": "履歴で千日手・連続王手を判定しながら、局面の根手を戦略探索で選ぶ" },
  "引数": { "history": "初期局面から現局面までの列（末尾が対象局面）", "config": "戦略探索の設定", "with_exact": "全末端から根手の正解値も計算するか（予算に含めない）" },
  "戻り値": "合法手・値・計測値。戦略を1つも評価できなければ最初の合法手（fallback）",
  "エラー": { "std::invalid_argument": "history が空の時" }
} */
[[nodiscard]] StrategyOutcome search_strategy(const std::vector<shogi::Position>& history, const StrategyConfig& config,
                                              bool with_exact = false);

/* {
  "責務": { "StrategyTabuEngine": "戦略探索を Engine として動かす実験版" },
  "処理": ["SearchLimits の node_limit は末端の評価回数の上限、time_limit は時間上限として扱う。深さは3手固定"],
  "フィールド": { "config_": "構築時の設定" }
} */
class StrategyTabuEngine final : public shogi::Engine {
  public:
    using shogi::Engine::search;

    // { 責務: [StrategyTabuEngine: 設定を保持する], 引数: [config: 設定] }
    explicit StrategyTabuEngine(StrategyConfig config = {});

    // { 責務: [name: 表示名を返す], 戻り値: ["strategy_tabu_experimental"] }
    [[nodiscard]] std::string name() const override;

    // { 責務: [search: 局面1つの履歴で探索する], 引数: [position] [limits], 戻り値: [探索結果] }
    [[nodiscard]] shogi::SearchResult search(const shogi::Position& position,
                                             const shogi::SearchLimits& limits) override;

    // {
    //   責務: [search: 履歴つきの要求で探索する], 引数: [request: 局面・制限・履歴], 戻り値: [探索結果],
    //   エラー: [履歴が空、または末尾が局面と一致しなければ invalid_argument]
    // }
    [[nodiscard]] shogi::SearchResult search(const shogi::SearchRequest& request) override;

    // { 責務: [history_aware: 履歴を使うことを返す], 戻り値: [true] }
    [[nodiscard]] bool history_aware() const override;

  private:
    // { 責務: [limited: 探索の制限を設定へ反映する], 引数: [limits: 制限], 戻り値: [反映した設定] }
    [[nodiscard]] StrategyConfig limited(const shogi::SearchLimits& limits) const;

    StrategyConfig config_;
};

} // namespace kadoka::tabu
