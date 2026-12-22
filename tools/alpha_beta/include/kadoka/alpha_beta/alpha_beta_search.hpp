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

// {
//   責務: [RootReplyValues: 根の1手について、相手が最善で応じた基礎評価と、各合法応手の後の評価（手番側の視点）を表す],
//   フィールド: [move: 根の手] [base_value: 基礎評価（相手の最善応手を前提とした、手番側の視点の評価）] [reply_values: 相手の合法応手の順（generate_legal_moves の順）に並べた、応手後の評価（手番側の視点）]
//   補足: [reply_values が空なら、その手の後に相手の合法手が無い（終局）。base_value は深さ2以上なら reply_values の最小値に一致する]
// }
struct RootReplyValues {
    shogi::Move move{};
    int base_value = 0;
    std::vector<int> reply_values{};
};

// {
//   責務: [RootEvaluation: 根の手ごとの評価の結果を表す],
//   フィールド: [moves: 根の合法手の順に並べた評価] [complete: 探索上限に達せず全ての根の手の評価が完了したか] [nodes: 探索したノード数の合計]
//   補足: [complete が偽の時は moves を使わない]
// }
struct RootEvaluation {
    std::vector<RootReplyValues> moves{};
    bool complete = false;
    std::uint64_t nodes = 0;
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
    //   責務: [evaluate_root_replies: 根の合法手ごとに、基礎評価と相手の合法応手後の評価を求める（search の振る舞いは変えない）],
    //   処理: [1: 設定を検証する] [2: 根の各合法手について、相手の手番の子を options.max_depth - 1 の深さで探索して基礎評価を求める] [3: 子の各合法応手の後を max(0, options.max_depth - 2) の深さで探索して応手後の評価を求める] [4: ノード上限または時間上限に達したら complete を偽にして打ち切る],
    //   引数: [position: 根の局面（変更しない）] [options: 探索の設定（max_depth・node_limit・time_limit_ms のみ使う。root_extension は使わない）],
    //   戻り値: [result: 根の手ごとの基礎評価と応手後の評価・完了の有無・ノード数],
    //   副作用: [なし（局面は変更しない）],
    //   エラー: [max_depth・node_limit・time_limit_ms（指定時）が0以下ならinvalid_argument]
    // }
    [[nodiscard]] RootEvaluation evaluate_root_replies(const shogi::Position& position,
                                                       const SearchOptions& options) const;

  private:
    const Evaluator& evaluator_;
};

} // namespace kadoka::alpha_beta
