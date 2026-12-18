#pragma once

// {
//   責務: [かたいやつ（Katai）の着手選択を提供する。合法手ごとに応手の危険度を測り、危険手を除いて安全な手を選び、全手が危険なら least-bad の手を返す],
//   依存: [kadoka_shogi_core（合法手・局面遷移）] [kadoka_shogi_alpha_beta（評価関数・通常値の探索）] [kadoka_shogi_risk_search（最悪・CVaR）] [kadoka_shogi_score_fusion（加重統合）] [kadoka_shogi_move_selector（argmax）]
// }

#include "kadoka/alpha_beta/alpha_beta_search.hpp"
#include "kadoka/position.hpp"
#include "kadoka/types.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace kadoka::katai {

// {
//   責務: [KataiConfig: かたいやつの選択設定を保持する。既定値は再現性のため固定],
//   フィールド: [depth: 通常値の探索の深さ（1以上。既定2）] [node_limit: 通常値の探索ノード上限（1以上）]
//              [cvar_alpha: 空なら最悪ケース。値があれば CVaR の悪い側の割合（0より大きく1以下）]
//              [normal_weight: 通常値の統合重み（0以上の有限値。既定0で危険度のみ。通常値は同点時の順序に使う）]
//              [unsafe_loss: 局面の評価から、この値を超えて悪化する手を危険手とする閾値（0以上の有限値）]
//              [score_scale: 統合前に評価値を割る尺度（正の有限値）],
//   補足: [unsafe_loss は仮の値 #200（#15 の BadMoveEvaluator の badness で置き換える）]
// }
struct KataiConfig {
    int depth = 2;
    std::int64_t node_limit = 100000;
    std::optional<double> cvar_alpha{};
    double normal_weight = 0.0;
    double unsafe_loss = 300.0; // 仮の値 #200（#15 の BadMoveEvaluator の判定で置き換える）
    double score_scale = 100.0;
};

// {
//   責務: [CandidateReport: 合法手1つ分の判定結果（検査・ログ用）を保持する],
//   フィールド: [move: 合法手] [risk: 応手評価の危険度（根の手番側の視点。大きいほど安全）]
//              [normal: 通常値（根の手番側の視点）] [proof_win: 相手に応手が無い、または探索で詰みを確かめた手か]
//              [unsafe: 危険手か] [fused: 統合後のスコア]
// }
struct CandidateReport {
    shogi::Move move{};
    double risk = 0.0;
    double normal = 0.0;
    bool proof_win = false;
    bool unsafe = false;
    double fused = 0.0;
};

// {
//   責務: [KataiDecision: 着手選択の結果（手・理由・候補ごとの報告）を保持する],
//   フィールド: [move: 選んだ手（合法手が無い局面では空）] [reason: 理由。proof_win / only_move / safe / least_bad / no_legal_move]
//              [candidates: 合法手ごとの報告（合法手の生成順）] [safe_count: 危険手でない手の数]
// }
struct KataiDecision {
    std::optional<shogi::Move> move{};
    std::string reason;
    std::vector<CandidateReport> candidates;
    std::size_t safe_count = 0;
};

// {
//   責務: [validate_config: 設定値が範囲内か確かめる],
//   処理: [1: 深さ・ノード上限・尺度が正か確かめる] [2: CVaR の割合が0より大きく1以下か確かめる] [3: 重みと閾値が0以上の有限値か確かめる],
//   引数: [config: 確かめる設定],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [範囲外・非有限なら std::invalid_argument]
// }
void validate_config(const KataiConfig& config);

// {
//   責務: [choose_move: 局面で、かたいやつの手を選ぶ],
//   処理: [1: 設定を検証する] [2: 合法手が無ければ no_legal_move を返す] [3: 合法手が1つなら only_move を返す]
//         [4: 各合法手の応手評価から危険度を求め、通常値を探索で求める] [5: 相手に応手が無い、または通常値が詰みを示す手は proof_win とする]
//         [6: 危険度と通常値を加重統合する] [7: 根の評価から unsafe_loss を超えて悪化する手を危険手とする]
//         [8: 安全な手が無ければ least_bad（全候補の最良）とする] [9: 安全な手の中から、通常値の大きい順に並べて argmax で選ぶ],
//   引数: [position: 局面（変更しない）] [evaluator: 評価関数] [config: 選択の設定],
//   戻り値: [decision: 選んだ手・理由・候補の報告],
//   副作用: [なし],
//   エラー: [設定が不正なら std::invalid_argument]
// }
[[nodiscard]] KataiDecision choose_move(const shogi::Position& position, const alpha_beta::Evaluator& evaluator,
                                        const KataiConfig& config);

} // namespace kadoka::katai
