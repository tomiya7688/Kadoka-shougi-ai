#pragma once

// {
//   責務: [局面の不確実性と残り計算量に応じて、登録済みStrategyを切り替えて1手を決める共通の決定ルータを提供する],
//   依存: [標準ライブラリのみ]
// }

#include <atomic>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace kadoka::decision_router {

// {
//   責務: [MillisecondClock: 単調増加のミリ秒時計を表す関数オブジェクト。テストでは決定的な時計を注入する],
//   引数: [なし],
//   戻り値: [現在の時刻（ミリ秒）],
//   副作用: [時計の読み取り（実時計では外部状態を読む）],
//   補足: [開始時刻より前の値が返っても、経過は0として扱う]
// }
using MillisecondClock = std::function<std::int64_t()>;

// {
//   責務: [make_steady_clock: 実行環境の単調時計を、MillisecondClockとして返す],
//   処理: [1: std::chrono::steady_clock の現在値をミリ秒へ変換する] [2: 関数オブジェクトとして返す],
//   引数: [なし],
//   戻り値: [clock: 単調時計]
//   副作用: [なし],
//   エラー: [なし]
// }
[[nodiscard]] MillisecondClock make_steady_clock();

// {
//   責務: [DecisionContext: 1回の着手決定に渡す、ゲーム非依存の文脈を保持する],
//   フィールド: [state_key: 局面・状態の識別値（ゲーム側で作る。同じ値・同じ設定なら同じ Strategy が選ばれる）]
//              [legal_move_count: 合法手の数（1以上）。Strategyが返す手番号はこの範囲に入る]
//              [ply: 進行度（手数や巡目。0以上）]
//              [confidence: 現在の判断の確信度（0以上1以下の有限値。未知なら nullopt）]
//              [remaining_time_ms: 対局全体などの残り時間（0以上。無ければ nullopt）]
//              [remaining_nodes: 対局全体などの残り計算量（1以上。無ければ nullopt）],
//   補足: [1手あたりの予算（BudgetContract）は、この残りの値で上限を切り詰めて使う]
// }
struct DecisionContext {
    std::uint64_t state_key = 0;
    std::uint32_t legal_move_count = 1;
    std::uint32_t ply = 0;
    std::optional<double> confidence;
    std::optional<std::int64_t> remaining_time_ms;
    std::optional<std::uint64_t> remaining_nodes;
};

// {
//   責務: [BudgetContract: 1回の着手決定に許す時間・計算量と、キャンセル要求の契約を表す],
//   フィールド: [time_ms: 予算（ミリ秒、0以上）。無ければ時間で止めない]
//              [node_limit: 計算量の上限（節点数や推論回数、1以上）。無ければ数で止めない]
//              [cancel: キャンセル要求フラグ。nullptrなら要求は無い。外部スレッドが true にする]
//              [fallback_reserve_ms: 退避先のために残す時間（0以上。time_ms以下）。主Strategyには使わせない]
//              [fallback_reserve_nodes: 退避先のために残す計算量（node_limit以下）。主Strategyには使わせない],
//   補足: [予約は試行順が2つ以上のときだけ、先頭のStrategyの予算から差し引く]
// }
struct BudgetContract {
    std::optional<std::int64_t> time_ms;
    std::optional<std::uint64_t> node_limit;
    const std::atomic<bool>* cancel = nullptr;
    std::optional<std::int64_t> fallback_reserve_ms;
    std::optional<std::uint64_t> fallback_reserve_nodes;
};

// {
//   責務: [validate_budget: BudgetContract の値が契約に合うかを検査する],
//   処理: [1: time_ms が負なら拒否する] [2: node_limit が0なら拒否する] [3: 退避予約が負、または予算を超えるなら拒否する],
//   引数: [budget: 検査する予算],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [不正ならstd::invalid_argument]
// }
void validate_budget(const BudgetContract& budget);

// {
//   責務: [validate_context: DecisionContext の値が決定の前提を満たすかを検査する],
//   処理: [1: 合法手が0なら拒否する] [2: confidence が非有限または0から1の範囲外なら拒否する] [3: 残り時間が負なら拒否する] [4: 残り計算量が0なら拒否する],
//   引数: [ctx: 検査する文脈],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [不正ならstd::invalid_argument]
// }
void validate_context(const DecisionContext& ctx);

// {
//   責務: [limit_by_context: 1手の予算を、対局全体の残りの値で切り詰める],
//   処理: [1: 時間は予算と残り時間の小さい方とする] [2: 計算量は予算と残り計算量の小さい方とする] [3: キャンセルフラグは予算のものを引き継ぐ],
//   引数: [ctx: 文脈（検査済みであること）] [budget: 1手の予算]
//   戻り値: [limited: 切り詰めた予算],
//   副作用: [なし],
//   エラー: [なし]
// }
[[nodiscard]] BudgetContract limit_by_context(const DecisionContext& ctx, const BudgetContract& budget);

// {
//   責務: [StopReason: Strategyを止めるべき理由の種別],
//   値: [None: 止めなくてよい] [Cancelled: キャンセル要求があった] [TimeExceeded: 時間予算に達した] [NodeLimitExceeded: 計算量の上限に達した]
// }
enum class StopReason { None, Cancelled, TimeExceeded, NodeLimitExceeded };

// {
//   責務: [BudgetMeter: Strategyの実行中に、時間・計算量・キャンセルを測って停止を判定する],
//   処理: [1: 生成時に時計を1回読み開始時刻とする] [2: 判定ごとにキャンセル・時間・計算量の順に確かめる] [3: Strategyが使った節点数を加算する],
//   フィールド: [budget_: 予算] [clock_: 時計] [start_ms_: 開始時刻] [nodes_used_: 使った節点数],
//   副作用: [時計を読む],
//   エラー: [なし]
// }
class BudgetMeter {
  public:
    // {
    //   責務: [BudgetMeter: 予算と時計を受け取り、開始時刻を記録する],
    //   処理: [1: 予算を保持する] [2: 時計を1回読んで開始時刻とする],
    //   引数: [budget: 検査済みの予算] [clock: 時計],
    //   戻り値: [なし],
    //   副作用: [時計を読む],
    //   エラー: [なし]
    // }
    BudgetMeter(const BudgetContract& budget, MillisecondClock clock);

    // {
    //   責務: [reason: 現時点で止めるべき理由を返す],
    //   処理: [1: キャンセル要求があればCancelledを返す] [2: 経過が時間予算以上ならTimeExceededを返す] [3: 節点数が上限以上ならNodeLimitExceededを返す] [4: それ以外はNoneを返す],
    //   引数: [なし],
    //   戻り値: [reason: 停止理由]
    //   副作用: [時計を読む],
    //   エラー: [なし]
    // }
    [[nodiscard]] StopReason reason() const;

    // {
    //   責務: [should_stop: 今止めるべきかを返す],
    //   処理: [1: reason が None 以外なら true を返す],
    //   引数: [なし],
    //   戻り値: [stop: 止めるならtrue],
    //   副作用: [時計を読む],
    //   エラー: [なし]
    // }
    [[nodiscard]] bool should_stop() const;

    // {
    //   責務: [add_nodes: Strategyが使った節点数や推論回数を加算する],
    //   処理: [1: 節点数に加算する] [2: 加算後の値は飽和して桁あふれしない],
    //   引数: [count: 加算する数],
    //   戻り値: [なし],
    //   副作用: [節点数を更新する],
    //   エラー: [なし]
    // }
    void add_nodes(std::uint64_t count);

    // {
    //   責務: [nodes_used: これまでに加算された節点数を返す],
    //   引数: [なし],
    //   戻り値: [nodes: 節点数],
    //   副作用: [なし],
    //   エラー: [なし]
    // }
    [[nodiscard]] std::uint64_t nodes_used() const;

    // {
    //   責務: [elapsed_ms: 開始からの経過時間を返す],
    //   処理: [1: 時計を読む] [2: 開始時刻より前なら0とする],
    //   引数: [なし],
    //   戻り値: [elapsed: 経過ミリ秒],
    //   副作用: [時計を読む],
    //   エラー: [なし]
    // }
    [[nodiscard]] std::int64_t elapsed_ms() const;

  private:
    BudgetContract budget_;
    MillisecondClock clock_;
    std::int64_t start_ms_ = 0;
    std::uint64_t nodes_used_ = 0;
};

// {
//   責務: [StrategyResult: Strategyが返す1手の結果。手を決められなかった場合は手が無い],
//   フィールド: [move_index: 選んだ合法手の番号（0からlegal_move_count-1）。決められなければ nullopt]
//              [confidence: Strategyが自己申告する確信度（0以上1以下。無ければ nullopt）]
// }
struct StrategyResult {
    std::optional<std::uint32_t> move_index;
    std::optional<double> confidence;
};

// {
//   責務: [Strategy: 局面から1手を選ぶ交換可能な探索・評価方式の共通インターフェース],
//   処理: [1: 予算の範囲で手を選ぶ] [2: 停止要求を受けたら途中の結果を返して止める],
//   補足: [#208 の共通 Strategy 契約が定まった時点で、この型を置き換える]
// }
class Strategy {
  public:
    // {
    //   責務: [~Strategy: 派生クラスを基底ポインタ経由で安全に破棄する],
    //   副作用: [なし],
    //   エラー: [なし]
    // }
    virtual ~Strategy() = default;

    // {
    //   責務: [name: Strategyの識別名を返す。登録と設定の参照に使う],
    //   引数: [なし],
    //   戻り値: [name: 識別名（空でない）],
    //   副作用: [なし],
    //   エラー: [なし]
    // }
    [[nodiscard]] virtual std::string name() const = 0;

    // {
    //   責務: [select: 局面から1手を選ぶ],
    //   処理: [1: 予算の停止判定を定期的に呼ぶ] [2: 使った節点数を meter に加算する] [3: 手と確信度を返す],
    //   引数: [ctx: 検査済みの文脈] [meter: 予算と停止判定]
    //   戻り値: [result: 選んだ手と確信度],
    //   副作用: [meter の節点数を更新する],
    //   エラー: [例外は呼び出し側が失敗として扱う]
    // }
    [[nodiscard]] virtual StrategyResult select(const DecisionContext& ctx, BudgetMeter& meter) = 0;
};

// {
//   責務: [AttemptStatus: 1つのStrategyの試行の結果の種別],
//   値: [Completed: 手を決めた] [BudgetExceeded: 時間または計算量の予算で止まった] [Cancelled: キャンセル要求で止まった] [Failed: 手が無い、範囲外、または例外]
// }
enum class AttemptStatus { Completed, BudgetExceeded, Cancelled, Failed };

// {
//   責務: [Attempt: 1つのStrategyを試した記録。診断と再現のために残す],
//   フィールド: [strategy: Strategyの識別名] [status: 試行の結果] [nodes_used: 使った節点数] [elapsed_ms: 経過ミリ秒] [detail: 失敗の理由（無ければ空）]
// }
struct Attempt {
    std::string strategy;
    AttemptStatus status = AttemptStatus::Failed;
    std::uint64_t nodes_used = 0;
    std::int64_t elapsed_ms = 0;
    std::string detail;
};

// {
//   責務: [Decision: 着手決定の結果。全てのStrategyが失敗した時は手が無い],
//   フィールド: [move_index: 選んだ合法手の番号（無ければ nullopt）] [strategy: 手を決めたStrategyの名前（無ければ空）]
//              [confidence: 手を決めたStrategyの確信度] [used_fallback: 先頭以外のStrategyが決めたならtrue]
//              [attempts: 試した順の記録] [total_nodes: 全試行の節点数合計] [total_elapsed_ms: 全体の経過ミリ秒]
// }
struct Decision {
    std::optional<std::uint32_t> move_index;
    std::string strategy;
    std::optional<double> confidence;
    bool used_fallback = false;
    std::vector<Attempt> attempts;
    std::uint64_t total_nodes = 0;
    std::int64_t total_elapsed_ms = 0;
};

// {
//   責務: [RouteRule: 確信度がbelow未満のときに使うStrategyを定める規則],
//   フィールド: [below: 上限（0より大きく1以下。規則は昇順に並べる）] [strategy: 使うStrategyの名前]
// }
struct RouteRule {
    double below = 1.0;
    std::string strategy;
};

// {
//   責務: [RouterConfig: 確信度による振り分け規則と、共通の退避順を保持する],
//   フィールド: [rules: 昇順の規則の列（空でない）。どの規則にも当たらない確信度は最後の規則を使う]
//              [unknown_strategy: 確信度が未知の時に使うStrategy]
//              [fallbacks: 主Strategyが失敗した時の退避順（主と同じ名前は除く）]
// }
struct RouterConfig {
    std::vector<RouteRule> rules;
    std::string unknown_strategy;
    std::vector<std::string> fallbacks;
};

// {
//   責務: [ConfidenceRouter: 確信度に応じて主Strategyを選び、退避順と合わせて試行の順序を作る],
//   処理: [1: 生成時に規則を検査する] [2: 確信度が未知なら unknown_strategy を選ぶ] [3: 確信度が規則の上限未満の最初の規則を選ぶ] [4: 退避順を後ろに付ける],
//   フィールド: [config_: 規則と退避順]
// }
class ConfidenceRouter {
  public:
    // {
    //   責務: [ConfidenceRouter: 規則を検査して保持する],
    //   処理: [1: 規則が空なら拒否する] [2: below が0より大きく1以下で昇順かを検査する] [3: 名前が空なら拒否する],
    //   引数: [config: 振り分け規則],
    //   戻り値: [なし],
    //   副作用: [なし],
    //   エラー: [不正ならstd::invalid_argument]
    // }
    explicit ConfidenceRouter(RouterConfig config);

    // {
    //   責務: [plan: 文脈に応じた試行の順序（主Strategyと退避順）を返す],
    //   処理: [1: 文脈を検査する] [2: 主Strategyを規則で選ぶ] [3: 退避順のうち主と違うものを後ろに付ける],
    //   引数: [ctx: 検査前の文脈],
    //   戻り値: [order: Strategy名の列（先頭が主）],
    //   副作用: [なし],
    //   エラー: [文脈が不正ならstd::invalid_argument]
    // }
    [[nodiscard]] std::vector<std::string> plan(const DecisionContext& ctx) const;

    // {
    //   責務: [config: 保持している規則を返す],
    //   引数: [なし],
    //   戻り値: [config: 規則と退避順],
    //   副作用: [なし],
    //   エラー: [なし]
    // }
    [[nodiscard]] const RouterConfig& config() const;

  private:
    RouterConfig config_;
};

// {
//   責務: [ComputeOrchestrator: 登録済みStrategyを試行順に実行し、予算とキャンセルに従って最初に手を決めたものを採用する],
//   処理: [1: 試行順の名前を検査する] [2: 文脈と予算を切り詰める] [3: 残りの予算で順に試す] [4: 予算超過・キャンセル・失敗なら次へ退避する],
//   フィールド: [strategies_: 名前から Strategy への登録] [clock_: 時計]
// }
class ComputeOrchestrator {
  public:
    // {
    //   責務: [ComputeOrchestrator: 時計を保持する],
    //   処理: [1: 時計を保持する],
    //   引数: [clock: 時計],
    //   戻り値: [なし],
    //   副作用: [なし],
    //   エラー: [なし]
    // }
    explicit ComputeOrchestrator(MillisecondClock clock);

    // {
    //   責務: [register_strategy: 名前付きのStrategyを登録する],
    //   処理: [1: 空の指定を拒否する] [2: 同じ名前の再登録を拒否する] [3: 登録する],
    //   引数: [strategy: 登録するStrategy（所有権を渡す）],
    //   戻り値: [なし],
    //   副作用: [登録簿を更新する],
    //   エラー: [nullや同名の登録はstd::invalid_argument]
    // }
    void register_strategy(std::unique_ptr<Strategy> strategy);

    // {
    //   責務: [has: 指定の名前のStrategyが登録済みかを返す],
    //   引数: [name: Strategy名],
    //   戻り値: [registered: 登録済みならtrue],
    //   副作用: [なし],
    //   エラー: [なし]
    // }
    [[nodiscard]] bool has(const std::string& name) const;

    // {
    //   責務: [run: 試行順に Strategy を実行し、最初に手を決めたものを採用する],
    //   処理: [1: 文脈と予算を検査する] [2: 試行順の名前が全て登録済みか検査する] [3: 予算を文脈で切り詰める] [4: 各Strategyを残りの予算で実行し、結果を記録する] [5: 完了したら採用して返す] [6: 全て失敗したら手の無い結果を返す],
    //   引数: [ctx: 文脈] [budget: 1手の予算] [order: 試行順のStrategy名（空でない）],
    //   戻り値: [decision: 着手決定の結果と試行の記録],
    //   副作用: [Strategyを実行し、時計を読む],
    //   エラー: [不正な文脈・予算・空の試行順・未登録の名前はstd::invalid_argument]
    //   補足: [全て失敗した時は手を返さない。呼び出し側が合法な既定手を選ぶ]
    // }
    [[nodiscard]] Decision run(const DecisionContext& ctx, const BudgetContract& budget,
                               const std::vector<std::string>& order);

  private:
    MillisecondClock clock_;
    std::map<std::string, std::unique_ptr<Strategy>> strategies_;
};

} // namespace kadoka::decision_router
