#pragma once

// {
//   責務: [かたいやつ（Katai）の着手選択を提供する。合法手ごとに応手の危険度を測り、危険手を除いて安全な手を選び、全手が危険なら least-bad の手を返す],
//   依存: [kadoka_shogi_core（合法手・局面遷移）] [kadoka_shogi_alpha_beta（評価関数・通常値の探索）] [kadoka_shogi_risk_search（最悪・CVaR）] [kadoka_shogi_score_fusion（加重統合）] [kadoka_shogi_move_selector（argmax・near-best 抽選）]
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
//   責務: [SelectionMode: 安全な手の中から1手を選ぶ方式を表す],
//   値: [fused: 統合スコアの最大（従来の単純な比較）] [lexicographic: 負けにくさ → 勝ち変換 → 相手の判断圧力 → 通常値の順に、同程度の幅（lex_epsilon）で絞る（#379）]
// }
enum class SelectionMode { fused, lexicographic };

// {
//   責務: [KataiConfig: かたいやつの選択設定を保持する。既定値は再現性のため固定],
//   フィールド: [depth: 通常値の探索の深さ（1以上。既定2）] [node_limit: 通常値の探索ノード上限（1以上）]
//              [cvar_alpha: 空なら最悪ケース。値があれば CVaR の悪い側の割合（0より大きく1以下）]
//              [normal_weight: 通常値の統合重み（0以上の有限値。既定0）]
//              [unsafe_loss: 根の評価から、これを超えて悪化する手を危険手とする閾値（0以上の有限値）。仮の値 #200]
//              [score_scale: 統合前に評価値を割る尺度（正の有限値）]
//              [selection_mode: 安全な手の選び方（既定 lexicographic）]
//              [lex_epsilon: 同程度とみなす評価の幅（0以上の有限値）。仮の値 #379（実測で定める）]
//              [random_seed: 空なら抽選なし。値があれば同程度の手から seed で決まる抽選をする（#200）]
//              [random_threshold: 抽選で近似とみなす統合スコアの差（0以上の有限値）。仮の値 #200]
//              [random_rate: 抽選で散らす確率（0以上1以下）],
//   補足: [乱数は局面ごとに seed から作り直すので、同じ局面と設定なら同じ手になる]
// }
struct KataiConfig {
    int depth = 2;
    std::int64_t node_limit = 100000;
    std::optional<double> cvar_alpha{};
    double normal_weight = 0.0;
    double unsafe_loss = 300.0; // 仮の値 #200（#15 の BadMoveEvaluator の判定で置き換える）
    double score_scale = 100.0;
    SelectionMode selection_mode = SelectionMode::lexicographic;
    double lex_epsilon = 50.0; // 仮の値 #379（実測で「同程度」の幅を定める）
    std::optional<std::uint64_t> random_seed{};
    double random_threshold = 0.5; // 仮の値 #200（統合スコアの単位）
    double random_rate = 1.0;
    bool detect_forced_win = true; // 勝ち変換（相手の全応手に、詰ませる手があるか）を探す。既定は有効
    int win_search_depth =
        2; // 勝ち変換で探す手数（自分の手の数。2 は詰み2手。既定2）
    std::int64_t win_search_budget = 20000; // 勝ち変換の探索ノード予算（1以上）。仮の値 #200。超えたら未検出として報告
};

// {
//   責務: [CandidateReport: 合法手1つ分の判定結果（検査・ログ用）を保持する],
//   フィールド: [move: 合法手] [risk: 応手評価の危険度（根の手番側の視点。大きいほど安全）]
//              [normal: 通常値（根の手番側の視点）] [proof_win: 相手に応手が無い、または探索で詰みを確かめた手か]
//              [unsafe: 危険手か] [fused: 統合後のスコア]
//              [pressure: 相手の応手のうち、相手の最善より lex_epsilon 以上悪い応手の数（相手に正確な判断を求める量）]
// }
struct CandidateReport {
    shogi::Move move{};
    double risk = 0.0;
    double normal = 0.0;
    bool proof_win = false;
    bool unsafe = false;
    double fused = 0.0;
    std::size_t pressure = 0;
    bool forced_win = false; // 強制勝ち（証明勝ち、または相手の全応手の後に詰ませる手がある）
    bool win_budget_exceeded = false; // 勝ち変換の探索が予算を超え、強制勝ちが未検出の手（#200）
};

// {
//   責務: [KataiDecision: 着手選択の結果（手・理由・候補の報告）を保持する],
//   フィールド: [move: 選んだ手（合法手が無い局面では空）] [reason: 理由。proof_win / only_move / safe / least_bad / no_legal_move]
//              [candidates: 合法手ごとの報告（合法手の生成順。only_move では空）] [safe_count: 危険手でない手の数]
// }
struct KataiDecision {
    std::optional<shogi::Move> move{};
    std::string reason;
    std::vector<CandidateReport> candidates;
    std::size_t safe_count = 0;
};

// {
//   責務: [validate_config: 設定値が範囲内か確かめる],
//   処理: [1: 深さ・ノード上限・尺度が正か確かめる] [2: CVaR の割合が0より大きく1以下か確かめる] [3: 重み・閾値・幅・確率が範囲内か確かめる],
//   引数: [config: 確かめる設定],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [範囲外・非有限なら std::invalid_argument]
// }
void validate_config(const KataiConfig& config);

// {
//   責務: [choose_move: 局面で、かたいやつの手を選ぶ],
//   処理: [1: 設定を検証する] [2: 合法手が無ければ no_legal_move を返す] [3: 合法手が1つなら only_move を返す]
//         [4: 各合法手の危険度・通常値・判断圧力を求める] [5: 証明勝ちの手があれば proof_win を返す]
//         [6: 危険度と通常値を統合し、根の評価から unsafe_loss を超えて悪化する手を危険手とする]
//         [7: 安全な手が無ければ least_bad を返す] [8: 安全な手を selection_mode に従って絞り、必要なら seed の抽選で1手にする],
//   引数: [position: 局面（変更しない）] [evaluator: 評価関数] [config: 選択の設定],
//   戻り値: [decision: 選んだ手・理由・候補の報告],
//   副作用: [なし],
//   エラー: [設定が不正なら std::invalid_argument]
// }
[[nodiscard]] KataiDecision choose_move(const shogi::Position& position, const alpha_beta::Evaluator& evaluator,
                                        const KataiConfig& config);

} // namespace kadoka::katai
