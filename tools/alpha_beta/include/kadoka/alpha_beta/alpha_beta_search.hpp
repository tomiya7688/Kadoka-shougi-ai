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
//   延長量は呼び出し側が計算し、探索は評価関数や specialty に依存しない。例外を投げないこと],
//   補足: [時刻は一定のノード数ごとに確認するので、上限を少し超えることがある。延長しても ply・ノード上限・時間上限の扱いは変わらない]
// }
struct SearchOptions {
    int max_depth = 3;
    std::int64_t node_limit = 1000000;
    std::optional<std::int64_t> time_limit_ms{};
    std::function<int(const shogi::Move&)> root_extension{};
};

// {
//   責務: [RootBound: 根の候補の評価値が確定値か上界かを表す],
//   値: [Exact: 評価値が正確な値] [UpperBound: 真の値はこの評価値以下（αβの窓の下端に達して打ち切られた手）]
// }
enum class RootBound { Exact, UpperBound };

// {
//   責務: [RootCandidate: 根の合法手1つの評価結果を保持する（最後に完了した深さの値）],
//   フィールド: [move: 根の合法手] [score: 手番側の視点の評価値] [bound: scoreが確定値か上界か]
//   [depth: この評価を得た深さ（完了した最大の深さ）]
//   補足: [bound が UpperBound の手は、真の値が score 以下であることだけが保証される]
// }
struct RootCandidate {
    shogi::Move move{};
    int score = 0;
    RootBound bound = RootBound::Exact;
    int depth = 0;
};

// {
//   責務: [SearchResult: 探索の結果（最善手・評価値・完了した深さ・ノード数・根の候補一覧）を保持する],
//   フィールド: [best_move: 最善手（合法手が無い局面では空）] [score: 最善手の評価値（手番側の視点）]
//   [depth_reached: 完了した最大の深さ（上限で深さ1が完了しなければ0）] [nodes: 探索したノード数の合計]
//   [root_candidates: 最後に完了した深さの根の全合法手を評価値の大きい順に並べた一覧。先頭は best_move と同じ手。
//   深さ1が完了しなかった時は空。合法手が無い時も空]
//   補足: [root_candidates は既存の値を変えない追加の情報。深さ1未完了の fallback は評価関数で選んだ手を best_move にする]
// }
struct SearchResult {
    std::optional<shogi::Move> best_move{};
    int score = 0;
    int depth_reached = 0;
    std::uint64_t nodes = 0;
    std::vector<RootCandidate> root_candidates{};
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
    //   [4: ノード上限または時間上限に達した深さの結果は捨てる] [5: 深さ1が未完了なら評価関数で子局面を比べて最善手を選ぶ],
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
