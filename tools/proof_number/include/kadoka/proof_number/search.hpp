#pragma once

/* {"責務": "通常MCTS、MCTS-Solver、PN-MCTS、証明予算配分、純PN探索を同じ木で実行する（Issue #436）", "依存": ["certificate.hpp"]} */

#include "kadoka/proof_number/certificate.hpp"

#include <chrono>
#include <functional>

namespace kadoka::proof_number {

/* {"責務": "Variant: 比較する探索方式を区別する", "値": {"Uct": "証明情報を使わない通常MCTS", "MctsSolver": "確定枝だけを使う", "PnMcts": "UCTに証明数順位を加えるreference版", "PnBudget": "PnMctsに証明優先simulationを配分する拡張版", "ProofNumberSearch": "rolloutを使わない純PN探索"}} */
enum class Variant : std::uint8_t { Uct, MctsSolver, PnMcts, PnBudget, ProofNumberSearch };

/* {"責務": "StopReason: 停止理由を区別する。資源不足と反証を混同しない", "値": {"Solved": "命題が確定", "SimulationBudget": "回数上限", "NodeLimit": "節点上限", "Deadline": "時間切れ", "Cancelled": "取消", "NoLegalMove": "根が末端"}} */
enum class StopReason : std::uint8_t { Solved, SimulationBudget, NodeLimit, Deadline, Cancelled, NoLegalMove };

/* {"責務": "Evaluator: 固定した方策と価値を与える接続口。指定時はPUCTになり、rolloutを置き換える。証明状態は変更できない"} */
class Evaluator {
  public:
    /* {"責務": "~Evaluator: 派生クラスを安全に破棄する", "引数": {}, "戻り値": {}} */
    virtual ~Evaluator() = default;
    /* {"責務": "value: 先手視点の推定勝率を返す", "引数": {"state": "状態"}, "戻り値": {"value": "0以上1以下"}} */
    [[nodiscard]] virtual double value(const std::string& state) const = 0;
    /* {"責務": "prior: 着手の事前確率を返す", "引数": {"state": "状態", "move": "着手"}, "戻り値": {"prior": "0以上の重み"}} */
    [[nodiscard]] virtual double prior(const std::string& state, const std::string& move) const = 0;
};

/* {"責務": "SearchConfig: 探索の固定設定を保持する", "フィールド": {"variant": "方式", "simulations": "回数上限", "max_nodes": "節点上限", "exploration": "UCTの探索定数", "pn_weight": "証明数順位の重み", "proof_fraction": "証明優先simulationの初期比率", "dynamic_budget": "比率を根の証明数の変化で調整する", "rollout_limit": "rolloutの最大手数", "seed": "乱数の種", "time_limit": "時間上限", "cancelled": "取消判定", "evaluator": "固定評価器。借用する"}, "補足": ["数値の初期値は #436 のpilot前の仮の値"]} */
struct SearchConfig {
    Variant variant = Variant::PnMcts;
    std::uint64_t simulations = 10'000; // #436 仮の値
    std::size_t max_nodes = 200'000;    // #436 仮の値
    double exploration = 1.414;         // #436 仮の値
    double pn_weight = 1.0;             // #436 仮の値
    double proof_fraction = 0.25;       // #436 仮の値
    bool dynamic_budget = false;
    std::uint32_t rollout_limit = 200; // #436 仮の値
    std::uint32_t seed = 1;
    std::optional<std::chrono::milliseconds> time_limit{};
    std::function<bool()> cancelled{};
    const Evaluator* evaluator = nullptr;
};

/* {"責務": "ChildReport: 根の子の統計と証明状態を分けて報告する", "フィールド": {"move": "着手", "visits": "訪問回数", "value": "根の手番視点の平均", "numbers": "証明数", "status": "確定状態"}} */
struct ChildReport {
    std::string move{};
    std::uint64_t visits = 0;
    double value = 0.0;
    ProofNumbers numbers{};
    ProofStatus status = ProofStatus::Unknown;
};

/* {"責務": "SearchReport: 探索の結果と固有traceを保持する", "フィールド": {"move": "選んだ手。根が末端なら空", "status": "根の命題の状態。Uctは常にUnknown", "stop": "停止理由", "simulations": "実行回数", "proof_simulations": "証明優先の回数", "nodes": "節点数", "value": "根の手番視点の推定値", "certificate": "確定時の証跡", "children": "根の子"}} */
struct SearchReport {
    std::string move{};
    ProofStatus status = ProofStatus::Unknown;
    StopReason stop = StopReason::SimulationBudget;
    std::uint64_t simulations = 0;
    std::uint64_t proof_simulations = 0;
    std::size_t nodes = 0;
    double value = 0.5;
    std::optional<Certificate> certificate{};
    std::vector<ChildReport> children{};
};

/* {"責務": "search: 木構造で探索し、着手、命題の状態、証跡を返す", "処理": ["1: 根を作る", "2: 予算内で通常または証明優先のsimulationを行う", "3: 統計と証明数を別々に更新する", "4: 証明済みの勝ちを優先し、なければ訪問回数で選ぶ"], "引数": {"game": "ゲーム", "spec": "命題", "config": "設定"}, "戻り値": {"report": "探索結果"}, "副作用": "なし", "エラー": {"std::invalid_argument": "ルールの版の不一致か不正な設定", "std::logic_error": "終局でないのに合法手がない"}} */
[[nodiscard]] SearchReport search(const ProofGame& game, const PropositionSpec& spec, const SearchConfig& config = {});

} // namespace kadoka::proof_number
