#pragma once
// {
//   責務: [リスク感応の backup（各ノードの値を平均と標準偏差の組で持ち、リスクを調整した点で子を選ぶ探索）を提供する],
//   依存: [alpha_beta_search.hpp（Evaluator と探索の設定）] [kadoka_shogi_core]
// }
#include "kadoka/alpha_beta/alpha_beta_search.hpp"

#include <cstdint>
#include <optional>
#include <vector>

namespace kadoka::alpha_beta {

// {
//   責務: [RiskValue: 手番側の視点の値の分布を、平均と標準偏差（cp）の 2 つの数で表す],
//   フィールド: [mean: 平均（cp。詰みは詰み点）] [stddev: 標準偏差（cp、0 以上）。葉では「取る手で値が動く幅」の見積り]
// }
struct RiskValue {
    double mean = 0.0;
    double stddev = 0.0;
};

// {
//   責務: [RiskCandidate: 根の 1 手の分布と読み筋を保持する],
//   フィールド: [move: 候補手] [value: 手番側の視点の値の分布] [pv: 候補手から始まる、リスク調整で選んだ読み筋]
// }
struct RiskCandidate {
    shogi::Move move{};
    RiskValue value{};
    std::vector<shogi::Move> pv{};
};

// {
//   責務: [RiskSearchResult: リスク感応の探索の結果を保持する],
//   フィールド: [best_move: リスク調整した点が最大の手（合法手が無ければ空）] [value: 最善手の分布] [depth_reached: 完了した深さ]
//   [nodes: ノード数] [candidates: 根の全候補（リスク調整した点の降順）]
// }
struct RiskSearchResult {
    std::optional<shogi::Move> best_move{};
    RiskValue value{};
    int depth_reached = 0;
    std::uint64_t nodes = 0;
    std::vector<RiskCandidate> candidates{};
};

// {
//   責務: [RiskBackupSearch: 枝刈りなしの反復深化で、子の分布のうちリスク調整した点（平均 - lambda * 標準偏差）が最大のものを親へ引き継ぐ],
//   処理: [1: 葉は評価関数の値を平均、取る手での値の動きを標準偏差とする] [2: 各ノードで、子の分布（符号を反転した平均、同じ標準偏差）の調整点が最大の子を選ぶ]
//   [3: ノード上限に達した深さの結果は捨てる],
//   フィールド: [evaluator_: 葉の評価関数（参照）] [lambda_: リスク係数。正は下振れを避け、負は上振れを取る。0 は平均だけ（通常の minimax と同じ値）]
// }
class RiskBackupSearch {
  public:
    // {
    //   責務: [RiskBackupSearch: 評価関数とリスク係数から探索器を作る],
    //   引数: [evaluator: 葉の評価関数] [lambda: リスク係数（有限であること）],
    //   エラー: [lambda が有限でなければ invalid_argument]
    // }
    RiskBackupSearch(const Evaluator& evaluator, double lambda);

    // {
    //   責務: [search: 根の候補ごとの分布とリスク調整した最善手を求める],
    //   引数: [position: 根の局面] [options: max_depth・node_limit・time_limit_ms],
    //   戻り値: [result: 結果],
    //   エラー: [設定が不正なら invalid_argument]
    // }
    [[nodiscard]] RiskSearchResult search(const shogi::Position& position, const SearchOptions& options) const;

  private:
    const Evaluator& evaluator_;
    double lambda_;
};

} // namespace kadoka::alpha_beta
