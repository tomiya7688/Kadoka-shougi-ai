#pragma once

/* {"責務": {"formula_mcts": "枝選択だけを差し替えられる共通MCTSをCore局面上で提供し、Engineとしても使えるようにする"},
    "依存": {"core": "合法手・終局・千日手の判定", "tree_strategy": "子選択とbackup"},
    "補足": ["乱数を使わないため、ノード数の予算だけなら決定的である", "終局と合法手は探索式で上書きしない"]} */

#include "kadoka/engine.hpp"
#include "kadoka/tree_strategy/tree_search_strategy.hpp"

#include <chrono>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace kadoka::formula_search {

/* {"責務": {"Evaluation": "局面の価値と合法手の事前確率"},
    "フィールド": {"value": "手番視点の価値（-1以上1以下）", "priors": "合法手と同じ順の非負の重み"}} */
struct Evaluation {
    double value = 0.0;
    std::vector<double> priors;
};

/* {"責務": {"Evaluator": "Policy/Valueを差し替える境界。学習済みモデル（#428 等）はこの派生で接続する"}} */
class Evaluator {
  public:
    /* {"責務": {"~Evaluator": "基底経由で破棄する"}, "処理": [], "引数": {}, "戻り値": []} */
    virtual ~Evaluator() = default;
    /* {"責務": {"name": "manifestに残す名前と版"}, "処理": [], "引数": {}, "戻り値": {"name": "評価器名"}} */
    [[nodiscard]] virtual std::string name() const = 0;
    /* {"責務": {"evaluate": "局面の価値と事前確率を返す"}, "処理": ["副作用なしで評価する"],
        "引数": {"position": "局面", "moves": "その局面の合法手（空でない）"}, "戻り値": {"evaluation": "価値と事前確率"}} */
    [[nodiscard]] virtual Evaluation evaluate(const shogi::Position& position,
                                              std::span<const shogi::Move> moves) const = 0;
};

/* {"責務": {"MaterialPolicyEvaluator": "駒得の価値と、駒取り・成りを重くする事前確率を返す固定評価器"},
    "フィールド": {"capture_weight_": "駒取りと成りの追加の重み。0なら一様prior"}} */
class MaterialPolicyEvaluator final : public Evaluator {
  public:
    /* {"責務": {"MaterialPolicyEvaluator": "重みを指定して作る"}, "処理": [],
        "引数": {"capture_weight": "0以上の追加重み"}, "戻り値": [],
        "エラー": {"std::invalid_argument": "負または非有限"}} */
    explicit MaterialPolicyEvaluator(double capture_weight);
    /* {"責務": {"name": "重みを含む名前"}, "処理": [], "引数": {}, "戻り値": {"name": "material-<重み>-v1"}} */
    [[nodiscard]] std::string name() const override;
    /* {"責務": {"evaluate": "駒得をtanhで-1..1にし、事前確率を作る"},
        "処理": ["盤と持ち駒の駒価値の差を手番視点にする", "各手に1、駒取りと成りに重みを足し、合計1に正規化する"],
        "引数": {"position": "局面", "moves": "合法手"}, "戻り値": {"evaluation": "価値と事前確率"}} */
    [[nodiscard]] Evaluation evaluate(const shogi::Position& position,
                                      std::span<const shogi::Move> moves) const override;

  private:
    double capture_weight_;
};

/* {"責務": {"Budget": "1手の探索予算"},
    "フィールド": {"simulations": "playout数の上限（1以上）", "time_limit": "実時間の上限。式の計算費用を含む"}} */
struct Budget {
    std::uint32_t simulations = 100;
    std::optional<std::chrono::milliseconds> time_limit{};
};

/* {"責務": {"SearchStats": "1手の探索結果と診断値"},
    "フィールド": {"move": "選んだ手。合法手が無ければnullopt", "value": "選んだ手の平均価値", "simulations": "実行したplayout数",
      "nodes": "評価した局面数", "max_depth": "到達した最大の深さ", "root_entropy": "根の訪問分布のエントロピー",
      "unvisited_rate": "根の未訪問の手の割合", "prior_top_rate": "根で事前確率最大の手が得た訪問の割合",
      "fallbacks": "探索式が無効で基準式へ戻した回数", "selections": "子選択の回数", "elapsed_us": "経過時間（診断用。決定性の対象外）"}} */
struct SearchStats {
    std::optional<shogi::Move> move;
    double value = 0.0;
    std::uint32_t simulations = 0;
    std::uint64_t nodes = 0;
    unsigned max_depth = 0;
    double root_entropy = 0.0;
    double unvisited_rate = 0.0;
    double prior_top_rate = 0.0;
    std::uint64_t fallbacks = 0;
    std::uint64_t selections = 0;
    std::uint64_t elapsed_us = 0;
};

/* {"責務": {"search": "指定の子選択でMCTSを行う"},
    "処理": ["根を展開する", "予算内で選択・展開・評価・backupを繰り返す", "根で相手を詰ませる手があればそれを選び、無ければ訪問数最大（同数は平均価値、次に先の手）を選ぶ"],
    "引数": {"history": "初期局面から現在局面までの列（空不可、末尾が探索局面）", "strategy": "枝選択", "evaluator": "評価器", "budget": "予算"},
    "戻り値": {"stats": "結果と診断値"},
    "エラー": {"std::invalid_argument": "履歴が空、またはsimulationsが0"},
    "補足": ["千日手は履歴と探索経路を合わせて判定する", "時間切れでも最低1回はplayoutする", "playout数は kMaxSimulations で頭打ちにする"]} */
[[nodiscard]] SearchStats search(std::span<const shogi::Position> history,
                                 const tree_strategy::TreeSearchStrategy& strategy, const Evaluator& evaluator,
                                 const Budget& budget);

/* {"責務": {"kMaxSimulations": "木の大きさを有界にするplayout数の上限"},
    "フィールド": {"kMaxSimulations": "200000（仮の値 #433）"}} */
inline constexpr std::uint32_t kMaxSimulations = 200000; // 仮の値 #433

/* {"責務": {"FormulaEngine": "固定した子選択（Champion式）で指すEngine"},
    "フィールド": {"strategy_": "子選択。対局中は差し替えない", "evaluator_": "評価器", "default_budget_": "制限が無い時の予算"}} */
class FormulaEngine final : public shogi::Engine {
  public:
    /* {"責務": {"FormulaEngine": "子選択・評価器・既定予算で作る"}, "処理": [],
        "引数": {"strategy": "子選択（非null）", "evaluator": "評価器（非null）", "default_budget": "既定予算"}, "戻り値": [],
        "エラー": {"std::invalid_argument": "nullを渡した"}} */
    FormulaEngine(std::shared_ptr<const tree_strategy::TreeSearchStrategy> strategy,
                  std::shared_ptr<const Evaluator> evaluator, Budget default_budget);
    /* {"責務": {"name": "方式名"}, "処理": [], "引数": {}, "戻り値": {"name": "formula-mcts"}} */
    [[nodiscard]] std::string name() const override;
    /* {"責務": {"search": "履歴なしで探索する"}, "処理": ["現局面だけの履歴で履歴つき探索を呼ぶ"],
        "引数": {"position": "局面", "limits": "node_limitはplayout数、time_limitは実時間"}, "戻り値": {"result": "探索結果"}} */
    [[nodiscard]] shogi::SearchResult search(const shogi::Position& position,
                                             const shogi::SearchLimits& limits) override;
    /* {"責務": {"history_aware": "千日手判定に履歴を使う"}, "処理": [], "引数": {}, "戻り値": {"aware": "true"}} */
    [[nodiscard]] bool history_aware() const override;
    /* {"責務": {"search": "履歴つきで探索する"}, "処理": ["制限を予算にして共通MCTSを呼ぶ", "手が無ければResignを返す"],
        "引数": {"request": "局面・制限・履歴"}, "戻り値": {"result": "探索結果（infoにfallback回数）"},
        "エラー": {"std::invalid_argument": "履歴が空"}} */
    [[nodiscard]] shogi::SearchResult search(const shogi::SearchRequest& request) override;

  private:
    std::shared_ptr<const tree_strategy::TreeSearchStrategy> strategy_;
    std::shared_ptr<const Evaluator> evaluator_;
    Budget default_budget_;
};

} // namespace kadoka::formula_search
