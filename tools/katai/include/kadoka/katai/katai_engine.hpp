#pragma once

// {
//   責務: [公式AI「かたいやつ」の Full Engine を定義する。悪手評価・危険探索・Score Fusion・安全手選択を1本のパイプラインに接続する],
//   依存: [kadoka_shogi_core（局面・合法手・Engine）] [kadoka_shogi_risk_search] [kadoka_shogi_score_fusion]
//         [kadoka_shogi_move_selector] [kadoka_katai（BadMoveEvaluator）]
// }

#include "kadoka/engine.hpp"
#include "kadoka/katai/bad_move_evaluator.hpp"
#include "kadoka/position.hpp"

#include <atomic>
#include <chrono>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace kadoka::katai {

using shogi::Engine;
using shogi::Move;
using shogi::Position;
using shogi::SearchLimits;
using shogi::SearchResult;

// {
//   責務: [RiskMode: 応手の評価を集約する危険探索の方式を識別する],
//   値: [WorstCase: 最も悪い応手だけを見る（防御特化の既定）] [Cvar: 悪い側 alpha の割合の平均を見る]
// }
enum class RiskMode { WorstCase, Cvar };

// {
//   責務: [KataiConfig: かたいやつの閾値・危険探索・Fusion の重みを保持する。既定値は仮値（#200）],
//   フィールド: [unsafe_threshold: 危険とみなす融合危険度の境界（[0,1]。#200 の仮値）]
//              [risk_mode: 危険探索の方式] [cvar_alpha: Cvar の悪い側の割合（(0,1]）]
//              [weight_badness / weight_risk / weight_collapse / weight_search: Fusion の成分重み（0以上の有限値）]
//   補足: [重みの合計は正であること]
// }
struct KataiConfig {
    double unsafe_threshold = 0.5; // #200 の仮値
    RiskMode risk_mode = RiskMode::WorstCase;
    double cvar_alpha = 0.5;
    double weight_badness = 0.3;  // #200 の仮値
    double weight_risk = 0.2;     // #200 の仮値
    double weight_collapse = 0.2; // #200 の仮値
    double weight_search = 0.3;   // #200 の仮値
};

// {
//   責務: [MoveAssessment: 合法手1つの評価結果（融合危険度と各成分）を保持する],
//   フィールド: [move: 評価した合法手] [fused_danger: Score Fusion の危険度（[0,1]。小さいほど安全）]
//              [search_danger: 危険探索から求めた素材の悪化量（[0,1]）] [score: 評価器の成分]
//   補足: [analyze の結果として使う。探索の内部状態は持たない]
// }
struct MoveAssessment {
    Move move{};
    double fused_danger = 0.0;
    double search_danger = 0.0;
    BadMoveScore score{};
};

// {
//   責務: [KataiEngine: 合法手を評価し、危険手を除いた安全な手を選ぶ Engine（全手危険なら least-bad を指す）],
//   処理: [1: 合法手を列挙する] [2: BadMoveEvaluator で手ごとの悪手評価を得る] [3: 応手の素材差を危険探索で集約する]
//         [4: 4成分を Score Fusion で1つの危険度にする] [5: select_safest_or_least_bad で手を選ぶ],
//   フィールド: [config_: 閾値・危険探索・重み] [evaluator_: 悪手評価器] [name_: 表示名]
// }
class KataiEngine final : public Engine {
  public:
    // {
    //   責務: [KataiEngine: 設定と評価器を受け取り、かたいやつを作る],
    //   処理: [1: 設定を検証する] [2: 評価器が空でないことを確かめる] [3: 方式ごとの危険探索を用意する],
    //   引数: [config: 閾値・危険探索・重み] [evaluator: 悪手評価器（空でないこと）] [name: 表示名],
    //   戻り値: [engine: 指し手を選べる Engine],
    //   エラー: [std::invalid_argument: 設定が範囲外、評価器が空の場合]
    // }
    KataiEngine(KataiConfig config, std::unique_ptr<BadMoveEvaluator> evaluator, std::string name = "katai");

    // {
    //   責務: [name: Engine の表示名を返す],
    //   戻り値: [name: 表示名]
    // }
    [[nodiscard]] std::string name() const override;

    // {
    //   責務: [search: パイプラインで1手を選ぶ。合法手が無ければ投了を返す],
    //   処理: [1: analyze で全合法手を評価する] [2: 安全候補の最善、無ければ least-bad を選ぶ] [3: 結果に手と点数を入れる],
    //   引数: [position: 現在の局面] [limits: 探索上限（この実装では使わない）],
    //   戻り値: [result: 選んだ手と点数。合法手が無ければ action が Resign],
    //   副作用: [なし]
    // }
    [[nodiscard]] SearchResult search(const Position& position, const SearchLimits& limits) override;

    // {
    //   責務: [analyze: 全合法手の評価結果を合法手の列の順序で返す（テストと説明用）],
    //   処理: [1: 合法手を列挙する] [2: 評価器で悪手評価を得る] [3: 危険探索と Fusion で融合危険度を求める],
    //   引数: [position: 現在の局面],
    //   戻り値: [assessments: 合法手ごとの評価。合法手が無ければ空],
    //   副作用: [なし]
    // }
    [[nodiscard]] std::vector<MoveAssessment> analyze(const Position& position) const;

    // {
    //   責務: [config: 現在の設定を返す（設定の記録に使う）],
    //   戻り値: [config: 設定の写し]
    // }
    [[nodiscard]] const KataiConfig& config() const noexcept;

    // {
    //   責務: [request_cancel: 進行中・次の search の評価を中断するよう要求する（time-control / cancellation）],
    //   処理: [1: 中断フラグを立てる] [2: 合法手の評価ループは次の手の前にフラグを見て止まる],
    //   引数: [なし],
    //   戻り値: [なし],
    //   副作用: [中断フラグを立てる（clear_cancel まで残る）],
    //   エラー: [なし]
    // }
    void request_cancel() noexcept;

    // {
    //   責務: [clear_cancel: 中断フラグを下ろし、次の search を通常どおり全手評価に戻す],
    //   処理: [1: 中断フラグを偽にする],
    //   引数: [なし],
    //   戻り値: [なし],
    //   副作用: [中断フラグを偽にする],
    //   エラー: [なし]
    // }
    void clear_cancel() noexcept;

  private:
    // {
    //   責務: [analyze_limited: 合法手を評価するが、中断要求か期限切れで評価を打ち切る（先頭の1手は必ず評価する）],
    //   処理: [1: 合法手と悪手評価を analyze と同じ手順で得る] [2: 手ごとに中断フラグと期限を見て、超えたら残りを捨てる],
    //   引数: [position: 現在の局面] [deadline: 評価を打ち切る時刻（無ければ打ち切らない）],
    //   戻り値: [assessments: 評価できた合法手の評価（合法手の列の先頭から）。合法手が無ければ空],
    //   副作用: [なし],
    //   エラー: [悪手評価器の契約違反で std::runtime_error]
    // }
    [[nodiscard]] std::vector<MoveAssessment>
    analyze_limited(const Position& position, std::optional<std::chrono::steady_clock::time_point> deadline) const;

    KataiConfig config_;
    std::unique_ptr<BadMoveEvaluator> evaluator_;
    std::string name_;
    std::atomic<bool> cancel_requested_{false}; // 中断要求（request_cancel で立つ）
};

// {
//   責務: [risk_mode_name: 危険探索の方式を記録用の名前にする],
//   引数: [mode: 方式],
//   戻り値: [name: "worst_case" または "cvar"],
//   副作用: [なし],
//   エラー: [なし]
// }
[[nodiscard]] std::string risk_mode_name(RiskMode mode);

} // namespace kadoka::katai
