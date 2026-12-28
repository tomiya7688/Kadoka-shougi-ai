#pragma once

#include "kadoka/m2cts/m2cts_release.hpp"
#include "kadoka/m2cts/m2cts_training.hpp"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <vector>

namespace kadoka::shogi::m2cts {

/*
{
  "責務": { "RouterLearningPosition": "Router 学習に使う1局面を、ID・分割グループ・履歴とともに保持する（#435）" },
  "フィールド": {
    "position_id": "局面の一意な ID",
    "group_key": "同じ値の局面を同じ分割へ入れるキー（対局や相手の ID など）",
    "history": "対局の局面履歴。末尾が学習対象の局面"
  }
}
*/
struct RouterLearningPosition {
    std::uint64_t position_id{0};
    std::uint64_t group_key{0};
    std::vector<Position> history;
};

/*
{
  "責務": { "RouterLearningOptions": "Router 学習 runner の設定を保持する（#435）" },
  "フィールド": {
    "search": "反事実探索の設定",
    "counterfactual": "反事実教師の予算",
    "training": "バケット Router の学習と効用の設定",
    "ratios": "学習・選抜・holdout の比率",
    "seed": "分割の乱数種"
  }
}
*/
struct RouterLearningOptions {
    M2ctsConfig search{};
    CounterfactualOptions counterfactual{};
    RouterTrainingOptions training{};
    HoldoutRatios ratios{};
    std::uint64_t seed{1};
};

/*
{
  "責務": { "RouterLearningReport": "学習した表、分割、固定位相 Router との regret 比較、採否を保持する（#435）" },
  "フィールド": {
    "table": "学習集合だけから作ったバケット表",
    "split": "局面 ID の学習・選抜・holdout 分割",
    "select_regret / select_baseline_regret": "選抜集合の学習 Router と固定位相 Router の平均 regret",
    "holdout_regret / holdout_baseline_regret": "最終 holdout の同じ2値。採否には使わない",
    "adopted": "選抜集合が空でなく、学習 Router の regret が固定位相より真に小さければ true"
  }
}
*/
struct RouterLearningReport {
    BucketRouterTable table{};
    HoldoutSplit split{};
    double select_regret{0.0};
    double select_baseline_regret{0.0};
    double holdout_regret{0.0};
    double holdout_baseline_regret{0.0};
    bool adopted{false};
};

/*
{
  "責務": { "run_router_learning": "分割、反事実教師の生成、バケット学習、選抜と holdout の評価を一続きで行う学習 runner（#435）" },
  "処理": [
    "split_holdout_positions でグループ単位に分割する",
    "各局面の反事実教師を作り、学習集合だけで表を学習する",
    "選抜と holdout で学習 Router と固定位相 Router の regret を測る",
    "採否は選抜集合だけで決める"
  ],
  "引数": { "positions": "学習に使う局面", "bundle": "固定する専門家の組", "options": "設定" },
  "戻り値": { "report": "学習結果" },
  "エラー": { "std::invalid_argument": "履歴が空、ID の重複、設定の不正、学習集合が空" },
  "補足": ["実データセットの読み込みは呼び出し側が行う（依存: #547）"]
}
*/
[[nodiscard]] RouterLearningReport run_router_learning(std::span<const RouterLearningPosition> positions,
                                                       const ExpertBundle& bundle,
                                                       const RouterLearningOptions& options = {});

/*
{
  "責務": { "AblationArm": "ablation で比べる1方式（探索設定・専門家・Router）を保持する（#435）" },
  "フィールド": { "label": "方式の名前", "config": "探索設定", "bundle": "専門家の組", "router": "Router" }
}
*/
struct AblationArm {
    std::string label;
    M2ctsConfig config{};
    std::shared_ptr<const ExpertBundle> bundle;
    std::shared_ptr<const Router> router;
};

/*
{
  "責務": { "AblationOpening": "対局の開始局面と、その専門領域の組を保持する（#435）" },
  "フィールド": { "position": "開始局面", "domain": "専門領域別の集計に使う領域" }
}
*/
struct AblationOpening {
    Position position{Position::startpos()};
    PhaseDomain domain{PhaseDomain::Opening};
};

/*
{
  "責務": { "AblationOptions": "両者に同じ値を使う対局条件を保持する（#435）" },
  "フィールド": {
    "limits": "1手の上限。固定ノード数は node_limit、固定実時間は time_limit。どちらかは必須",
    "max_plies": "1局の最大手数"
  },
  "補足": ["node_limit が無い固定実時間では、各方式の config.playouts も上限になるため十分大きくする"]
}
*/
struct AblationOptions {
    SearchLimits limits{};
    std::uint32_t max_plies{512};
};

/*
{
  "責務": { "AblationResult": "候補と1つの比較方式の先後交換対局の結果と、候補側の記録を保持する（#435）" },
  "フィールド": {
    "label": "比較方式の名前",
    "tally": "候補から見た勝ち・引き分け（千日手を含む）・負け",
    "domains": "専門領域別の tally",
    "unfinished": "手数上限などで勝敗が決まらず tally から除いた局数",
    "illegal_outputs": "両者の不正出力の合計",
    "usage": "候補の専門家利用の合計（max_batch は最大値）",
    "searches": "候補が探索した回数",
    "nodes": "候補の評価回数の合計",
    "elapsed_ms": "候補の探索実時間の合計",
    "max_elapsed_ms": "候補の1手の最大実時間",
    "max_memory_bytes": "候補の探索木の最大概算メモリ",
    "score": "引き分けを 0.5 とした得点率。対局が無ければ 0",
    "wilson_lower": "得点率の Wilson 片側下限"
  }
}
*/
struct AblationResult {
    std::string label;
    MatchTally tally{};
    DomainTallies domains{};
    std::uint64_t unfinished{0};
    std::uint64_t illegal_outputs{0};
    ExpertUsage usage{};
    std::uint64_t searches{0};
    std::uint64_t nodes{0};
    std::int64_t elapsed_ms{0};
    std::int64_t max_elapsed_ms{0};
    std::uint64_t max_memory_bytes{0};
    double score{0.0};
    double wilson_lower{0.0};
};

/*
{
  "責務": { "run_ablation": "候補を各比較方式と同じ予算・同じ開始局面で先後交換して対局させる（#435）" },
  "処理": ["開始局面ごとに候補が開始局面の手番側と非手番側を1局ずつ指す", "実行時の合法手検証を通して対局し、結果と記録を集計する"],
  "引数": { "candidate": "候補", "opponents": "比較方式", "openings": "開始局面", "options": "対局条件" },
  "戻り値": { "results": "比較方式と同じ並びの結果" },
  "エラー": { "std::invalid_argument": "node_limit も time_limit も無い、比較方式か開始局面が空、bundle か Router が空" },
  "補足": ["決定的な固定ノード数では同じ開始局面の繰り返しは独立な標本にならないため、異なる開始局面を渡す"]
}
*/
[[nodiscard]] std::vector<AblationResult> run_ablation(const AblationArm& candidate,
                                                       std::span<const AblationArm> opponents,
                                                       std::span<const AblationOpening> openings,
                                                       const AblationOptions& options);

} // namespace kadoka::shogi::m2cts
