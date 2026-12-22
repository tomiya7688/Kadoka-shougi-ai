#pragma once

// {
//   責務: [まだない世界（#301）の世界モデル計画の段階1として、有限horizonの想像探索・予算・取消・根手選択・設定調整の入口を純粋ロジックで提供する],
//   依存: [標準ライブラリのみ]
// }

#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace kadoka::world_model_planning {

// {
//   責務: [StopReason: 計画が止まった理由を表す],
//   補足: [completed_horizon以外の理由で根手が無い場合は move が nullopt になる。途中で止まった場合は直前に完了した深さの結果を返す]
// }
enum class StopReason {
    completed_horizon,
    budget_exhausted,
    canceled,
    no_candidates,
    terminal_root,
};

// {
//   責務: [Transition: 1手の想像遷移の結果（次状態・報酬・終局）を保持する],
//   フィールド: [next_state: 次の状態ID] [reward: 着手側から見た即時報酬（有限）] [terminal: 次の状態が終局かどうか（PlanningModel::is_terminalと一致する必要がある）]
// }
struct Transition {
    int next_state;
    double reward;
    bool terminal;
};

// {
//   責務: [PlanningModel: 想像探索に使う状態・着手・評価の境界を表す交換可能なI/F（段階1ではfixtureが実装する）],
//   補足: [根手の合法性は外部ルール（#217）が決める。根以外の着手はこのI/Fの moves が推定として与える]
// }
class PlanningModel {
  public:
    // {
    //   責務: [~PlanningModel: 派生クラスを基底ポインタ経由で安全に破棄する],
    //   副作用: [なし]
    // }
    virtual ~PlanningModel() = default;

    // {
    //   責務: [moves: 状態の着手候補（推定の合法手）を返す],
    //   引数: [state: 状態ID],
    //   戻り値: [moves: 着手IDの列。空なら展開しない]
    // }
    [[nodiscard]] virtual std::vector<int> moves(int state) const = 0;

    // {
    //   責務: [step: 状態に着手した結果の遷移を返す],
    //   引数: [state: 状態ID] [move: 着手ID],
    //   戻り値: [transition: 次状態・報酬・終局]
    // }
    [[nodiscard]] virtual Transition step(int state, int move) const = 0;

    // {
    //   責務: [is_terminal: 状態が終局かを返す],
    //   引数: [state: 状態ID],
    //   戻り値: [terminal: 終局ならtrue]
    // }
    [[nodiscard]] virtual bool is_terminal(int state) const = 0;

    // {
    //   責務: [terminal_value: 終局状態を手番側から見た値（有限）を返す],
    //   引数: [state: 終局の状態ID],
    //   戻り値: [value: 手番側から見た値]
    // }
    [[nodiscard]] virtual double terminal_value(int state) const = 0;

    // {
    //   責務: [leaf_value: 深さ上限に達した状態を手番側から見た評価（有限）を返す],
    //   引数: [state: 状態ID],
    //   戻り値: [value: 手番側から見た評価]
    // }
    [[nodiscard]] virtual double leaf_value(int state) const = 0;
};

// {
//   責務: [PlanningBudget: 想像探索の上限（unroll長と節点数）を保持する],
//   フィールド: [max_horizon: 反復深化の最大深さ（1以上）] [max_nodes: 評価する節点数の上限（1以上）]
// }
struct PlanningBudget {
    std::size_t max_horizon;
    std::size_t max_nodes;
};

// {
//   責務: [PlanRequest: 1回の計画の入力（根状態・合法根手・予算・seed・版・取消判定）を保持する],
//   フィールド: [root_state: 根の状態ID] [root_moves: 外部ルール由来の合法根手（重複不可）] [budget: 予算] [seed: 同点の決定に使う乱数seed] [version: 計画器の版の表示名] [is_canceled: 取消判定（空なら取消なし）]
// }
struct PlanRequest {
    int root_state;
    std::vector<int> root_moves;
    PlanningBudget budget;
    std::uint64_t seed;
    std::string version;
    std::function<bool()> is_canceled;
};

// {
//   責務: [RootScore: 完了した深さで得られた根手ごとの値を保持する],
//   フィールド: [move: 根手ID] [value: 手番側から見た想像値]
// }
struct RootScore {
    int move;
    double value;
};

// {
//   責務: [PlanTrace: 計画の固有trace（完了深さ・節点数・seed・版・根手ごとの値）を保持する],
//   フィールド: [completed_depth: 完了した深さ] [nodes: 評価した節点数] [seed: 入力のseed] [version: 入力の版] [root_scores: 完了した最後の深さの根手ごとの値]
// }
struct PlanTrace {
    std::uint32_t completed_depth;
    std::size_t nodes;
    std::uint64_t seed;
    std::string version;
    std::vector<RootScore> root_scores;
};

// {
//   責務: [PlanResult: 計画の結果（着手・値・停止理由・trace）を保持する],
//   フィールド: [move: 選んだ根手（候補が無い・根が未完了なら nullopt）] [value: 選んだ根手の想像値（moveがnulloptなら nullopt）] [stop_reason: 停止理由] [trace: 固有trace]
// }
struct PlanResult {
    std::optional<int> move;
    std::optional<double> value;
    StopReason stop_reason;
    PlanTrace trace;
};

// {
//   責務: [plan: Orchestratorの段階1として、入力を検証し、反復深化の負のミニマックス探索で根手を選ぶ],
//   処理: [1: 予算と根手の重複を検証する] [2: 根手が無ければ停止する] [3: 根が終局なら停止する] [4: 深さ1から予算内で反復深化する] [5: 途中で予算・取消に当たれば直前に完了した深さの結果を使う] [6: 最善値の根手を同点はseedで決める],
//   引数: [model: 想像に使う世界モデル] [request: 計画の入力],
//   戻り値: [result: 選んだ根手・値・停止理由・trace],
//   副作用: [なし（modelとrequestを読むだけ。is_canceled は呼ばれる）],
//   エラー: [予算が0・根手が重複・非有限の報酬や評価・終局判定の不一致はstd::invalid_argument]
// }
PlanResult plan(const PlanningModel& model, const PlanRequest& request);

// {
//   責務: [PlanningSettings: 調整対象の探索設定（unroll長と節点数）を保持する],
//   フィールド: [max_horizon: unroll長] [max_nodes: 節点数の上限]
// }
struct PlanningSettings {
    std::size_t max_horizon;
    std::size_t max_nodes;
};

// {
//   責務: [TuningBounds: 調整で動かせる範囲を保持する],
//   フィールド: [min_horizon] [max_horizon] [min_nodes] [max_nodes]（いずれも min <= max）
// }
struct TuningBounds {
    std::size_t min_horizon;
    std::size_t max_horizon;
    std::size_t min_nodes;
    std::size_t max_nodes;
};

// {
//   責務: [AdoptionPolicy: 試行設定を採用するかの判定条件（最小対局数と不感帯）を保持する],
//   フィールド: [min_games: 判定に必要な最小対局数] [dead_zone: 勝率差の不感帯（0以上1未満）]
// }
struct AdoptionPolicy {
    std::size_t min_games;
    double dead_zone;
};

// {
//   責務: [LeagueSignal: リーグ対局から得た試行と現行の差を保持する],
//   フィールド: [win_rate_delta: 試行の勝率から現行の勝率を引いた差（-1以上1以下）] [games: 対局数]
// }
struct LeagueSignal {
    double win_rate_delta;
    std::size_t games;
};

// {
//   責務: [AdoptionReason: 採用・不採用の理由を表す],
//   補足: [adopted以外は現行設定を保つ]
// }
enum class AdoptionReason {
    adopted,
    insufficient_games,
    within_dead_zone,
    regressed,
};

// {
//   責務: [AdoptionDecision: 採用判定の結果を保持する],
//   フィールド: [adopt: 試行を採用するか] [reason: 理由]
// }
struct AdoptionDecision {
    bool adopt;
    AdoptionReason reason;
};

// {
//   責務: [standard_settings: Standard構成の初期設定を返す。リーグ対局で update_settings が繰り返し更新する],
//   戻り値: [settings: unroll長5（#301 の比較初期値）・節点数4096（#301 の初期値。実測で更新する）]
// }
PlanningSettings standard_settings();

// {
//   責務: [standard_bounds: Standard構成の調整範囲を返す],
//   戻り値: [bounds: unroll長1から8・節点数256から65536（#301 の初期範囲。実測で更新する）]
// }
TuningBounds standard_bounds();

// {
//   責務: [standard_policy: Standard構成の採用条件を返す],
//   戻り値: [policy: 最小200対局・不感帯0.02（#301 の初期値。実測で更新する）]
// }
AdoptionPolicy standard_policy();

// {
//   責務: [propose_trial: 現行設定から seed で決まる方向に1段動かした試行設定を作る],
//   処理: [1: 範囲を検証する] [2: seedの下位ビットでunroll長の±1と節点数の×2・÷2を決める] [3: 範囲内に丸める],
//   引数: [current: 現行設定] [bounds: 調整範囲] [seed: 試行の方向を決める乱数seed],
//   戻り値: [trial: 試行設定（同じ入力からは同じ結果）],
//   エラー: [現行設定が範囲外、または範囲が不正ならstd::invalid_argument]
// }
PlanningSettings propose_trial(const PlanningSettings& current, const TuningBounds& bounds, std::uint64_t seed);

// {
//   責務: [decide_adoption: 試行と現行の勝率差から採用するかを判定する],
//   処理: [1: 対局数が最小未満なら保持する] [2: 差が不感帯以内なら保持する] [3: 差が負なら保持する] [4: 正の差なら採用する],
//   引数: [signal: リーグ対局の結果] [policy: 採用条件],
//   戻り値: [decision: 採用の可否と理由],
//   エラー: [勝率差が範囲外・非有限、または不感帯が範囲外ならstd::invalid_argument]
// }
AdoptionDecision decide_adoption(const LeagueSignal& signal, const AdoptionPolicy& policy);

// {
//   責務: [update_settings: 判定結果に従って次の設定（採用なら試行、それ以外は現行）を返す],
//   引数: [current: 現行設定] [trial: 試行設定] [signal: リーグ対局の結果] [policy: 採用条件],
//   戻り値: [next: 次の設定],
//   エラー: [decide_adoptionと同じ]
// }
PlanningSettings update_settings(const PlanningSettings& current, const PlanningSettings& trial,
                                 const LeagueSignal& signal, const AdoptionPolicy& policy);

} // namespace kadoka::world_model_planning
