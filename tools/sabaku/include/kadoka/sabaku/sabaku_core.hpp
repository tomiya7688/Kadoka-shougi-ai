#pragma once

// {
//   責務: [砂漠のおてんば姫（#304）段階1の純粋ロジックを提供する。取消・空候補・終局・同点の決定的選択、先後反転したスコアの正規化、リーグ結果からの設定値の自動調整の入口を含む],
//   依存: [標準ライブラリのみ（#217 の SearchRequest / 合法手生成には依存しない）]
// }

#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace kadoka::sabaku {

// {
//   責務: [Side: 手番の先後を表す。First が先手、Second が後手]
// }
enum class Side { First, Second };

// {
//   責務: [StopReason: 選択が止まった理由を表す。Completed 以外は move_id を持たない],
//   補足: [Completed: 着手を選んだ] [Cancelled: 取消要求により中断した] [NoCandidate: 使える候補が無い] [Terminal: 局面が終局している]
// }
enum class StopReason { Completed, Cancelled, NoCandidate, Terminal };

// {
//   責務: [CandidateMove: 1つの候補手と、手番側から見たスコアを保持する],
//   フィールド: [move_id: 呼び出し側の手の識別子] [score: 手番側から見た有限のスコア。無ければ評価なしとして除外する] [legal: 合法手なら true]
// }
struct CandidateMove {
    std::int32_t move_id = 0;
    std::optional<double> score;
    bool legal = true;
};

// {
//   責務: [SelectionRequest: 1回の選択に必要な入力（局面の状態・候補・予算・seed・版・取消判定）を保持する],
//   フィールド: [candidates: 候補手の列] [terminal: 局面が終局していれば true] [side_to_move: 手番]
//              [seed: 同点の決定に使う乱数種] [node_budget: 予算（1以上。段階1では記録のみ）] [version: 仕様版の識別子]
//              [is_cancelled: 取消要求があれば true を返す判定関数（空なら取消なし）]
// }
struct SelectionRequest {
    std::span<const CandidateMove> candidates;
    bool terminal = false;
    Side side_to_move = Side::First;
    std::uint64_t seed = 0;
    std::uint64_t node_budget = 1;
    std::string version = "sabaku_stage1_v1";
    std::function<bool()> is_cancelled;
};

// {
//   責務: [SelectionTrace: 選択結果に付ける固有の追跡情報（停止理由・同点数・検討数・入力の版・seed・予算）を保持する],
//   フィールド: [stop_reason: 停止理由] [tie_count: 最高スコアに並んだ候補数] [considered: 評価済みで合法な候補数]
//              [version: 入力の版] [seed: 入力の seed] [node_budget: 入力の予算]
// }
struct SelectionTrace {
    StopReason stop_reason = StopReason::NoCandidate;
    std::size_t tie_count = 0;
    std::size_t considered = 0;
    std::string version;
    std::uint64_t seed = 0;
    std::uint64_t node_budget = 0;
};

// {
//   責務: [SelectionResult: 選んだ手（無ければ nullopt）と、その最高スコアおよび追跡情報を保持する],
//   フィールド: [move_id: 選んだ手。Completed 以外では nullopt] [best_score: 選んだ手の手番側スコア] [trace: 追跡情報]
// }
struct SelectionResult {
    std::optional<std::int32_t> move_id;
    double best_score = 0.0;
    SelectionTrace trace;
};

// {
//   責務: [select_move: 候補手から1手を決定的に選ぶ。取消・終局・空候補を先に判定し、最高スコアの同点は seed で決める],
//   処理: [1: 入力を検査する] [2: 取消なら Cancelled を返す] [3: 終局なら Terminal を返す]
//         [4: 合法かつスコアありの候補を集める] [5: 候補が無ければ NoCandidate を返す] [6: 最高スコアの候補を集め、seed で1つ選ぶ]
//   引数: [request: 選択の入力]
//   戻り値: [result: 選んだ手と追跡情報]
//   副作用: [is_cancelled を呼ぶ]
//   エラー: [スコアが非有限、予算が0、版が空なら invalid_argument]
// }
[[nodiscard]] SelectionResult select_move(const SelectionRequest& request);

// {
//   責務: [to_absolute_score: 手番側から見たスコアを先手視点へ変換する。後手番なら符号を反転する],
//   処理: [1: スコアが有限か確かめる] [2: 先手なら、そのまま返す] [3: 後手なら符号を反転する],
//   引数: [score: 手番側から見たスコア] [side: 手番],
//   戻り値: [absolute: 先手視点のスコア],
//   副作用: [なし],
//   エラー: [スコアが非有限なら invalid_argument]
// }
[[nodiscard]] double to_absolute_score(double score, Side side);

// {
//   責務: [opposite: 先後を反転した手番を返す],
//   処理: [1: First なら Second を返す] [2: Second なら First を返す],
//   引数: [side: 手番],
//   戻り値: [other: 反対側の手番],
//   副作用: [なし],
//   エラー: [なし]
// }
[[nodiscard]] Side opposite(Side side);

// {
//   責務: [TuningParameter: 自動調整する1つの数値設定（現在値・範囲・1回の更新幅）を保持する],
//   フィールド: [name: 設定名] [value: 現在値] [min_value: 下限] [max_value: 上限] [step: 1回の試行で動かす幅（正の有限値）]
// }
struct TuningParameter {
    std::string name;
    double value = 0.0;
    double min_value = 0.0;
    double max_value = 0.0;
    double step = 0.0;
};

// {
//   責務: [TuningPolicy: リーグ結果から採否を決める基準（最少対局数・採用の余裕）を保持する。既定値は初期値（#304）で、実測の蓄積により更新する],
//   フィールド: [min_games: 判定に必要な最少対局数（初期値 200、#304）] [adopt_margin: 候補勝率（引き分けは0.5）が 0.5 + この値以上のときだけ試行値へ動かす（初期値 0.02、#304）]
// }
struct TuningPolicy {
    std::size_t min_games = 200;
    double adopt_margin = 0.02;
};

// {
//   責務: [AbObservation: 候補側（試行値）と基準側の対局結果の集計を保持する],
//   フィールド: [wins: 候補側の勝数] [losses: 候補側の負数] [draws: 引き分け数]
// }
struct AbObservation {
    std::size_t wins = 0;
    std::size_t losses = 0;
    std::size_t draws = 0;
};

// {
//   責務: [TuningDecision: 1回の自動調整の結果（採用か保留か）を表す],
//   補足: [Adopt: 試行値へ動かした] [Hold: 対局不足・差が小さいため現在値を保つ]
// }
enum class TuningDecision { Adopt, Hold };

// {
//   責務: [TuningUpdate: 自動調整の結果（新しい設定・判定・根拠の対局数と勝率）を保持する],
//   フィールド: [parameter: 更新後の設定] [decision: 採否] [games: 集計した対局数] [candidate_rate: 候補側の勝率（引き分けは0.5）]
// }
struct TuningUpdate {
    TuningParameter parameter;
    TuningDecision decision = TuningDecision::Hold;
    std::size_t games = 0;
    double candidate_rate = 0.5;
};

// {
//   責務: [update_parameter: リーグ対局の集計から、試行値（現在値 + 幅）へ動かすか現在値を保つかを決める。リーグを繰り返すたびに呼ぶことで自動調整する],
//   処理: [1: 設定と基準を検査する] [2: 対局数が最少数に満たなければ Hold] [3: 候補勝率が 0.5 + 余裕以上なら試行値へ動かし、範囲内に収める]
//         [4: それ以外（候補が劣る・差が小さい）は Hold し現在値を保つ]
//   引数: [parameter: 現在の設定] [observation: 対局集計] [policy: 採否の基準]
//   戻り値: [update: 更新後の設定と判定]
//   副作用: [なし（呼び出し側が結果を保存する）]
//   エラー: [範囲・幅・余裕が不正、または対局数が0なら invalid_argument]
// }
[[nodiscard]] TuningUpdate update_parameter(const TuningParameter& parameter, const AbObservation& observation,
                                            const TuningPolicy& policy);

// {
//   責務: [calibrate_policy: 全サイクルの累積 A/B 実測から採否の基準（最少対局数・採用の余裕）を更新する。候補勝率が0.5のときの標準誤差 0.5/√N を採用の余裕とし、その余裕に見合う対局数を最少対局数とする。どちらも境界内に収める（#304）],
//   処理: [1: 現在の基準を検査する] [2: 累積対局数が0なら現在の基準を返す] [3: 余裕を 0.5/√N にし境界に収める]
//         [4: 最少対局数を 0.25/余裕² の四捨五入にし境界に収める],
//   引数: [current: 現在の基準] [cumulative: 全サイクルの累積集計],
//   戻り値: [policy: 更新後の基準],
//   副作用: [なし（呼び出し側が学習状態として保存する）],
//   エラー: [現在の余裕が範囲外、または最少対局数が0なら invalid_argument]
// }
[[nodiscard]] TuningPolicy calibrate_policy(const TuningPolicy& current, const AbObservation& cumulative);

} // namespace kadoka::sabaku
