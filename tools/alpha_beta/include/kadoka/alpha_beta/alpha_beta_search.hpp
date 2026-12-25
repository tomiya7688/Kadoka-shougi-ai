#pragma once

// {
//   責務: [合法手の生成を使うαβ探索（反復深化つき）と、差し替え可能な評価関数の境界を提供する],
//   依存: [kadoka_shogi_core（合法手の生成と局面遷移）]
// }

#include "kadoka/position.hpp"
#include "kadoka/types.hpp"

#include <cstdint>
#include <functional>
#include <optional>
#include <vector>

namespace kadoka::alpha_beta {

// 詰みの基準点。詰み点は -kMateScore + 手数 とする。
inline constexpr int kMateScore = 1000000;

// {
//   責務: [Evaluator: 局面を手番側の視点の整数スコアにする共通の境界],
//   処理: [1: 局面を受け取る] [2: 手番側から見たスコアを返す]
// }
class Evaluator {
  public:
    // {
    //   責務: [~Evaluator: 派生クラスを基底ポインタ経由で安全に破棄する],
    //   副作用: [なし]
    // }
    virtual ~Evaluator() = default;

    // {
    //   責務: [evaluate: 局面を手番側の視点の整数スコアにする],
    //   引数: [position: 評価する局面（変更しない）],
    //   戻り値: [score: 手番側の視点のスコア（大きいほど手番側に有利）],
    //   副作用: [なし],
    //   エラー: [なし]
    // }
    [[nodiscard]] virtual int evaluate(const shogi::Position& position) const = 0;
};

// {
//   責務: [MaterialEvaluator: 駒の価値の合計だけで局面を評価する（v1の評価関数）],
//   処理: [1: 手番側の盤上の駒と持ち駒の価値を足す] [2: 相手側の合計を引く],
//   補足: [駒の価値は歩100・香300・桂400・銀500・金600・角800・飛1000。成駒は成った後の価値、玉は0]
// }
class MaterialEvaluator final : public Evaluator {
  public:
    // {
    //   責務: [evaluate: 手番側の駒と持ち駒の価値から相手側の価値を引いた値を返す],
    //   引数: [position: 評価する局面（変更しない）],
    //   戻り値: [score: 手番側の視点の駒の価値の差],
    //   副作用: [なし],
    //   エラー: [なし]
    // }
    [[nodiscard]] int evaluate(const shogi::Position& position) const override;
};

// {
//   責務: [KingSafetyEvaluator: 駒の価値に玉の周りの味方の駒の数（玉安全点）を加えて局面を評価する（v1.1の評価関数）],
//   処理: [1: MaterialEvaluator の値を求める] [2: 手番側の玉安全点を足す] [3: 相手側の玉安全点を引く],
//   補足: [玉安全点は、玉の隣接8マスにある、玉以外の味方の駒（盤上のみ）の数に30点を掛けた値。玉が盤上に無い側の玉安全点は0]
// }
class KingSafetyEvaluator final : public Evaluator {
  public:
    // {
    //   責務: [evaluate: 駒の価値の差と玉安全点の差を、手番側の視点の値として返す],
    //   引数: [position: 評価する局面（変更しない）],
    //   戻り値: [score: 手番側の視点のスコア（大きいほど手番側に有利）],
    //   副作用: [なし],
    //   エラー: [なし]
    // }
    [[nodiscard]] int evaluate(const shogi::Position& position) const override;
};

// {
//   責務: [SearchOptions: 探索の深さ・ノード数・時間の上限を保持する],
//   フィールド: [max_depth: 反復深化の最大の深さ（1以上、既定3）] [node_limit: 探索ノード数の上限（1以上、既定1000000）]
//   [time_limit_ms: 探索の時間の上限（ミリ秒、1以上。空なら時間制限なし。既定は空）]
//   [root_extension: 根の各合法手に与える追加の延長手数を返す関数。空なら延長0（従来動作）。負値は0として扱う。
//   延長量は呼び出し側が計算し、探索は評価関数や specialty に依存しない。例外を投げないこと]
//   [collect_root_telemetry: 真なら根の全ての手を窓なしで探索し、完了した深さごとの根の観測（次点の評価値を含む）を結果に残す。
//   既定は偽（従来と同じ探索。ノード数も変わらない）],
//   補足: [時刻は一定のノード数ごとに確認するので、上限を少し超えることがある。延長しても ply・ノード上限・時間上限の扱いは変わらない]
// }
struct SearchOptions {
    int max_depth = 3;
    std::int64_t node_limit = 1000000;
    std::optional<std::int64_t> time_limit_ms{};
    std::function<int(const shogi::Move&)> root_extension{};
    bool collect_root_telemetry = false;
};

// {
//   責務: [RootIteration: 完了した1つの深さの根の観測（最善手・評価値・次点・PV）を保持する],
//   フィールド: [depth: 完了した深さ（1以上）] [best_move: 根の最善手] [best_score: 最善手の評価値（手番側の視点）]
//   [second_score: 根の次点の評価値（合法手が1つだけなら空）] [pv: 読み筋。現在は最善手1手だけを入れる（全体の PV は未収集・#206）],
//   補足: [同点の手は先に並んだ手を最善手とする。second_score は収集を有効にした時だけ正確な値になる]
// }
struct RootIteration {
    int depth = 0;
    shogi::Move best_move{};
    int best_score = 0;
    std::optional<int> second_score{};
    std::vector<shogi::Move> pv{};
};

// {
//   責務: [SearchResult: 探索の結果（最善手・評価値・完了した深さ・ノード数）を保持する],
//   フィールド: [best_move: 最善手（合法手が無い局面では空）] [score: 最善手の評価値（手番側の視点）]
//   [depth_reached: 完了した最大の深さ（上限で深さ1が完了しなければ0）] [nodes: 探索したノード数の合計]
//   [iterations: collect_root_telemetry が真の時の、完了した深さごとの根の観測（深さの昇順）。偽なら空]
// }
struct SearchResult {
    std::optional<shogi::Move> best_move{};
    int score = 0;
    int depth_reached = 0;
    std::uint64_t nodes = 0;
    std::vector<RootIteration> iterations{};
};

// {
//   責務: [AlphaBetaSearch: 評価関数を受け取り、反復深化のαβ探索で局面の最善手を選ぶ],
//   処理: [1: 設定を検証する] [2: 深さ1から順に探索する] [3: ノード上限に達したら最後に完了した深さの結果を返す],
//   フィールド: [evaluator_: 葉の局面を評価する評価関数（参照。探索中は変更しない）]
// }
class AlphaBetaSearch {
  public:
    // {
    //   責務: [AlphaBetaSearch: 評価関数を参照して探索器を作る],
    //   引数: [evaluator: 葉の評価に使う評価関数（呼び出し中に寿命が尽きないこと）],
    //   戻り値: [search: 作った探索器],
    //   副作用: [なし],
    //   エラー: [なし]
    // }
    explicit AlphaBetaSearch(const Evaluator& evaluator);

    // {
    //   責務: [search: 局面の最善手と評価値を求める],
    //   処理: [1: max_depthとnode_limitが1以上か確かめる] [2: 合法手を生成する] [3: 深さを1つずつ増やして探索する]
    //   [4: ノード上限または時間上限に達した深さの結果は捨てる],
    //   引数: [position: 探索する局面（変更しない）] [options: 探索の設定],
    //   戻り値: [result: 最善手・評価値・完了した深さ・ノード数],
    //   副作用: [なし（局面は変更しない）],
    //   エラー: [max_depth・node_limit・time_limit_ms（指定時）が0以下ならinvalid_argument]
    // }
    [[nodiscard]] SearchResult search(const shogi::Position& position, const SearchOptions& options) const;

  private:
    const Evaluator& evaluator_;
};

} // namespace kadoka::alpha_beta
