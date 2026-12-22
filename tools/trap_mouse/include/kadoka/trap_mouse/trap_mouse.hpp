#pragma once

// {
//   責務: [トラップネズミ（#307）の段階1として、強い手の候補から「相手に最も嫌な手」を選ぶ罠の候補生成・評価・安全フィルタ・重み更新の入口を純粋ロジックで提供する],
//   依存: [標準ライブラリのみ]
// }

#include <cstddef>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace kadoka::trap_mouse {

// {
//   責務: [ReplyEvaluation: 相手の1応手について、手番側から見た評価と相手がその応手を指す予測確率を表す],
//   フィールド: [value: 手番側から見た評価（高いほど良い）] [probability: 相手がこの応手を指す予測確率（0以上1以下）]
// }
struct ReplyEvaluation {
    double value = 0.0;
    double probability = 0.0;
};

// {
//   責務: [TrapCandidateInput: 強い手の1候補について、基礎評価・相手の応手分布・安全上の印を表す],
//   フィールド: [move_id: 候補手の識別子] [robust_value: 基礎エンジンの評価（相手が最善で応じた時の値）] [replies: 相手の応手ごとの評価と予測確率（空は終局または応手なし）] [induces_forced_loss: 詰み・必敗を誘発する候補か] [refuted_by_deep_search: 深い探索が明確に否定した罠か]
// }
struct TrapCandidateInput {
    std::string move_id;
    double robust_value = 0.0;
    std::vector<ReplyEvaluation> replies;
    bool induces_forced_loss = false;
    bool refuted_by_deep_search = false;
};

// {
//   責務: [TrapWeights: 罠の評価式と安全フィルタの重み・閾値を保持する。リーグ対局の結果で更新される調整対象],
//   フィールド: [exploit_weight: 信頼度で重み付けした相手利用の利得の係数] [downside_weight: 罠が外れた時の悪化幅の罰則係数] [max_robust_drop: 基準手からの最悪評価の低下の許容上限] [confidence_low: この信頼度未満では罠を取り消す] [confidence_high: この信頼度以上で罠の重みが最大になる]
//   補足: [初期値は段階1の仮の値（#307）。リーグ対局で update_trap_weights により更新する]
// }
struct TrapWeights {
    double exploit_weight = 1.0;  // 仮の値（#307）。リーグ対局の更新対象
    double downside_weight = 1.0; // 仮の値（#307）。リーグ対局の更新対象
    double max_robust_drop = 0.5; // 仮の値（#307）。リーグ対局の更新対象
    double confidence_low = 0.3;  // 仮の値（#307）。リーグ対局の更新対象
    double confidence_high = 0.7; // 仮の値（#307）。リーグ対局の更新対象
};

// {
//   責務: [TrapGenerationConfig: 強い手の集合から罠の候補を絞る条件を保持する],
//   フィールド: [robust_window: 最良の基礎評価からこの幅以内の候補だけを残す] [max_candidates: 残す候補の上限件数]
//   補足: [初期値は段階1の仮の値（#307）]
// }
struct TrapGenerationConfig {
    double robust_window = 0.5;     // 仮の値（#307）
    std::size_t max_candidates = 8; // 仮の値（#307）
};

// {
//   責務: [TrapLeagueStats: リーグ対局から集計した罠の成績。重み更新の入力],
//   フィールド: [sample_count: 罠を採用した対局数] [mean_exploit_gain: 罠を採用した対局の、baseline に対する実現利得の平均] [trap_failure_rate: 罠を採用した対局のうち罠が裏目に出た割合]
// }
struct TrapLeagueStats {
    std::size_t sample_count = 0;
    double mean_exploit_gain = 0.0;
    double trap_failure_rate = 0.0;
};

// {
//   責務: [TrapTuningConfig: 重み更新の刻み幅・目標値・範囲を保持する],
//   フィールド: [learning_rate: 1回の更新での変化の大きさ（重みと閾値の共通）] [min_samples: 更新に必要な最小対局数] [target_exploit_gain: 目標の平均利得] [target_failure_rate: 許容する罠の失敗率] [exploit_weight_min: 相手利用の重みの下限] [exploit_weight_max: 相手利用の重みの上限] [downside_weight_min: 罰則の重みの下限] [downside_weight_max: 罰則の重みの上限] [max_robust_drop_min: 最悪評価の低下の許容上限の下限] [max_robust_drop_max: 最悪評価の低下の許容上限の上限] [confidence_min: 信頼度の閾値の下限] [confidence_max: 信頼度の閾値の上限]
//   補足: [初期値は段階1・2の仮の値（#307）。リーグ対局の成績で更新する]
// }
struct TrapTuningConfig {
    double learning_rate = 0.1;       // 仮の値（#307）
    std::size_t min_samples = 100;    // 仮の値（#307）
    double target_exploit_gain = 0.0; // 仮の値（#307）
    double target_failure_rate = 0.1; // 仮の値（#307）
    double exploit_weight_min = 0.0;  // 仮の値（#307）
    double exploit_weight_max = 4.0;  // 仮の値（#307）
    double downside_weight_min = 0.0; // 仮の値（#307）
    double downside_weight_max = 4.0; // 仮の値（#307）
    double max_robust_drop_min = 0.0; // 仮の値（#307）
    double max_robust_drop_max = 2.0; // 仮の値（#307）
    double confidence_min = 0.0;      // 仮の値（#307）
    double confidence_max = 1.0;      // 仮の値（#307）
};

// {
//   責務: [TrapCandidateScore: 1候補の評価の内訳を表す。選択の理由確認と試験に使う],
//   フィールド: [move_id: 候補手の識別子] [robust_value: 基礎評価] [exploit_gain: 予測分布の期待値と基礎評価の差（終局や応手なしは0）] [worst_value: 応手の中で最も悪い評価（応手なしは基礎評価）] [failure_downside: 基礎評価から最悪評価への悪化幅（0以上）] [utility: 罠の効用] [allowed: 安全フィルタを通過したか]
// }
struct TrapCandidateScore {
    std::string move_id;
    double robust_value = 0.0;
    double exploit_gain = 0.0;
    double worst_value = 0.0;
    double failure_downside = 0.0;
    double utility = 0.0;
    bool allowed = false;
};

// {
//   責務: [TrapDecision: 罠の選択結果。選んだ手・罠を採用したか・baselineへ戻した理由を表す],
//   フィールド: [index: 選んだ候補の添字（候補が全て除外された時は無し）] [is_trap: 相手利用の補正を採用したか] [reason: 選択の理由] [scores: 候補ごとの内訳]
// }
struct TrapDecision {
    std::optional<std::size_t> index;
    bool is_trap = false;
    std::string reason;
    std::vector<TrapCandidateScore> scores;
};

// {
//   責務: [generate_trap_candidates: 基礎評価の最も高い候補から窓内の候補を残し、罠の候補集合を作る],
//   処理: [1: 入力を検証する] [2: 基礎評価の高い順に並べる（同点は元の順）] [3: 最良からの窓内かつ上限件数まで残す],
//   引数: [candidates: 強い手の候補] [config: 候補を絞る条件],
//   戻り値: [candidates: 残した候補（基礎評価の高い順）],
//   副作用: [なし],
//   エラー: [基礎評価・応手評価・確率・窓が不正ならinvalid_argument]
// }
std::vector<TrapCandidateInput> generate_trap_candidates(std::span<const TrapCandidateInput> candidates,
                                                         const TrapGenerationConfig& config);

// {
//   責務: [orient_candidates: 保存時の視点の値を手番側から見た値へ揃える（先後反転）],
//   処理: [1: 入力を検証する] [2: 手番が後手なら基礎評価と応手評価の符号を反転する] [3: 確率と印は変えずに返す],
//   引数: [candidates: 保存時の視点の候補] [mover_is_black: 手番が先手ならtrue],
//   戻り値: [oriented: 手番側から見た候補],
//   副作用: [なし],
//   エラー: [評価が非有限ならinvalid_argument]
// }
std::vector<TrapCandidateInput> orient_candidates(std::span<const TrapCandidateInput> candidates, bool mover_is_black);

// {
//   責務: [select_trap_move: 安全フィルタを通した候補の中から、信頼度で重み付けした効用が最大の手を選ぶ。条件を満たさなければbaselineへ戻す],
//   処理: [1: 入力と信頼度を検証する] [2: 詰み誘発・深い探索で否定された候補を除外する] [3: 基礎評価最大の候補をbaselineとする] [4: 最悪評価の低下が上限を超える候補を除外する] [5: 信頼度が低ければbaselineを選ぶ] [6: 残りの候補で効用を求め最大を選ぶ（同点は先に出た候補）],
//   引数: [candidates: 手番側から見た候補] [model_confidence: 相手予測の信頼度（0以上1以下）] [weights: 罠の重み],
//   戻り値: [decision: 選んだ手と内訳。候補が無い、または全て除外された時は index が無し],
//   副作用: [なし],
//   エラー: [入力の値が不正・重みが不正ならinvalid_argument]
// }
TrapDecision select_trap_move(std::span<const TrapCandidateInput> candidates, double model_confidence,
                              const TrapWeights& weights);

// {
//   責務: [update_trap_weights: リーグ対局の成績から罠の重みと閾値を1回分だけ更新する。対局数が不足なら変えない],
//   処理: [1: 入力を検証する] [2: 対局数が最小値未満なら現在の重みを返す] [3: 利得の不足と失敗率の超過から相手利用と罰則を刻み幅だけ動かす] [4: 失敗率から最悪評価の低下の許容上限と信頼度の閾値を刻み幅だけ動かす] [5: 範囲内に収める],
//   引数: [current: 現在の重み] [stats: リーグ対局の成績] [config: 更新の刻み幅と目標],
//   戻り値: [updated: 更新後の重み],
//   副作用: [なし（新しい値を返す。保存は呼び出し側の責務）],
//   エラー: [非有限の値・範囲外の下限上限・負の刻み幅ならinvalid_argument]
// }
TrapWeights update_trap_weights(const TrapWeights& current, const TrapLeagueStats& stats,
                                const TrapTuningConfig& config);

} // namespace kadoka::trap_mouse
