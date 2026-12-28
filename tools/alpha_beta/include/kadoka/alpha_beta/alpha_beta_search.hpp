#pragma once

// {
//   責務: [合法手の生成を使うαβ探索（反復深化つき）と、差し替え可能な評価関数の境界を提供する],
//   依存: [kadoka_shogi_core（合法手の生成と局面遷移）]
// }

#include "kadoka/engine.hpp"
#include "kadoka/position.hpp"
#include "kadoka/types.hpp"

#include <atomic>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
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
//   責務: [SearchOptions: 探索の深さ・ノード数・時間の上限と、探索手法の切り替え（feature flag）を保持する],
//   フィールド: [max_depth: 反復深化の最大の深さ（1以上、既定3）] [node_limit: 探索ノード数の上限（1以上、既定1000000。静止探索のノードも数える）]
//   [time_limit_ms: 探索の時間の上限（ミリ秒、1以上。空なら時間制限なし。既定は空）]
//   [root_extension: 根の各合法手に与える追加の延長手数を返す関数。空なら延長0（従来動作）。負値は0として扱う。
//   延長量は呼び出し側が計算し、探索は評価関数や specialty に依存しない。例外を投げないこと]
//   [cancel: 中断旗（nullptr なら無し。寿命は呼び出し側が保証する）] [pvs: true なら2手目以降を null window で探索し、必要な時だけ再探索する（既定 false）]
//   [quiescence: true なら深さ0で静止探索を行う（既定 false）] [quiescence_depth: 静止探索で延ばす最大の手数（1以上、既定4）]
//   [multi_pv: 正確な値と読み筋を返す根の候補の数（1以上、既定1）],
//   補足: [時刻は一定のノード数ごとに確認するので、上限を少し超えることがある。延長しても ply・ノード上限・時間上限の扱いは変わらない]
// }
struct SearchOptions {
    int max_depth = 3;
    std::int64_t node_limit = 1000000;
    std::optional<std::int64_t> time_limit_ms{};
    std::function<int(const shogi::Move&)> root_extension{};
    const std::atomic<bool>* cancel = nullptr;
    bool pvs = false;
    bool quiescence = false;
    int quiescence_depth = 4;
    int multi_pv = 1;
};

// {
//   責務: [SearchStop: 探索が終わった理由を区別する],
//   フィールド: [Completed: 指定の深さまで完了した（合法手が無い場合を含む）] [NodeLimit: ノード上限] [TimeLimit: 時間上限] [Cancelled: 中断旗]
// }
enum class SearchStop : std::uint8_t { Completed, NodeLimit, TimeLimit, Cancelled };

// {
//   責務: [RootLine: 根の候補1つの正確な評価値と読み筋を保持する],
//   フィールド: [move: 根の合法手] [score: 手番側の視点の正確な評価値] [depth: この値を求めた反復の深さ]
//   [nodes: その反復でこの手に使ったノード数] [pv: 先頭が move の読み筋]
// }
struct RootLine {
    shogi::Move move;
    int score = 0;
    int depth = 0;
    std::uint64_t nodes = 0;
    std::vector<shogi::Move> pv;
};

// {
//   責務: [SearchResult: 探索の結果（最善手・評価値・完了した深さ・ノード数・読み筋）を保持する],
//   フィールド: [best_move: 最善手（合法手が無い局面では空）] [score: 最善手の評価値（手番側の視点）]
//   [depth_reached: 完了した最大の深さ（上限で深さ1が完了しなければ0）] [nodes: 探索したノード数の合計]
//   [pv: 最善手から始まる読み筋（深さ1が完了しなければ空）]
//   [lines: 最後に完了した反復の上位 multi_pv 件（評価値の降順、同点は探索順。全て同じ深さ）]
//   [stop: 終了の理由] [pvs_researches: PVS で窓を広げて探索し直した回数]
// }
struct SearchResult {
    std::optional<shogi::Move> best_move{};
    int score = 0;
    int depth_reached = 0;
    std::uint64_t nodes = 0;
    std::vector<shogi::Move> pv{};
    std::vector<RootLine> lines{};
    SearchStop stop = SearchStop::Completed;
    std::uint64_t pvs_researches = 0;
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
    //   エラー: [max_depth・node_limit・time_limit_ms（指定時）・quiescence_depth・multi_pv が0以下ならinvalid_argument]
    // }
    [[nodiscard]] SearchResult search(const shogi::Position& position, const SearchOptions& options) const;

    // {
    //   責務: [search（履歴つき・v2）: 履歴つきの探索要求から最善手を求め、千日手と連続王手を探索木の中で規則どおりに裁定する],
    //   処理: [1: 履歴が空、または末尾が探索対象の局面と一致しなければ拒否する] [2: request.limits の上限を options と比べ、小さい方を採る]
    //   [3: 履歴を探索の列として写し、子局面ごとに adjudicate_repetition で裁定する] [4: 裁定された値は評価関数より優先する],
    //   引数: [request: 探索要求（局面・制限・読み取り専用の履歴。変更しない）] [options: 探索の設定（変更しない）],
    //   戻り値: [result: 最善手・評価値・完了した深さ・ノード数。千日手の裁定値は手番側の視点で、引き分けは0、反則負けは -kMateScore + 手数],
    //   副作用: [なし（局面と履歴は変更しない）],
    //   エラー: [履歴が空・末尾が局面と不一致なら std::invalid_argument。上限が0以下なら std::invalid_argument]
    // }
    [[nodiscard]] SearchResult search(const shogi::SearchRequest& request, const SearchOptions& options) const;

  private:
    const Evaluator& evaluator_;
};

// {
//   責務: [AlphaBetaEngine: 反復深化のαβ探索（v2）を対局用の Engine として提供する。履歴つきの要求では千日手・連続王手を裁定する],
//   処理: [1: 既定の探索設定と評価関数を保持する] [2: 制限を探索の上限へ写して探索する] [3: 履歴つきの要求は v2 の探索へ渡す],
//   フィールド: [evaluator_: 評価関数（参照。寿命は呼び出し側が保証する）] [options_: 既定の探索設定（制限で小さくできる）],
//   補足: [name は "alpha_beta_v2"。合法手が無い局面は Resign を返す。history_aware() は true]
// }
class AlphaBetaEngine final : public shogi::Engine {
  public:
    // {
    //   責務: [AlphaBetaEngine: 評価関数と既定の探索設定を受け取って Engine を作る],
    //   引数: [evaluator: 評価関数（呼び出し中に寿命が尽きないこと）] [options: 既定の探索設定（max_depth と node_limit は1以上）],
    //   戻り値: [engine: 作った Engine],
    //   副作用: [なし],
    //   エラー: [なし（設定の不正は search の時に invalid_argument として報告する）]
    // }
    explicit AlphaBetaEngine(const Evaluator& evaluator, SearchOptions options = {});

    // {
    //   責務: [name: Engine の表示名を返す],
    //   戻り値: [name: "alpha_beta_v2"],
    //   副作用: [なし],
    //   エラー: [なし]
    // }
    [[nodiscard]] std::string name() const override;

    // {
    //   責務: [search（履歴なし）: 局面だけを履歴とみなして探索し、手を返す],
    //   処理: [1: limits を既定の設定の上限と比べ、小さい方を採る] [2: 探索する] [3: 合法手が無ければ Resign を返す],
    //   引数: [position: 探索する局面] [limits: 時間・ノード・深さの上限（空なら既定の設定のまま）],
    //   戻り値: [result: 最善手・評価値・ノード数・深さ],
    //   副作用: [なし],
    //   エラー: [上限が0以下なら std::invalid_argument]
    // }
    [[nodiscard]] shogi::SearchResult search(const shogi::Position& position,
                                             const shogi::SearchLimits& limits) override;

    // {
    //   責務: [history_aware: 履歴つき探索を実装しているので true を返す],
    //   戻り値: [aware: 常に true],
    //   副作用: [なし],
    //   エラー: [なし]
    // }
    [[nodiscard]] bool history_aware() const override;

    // {
    //   責務: [search（履歴つき）: 履歴つきの要求を v2 の探索で処理する],
    //   処理: [1: 履歴を検証する（AlphaBetaSearch::search に従う）] [2: request.limits を既定の設定と合わせて探索する] [3: 合法手が無ければ Resign を返す],
    //   引数: [request: 探索要求（局面・制限・履歴）],
    //   戻り値: [result: 最善手・評価値・ノード数・深さ],
    //   副作用: [なし],
    //   エラー: [履歴が空・末尾が不一致、上限が0以下なら std::invalid_argument]
    // }
    [[nodiscard]] shogi::SearchResult search(const shogi::SearchRequest& request) override;

  private:
    const Evaluator& evaluator_;
    SearchOptions options_;
};

} // namespace kadoka::alpha_beta
