#pragma once

// {
//   責務: [合法手の生成を使うαβ探索（反復深化つき）と、差し替え可能な評価関数の境界を提供する],
//   依存: [kadoka_shogi_core（合法手の生成と局面遷移）]
// }

#include "kadoka/position.hpp"
#include "kadoka/types.hpp"

#include <chrono>
#include <cstdint>
#include <functional>
#include <optional>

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
//   責務: [SearchResult: 探索の結果（最善手・評価値・完了した深さ・ノード数）を保持する],
//   フィールド: [best_move: 最善手（合法手が無い局面では空）] [score: 最善手の評価値（手番側の視点）]
//   [depth_reached: 完了した最大の深さ（上限で深さ1が完了しなければ0）] [nodes: 探索したノード数の合計]
// }
struct SearchResult {
    std::optional<shogi::Move> best_move{};
    int score = 0;
    int depth_reached = 0;
    std::uint64_t nodes = 0;
};

// 時間予算モードの既定の余裕（ミリ秒）。
inline constexpr std::int64_t kDefaultTimeMarginMs = 50; // 仮の値（#210・#204）

// {
//   責務: [TimeBudgetOptions: 出力制限時間から深さを自動で決める「時間予算モード」の設定を保持する（#204 の time モード用）],
//   フィールド: [time_limit_ms: 出力制限時間（ミリ秒、1以上。必須）]
//   [margin_ms: 出力の準備に残す余裕（0以上 time_limit_ms 未満）。経過時間 + 余裕が制限時間以上で打ち切る]
//   [max_depth: 反復深化の深さの上限（1以上）。時間が余ってもこれを超えない]
//   [node_limit: 探索ノード数の上限（1以上）。時間が余ってもこれを超えない]
//   [root_extension: SearchOptions の同名の項目と同じ]
//   [clock: 単調増加する現在時刻を返す関数。空なら std::chrono::steady_clock。試験では固定の時計を渡す],
//   補足: [結果は実行時間に依存する。決定性が要る探索は、この型を使わず SearchOptions の回数の予算を使う。
//   con・inf には外部の時間制限が無いので、この型を使わない（#204）]
// }
struct TimeBudgetOptions {
    std::int64_t time_limit_ms = 0;
    std::int64_t margin_ms = kDefaultTimeMarginMs;
    int max_depth = 3;                 // 仮の値（#210・#204）
    std::int64_t node_limit = 1000000; // 仮の値（#210・#204）
    std::function<int(const shogi::Move&)> root_extension{};
    std::function<std::chrono::steady_clock::time_point()> clock{};
};

// {
//   責務: [TimedStopCause: 時間予算モードの探索が止まった理由を表す],
//   補足: [Completed: 深さの上限まで完了した。NodeLimit: ノード上限。TimeLimit: 時間予算。NoLegalMove: 合法手が無い]
// }
enum class TimedStopCause { Completed, NodeLimit, TimeLimit, NoLegalMove };

// {
//   責務: [TimedSearchResult: 時間予算モードの探索の結果を保持する],
//   フィールド: [result: 最後に完了した深さの結果（途中で打ち切った深さは含めない。nodes は途中の分も数える）]
//   [stop_cause: 止まった理由] [elapsed_ms: 探索の開始から終了までの時間（clock で測ったミリ秒）]
// }
struct TimedSearchResult {
    SearchResult result{};
    TimedStopCause stop_cause = TimedStopCause::NoLegalMove;
    std::int64_t elapsed_ms = 0;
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

    // {
    //   責務: [search_timed: 出力制限時間の手前まで深さを1つずつ増やし、最後に完了した深さの最善手を返す],
    //   処理: [1: 設定を検証する] [2: 時計を読んで開始時刻を決める] [3: ノードごとに時刻を確認しながら反復深化する]
    //   [4: 時間切れやノード上限で途中になった深さの結果は捨てる] [5: 深さ1が完了しなければ合法手の先頭を返す],
    //   引数: [position: 探索する局面（変更しない）] [options: 時間予算の設定],
    //   戻り値: [timed: 探索の結果・止まった理由・経過時間],
    //   副作用: [時計を読む（局面は変更しない）],
    //   エラー: [time_limit_ms・max_depth・node_limit が1未満、または margin_ms が0未満か time_limit_ms 以上なら
    //   invalid_argument]
    // }
    [[nodiscard]] TimedSearchResult search_timed(const shogi::Position& position,
                                                 const TimeBudgetOptions& options) const;

  private:
    const Evaluator& evaluator_;
};

} // namespace kadoka::alpha_beta
