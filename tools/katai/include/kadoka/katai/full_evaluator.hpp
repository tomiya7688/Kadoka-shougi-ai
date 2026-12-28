#pragma once

// {
//   責務: [かたいやつ Full Engine の評価段。悪手評価器の出力へ、応手探索の危険度と Score Fusion を重ねる],
//   依存: [kadoka_shogi_katai（FullEngineConfig・Risk 変換）] [kadoka_shogi_risk_search] [kadoka_shogi_score_fusion]
// }

#include "kadoka/bad_move/bad_move_evaluator.hpp"
#include "kadoka/katai/full_engine.hpp"
#include "kadoka/risk_search/risk_search_strategy.hpp"
#include "kadoka/score_fusion/score_fusion.hpp"

#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>

namespace kadoka::katai {

// {
//   責務: [KataiFusion: badness・risk・collapse を1つの統合危険度へまとめる。崩壊（詰まされる手）を駒損より常に危険とする],
//   フィールド: [なし],
//   補足: [#199 の Katai 用 Fusion は ScoreFusion として差し替える]
// }
class KataiFusion final : public score_fusion::ScoreFusion {
  public:
    // {
    //   責務: [name: 方式名を返す],
    //   戻り値: [name: "katai_fusion_v1"]
    // }
    [[nodiscard]] std::string name() const override;

    // {
    //   責務: [fuse: 入力順 badness・risk・collapse を統合危険度にする],
    //   処理: [1: badness と risk を重みと信頼度つきで平均する（欠損は平均から除く）]
    //         [2: collapse を c として c + (1 - c) * 上限 * 平均 を返す（c=1 は必ず 1.0）],
    //   引数: [inputs: badness・risk・collapse の順の3件],
    //   戻り値: [score: [0, 1] の統合危険度。badness と risk が両方欠損なら nullopt],
    //   エラー: [件数が3でない、または値が不正な場合は std::invalid_argument]
    // }
    [[nodiscard]] std::optional<double> fuse(std::span<const score_fusion::FusionInput> inputs) const override;
};

// {
//   責務: [FullEngineEvaluator: 元の悪手評価に RiskSearch の応手危険度と Score Fusion を重ね、統合危険度を badness として返す],
//   フィールド: [base_: 元の評価器（#15 の参照実装。#198 の学習評価器も同じ口に入る）] [config_: Full Engine の設定]
//              [strategy_: 応手の集約方式] [fusion_: 統合方式] [should_stop_: 真なら応手探索を打ち切る判定（空なら打ち切らない）],
//   補足: [name() は元の評価器の名前を返すので、select_katai_move と play_katai_game にそのまま渡せる]
// }
class FullEngineEvaluator final : public bad_move::BadMoveEvaluator {
  public:
    // {
    //   責務: [FullEngineEvaluator: 元の評価器と設定から評価段を作る],
    //   引数: [base: 元の評価器（このオブジェクトより長く生存させる）] [config: Full Engine の設定]
    //         [should_stop: 時間切れや中断の判定] [fusion: 差し替える統合方式。null なら KataiFusion],
    //   エラー: [設定が不正な場合は std::invalid_argument]
    // }
    FullEngineEvaluator(const bad_move::BadMoveEvaluator& base, FullEngineConfig config,
                        std::function<bool()> should_stop = {},
                        std::shared_ptr<const score_fusion::ScoreFusion> fusion = nullptr);

    // {
    //   責務: [name: 元の評価器の名前を返す],
    //   戻り値: [name: 評価器名]
    // }
    [[nodiscard]] std::string_view name() const noexcept override;

    // {
    //   責務: [evaluate: 合法手ごとに危険度を統合して返す],
    //   処理: [1: 元の評価器で評価し契約を検査する]
    //         [2: 手ごとに相手の全応手を調べ、駒の収支を RiskSearchStrategy で risk にし、即詰みを collapse にする]
    //         [3: 打ち切り後の手は risk を 1.0 とし、未調査を安全とみなさない]
    //         [4: ScoreFusion の結果を badness にする],
    //   引数: [position: 局面] [legal_moves: 合法手の列],
    //   戻り値: [evaluation: 入力順の評価],
    //   エラー: [評価の契約違反は std::invalid_argument]
    // }
    [[nodiscard]] bad_move::BadMoveEvaluation evaluate(const shogi::Position& position,
                                                       std::span<const Move> legal_moves) const override;

  private:
    const bad_move::BadMoveEvaluator& base_;
    FullEngineConfig config_;
    std::unique_ptr<const risk_search::RiskSearchStrategy> strategy_;
    std::shared_ptr<const score_fusion::ScoreFusion> fusion_;
    std::function<bool()> should_stop_;
};

} // namespace kadoka::katai
