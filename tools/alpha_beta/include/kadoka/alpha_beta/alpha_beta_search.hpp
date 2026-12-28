#pragma once

// {
//   責務: [合法手の生成を使うαβ探索（反復深化つき）と、差し替え可能な評価関数の境界を提供する],
//   依存: [kadoka_shogi_core（合法手の生成と局面遷移）]
// }

#include "kadoka/position.hpp"
#include "kadoka/types.hpp"

#include <cstddef>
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

// {"責務": "反復深化を終えた理由を表す",
//  "フィールド": "[DepthLimit: 最大深さに到達] [NodeLimit: ノード上限] [HardDeadline: 時間上限] [ExternalStop: 外部からの停止] [Observer: on_iteration が継続しないと返した] [NoLegalMoves: 根に合法手が無い]"}
enum class StopReason { DepthLimit, NodeLimit, HardDeadline, ExternalStop, Observer, NoLegalMoves };

// {"責務": "根の候補手 1 つの評価値を保持する",
//  "フィールド": "[move: 根の手] [score: 手番側の視点の評価値] [exact: 正確な値なら真。偽なら上限値（実際はこれ以下）]"}
struct RootCandidate {
    shogi::Move move{};
    int score = 0;
    bool exact = false;
};

// {"責務": "完了した iteration 1 回分の telemetry を保持する",
//  "フィールド": "[depth: 完了した深さ] [best_move: 最善手] [score: 最善手の評価値] [second_score: 次点の評価値（track_second_best が偽か合法手が 1 つなら空）] [pv: 最善手から始まる読み筋（置換表の打ち切りで短くなることがある）] [root_candidates: 根の候補の評価値] [nodes: 累計ノード数] [elapsed_ms: 探索開始からの経過ミリ秒]"}
struct IterationInfo {
    int depth = 0;
    shogi::Move best_move{};
    int score = 0;
    std::optional<int> second_score{};
    std::vector<shogi::Move> pv{};
    std::vector<RootCandidate> root_candidates{};
    std::uint64_t nodes = 0;
    std::int64_t elapsed_ms = 0;
};

// {
//   "責務": "探索の上限と、強化機能（置換表・静止探索・千日手・telemetry・停止）の設定を保持する",
//   "フィールド": "[max_depth: 反復深化の最大の深さ（1以上、既定3）] [node_limit: 探索ノード数の上限（1以上、静止探索のノードを含む、既定1000000）] [time_limit_ms: 時間上限（ミリ秒、1以上。空なら無制限）] [root_extension: 根の手ごとの追加の延長手数（空なら0、負値は0。例外を投げないこと）] [tt_entries: 置換表の要素数（0なら使わない）] [quiescence_depth: 静止探索の最大手数（0なら使わない）] [history: 初期局面から探索局面までの列（空なら千日手を判定しない）] [track_second_best: 次点の評価値を正確に求める] [time_check_interval: 時刻と停止要求を確認するノード間隔（1以上、既定1024）] [on_iteration: 深さが完了するたびに呼び、偽なら次の深さへ進まない] [stop_requested: 真なら探索中の深さを破棄して止める]",
//   "補足": "強化機能の既定値は全て無効で、従来の探索と同じ結果とノード数になる"
// }
struct SearchOptions {
    int max_depth = 3;
    std::int64_t node_limit = 1000000;
    std::optional<std::int64_t> time_limit_ms{};
    std::function<int(const shogi::Move&)> root_extension{};
    std::size_t tt_entries = 0;
    int quiescence_depth = 0;
    std::vector<shogi::Position> history{};
    bool track_second_best = false;
    std::int64_t time_check_interval = 1024;
    std::function<bool(const IterationInfo&)> on_iteration{};
    std::function<bool()> stop_requested{};
};

// {
//   "責務": "探索の結果を保持する",
//   "フィールド": "[best_move: 最善手（合法手が無い局面では空）] [score: 最善手の評価値（手番側の視点）] [depth_reached: 完了した最大の深さ（深さ1が未完了なら0）] [nodes: 探索ノード数の合計] [second_score: 最後に完了した深さの次点の評価値] [pv: 最後に完了した深さの読み筋] [root_candidates: 最後に完了した深さの根の候補] [stop_reason: 終了理由]"
// }
struct SearchResult {
    std::optional<shogi::Move> best_move{};
    int score = 0;
    int depth_reached = 0;
    std::uint64_t nodes = 0;
    std::optional<int> second_score{};
    std::vector<shogi::Move> pv{};
    std::vector<RootCandidate> root_candidates{};
    StopReason stop_reason = StopReason::DepthLimit;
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
    //   エラー: [max_depth・node_limit・time_limit_ms（指定時）・time_check_interval が0以下、quiescence_depth が負、history の末尾が position と一致しない時は invalid_argument]
    // }
    [[nodiscard]] SearchResult search(const shogi::Position& position, const SearchOptions& options) const;

  private:
    const Evaluator& evaluator_;
};

} // namespace kadoka::alpha_beta
