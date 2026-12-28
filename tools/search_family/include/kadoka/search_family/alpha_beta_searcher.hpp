#pragma once

// {
//   責務: [AlphaBetaSearcher: 反復深化のαβ探索を Searcher v1 の契約で包み、停止理由と完了率を報告する],
//   依存: [kadoka_shogi_alpha_beta] [kadoka_shogi_core] [search_family（searcher.hpp）]
// }

#include "kadoka/alpha_beta/alpha_beta_search.hpp"
#include "kadoka/position.hpp"
#include "kadoka/search_family/searcher.hpp"
#include "kadoka/types.hpp"

#include <string>

namespace kadoka::search_family {

// {
//   責務: [AlphaBetaSearcher: 評価関数を受け取り、共通設定で αβ 探索を行う Searcher v1 の実装],
//   処理: [1: 共通設定を検査する] [2: αβ探索の設定へ写す] [3: 結果と停止理由を共通の報告に詰め替える],
//   フィールド: [search_: 内部の αβ 探索器（評価関数を参照する）]
//   補足: [confidence は空のまま返す（v1 では校正していない）]
// }
class AlphaBetaSearcher final : public Searcher<shogi::Position, shogi::Move> {
  public:
    // {
    //   責務: [AlphaBetaSearcher: 評価関数を参照して探索器を作る],
    //   引数: [evaluator: 葉の評価に使う評価関数（探索器の寿命の間は生存していること）],
    //   戻り値: [searcher: 作った探索器],
    //   副作用: [なし],
    //   エラー: [なし]
    // }
    explicit AlphaBetaSearcher(const alpha_beta::Evaluator& evaluator);

    // {
    //   責務: [family: Alpha-Beta の方式を返す],
    //   戻り値: [family: SearchFamily::AlphaBeta],
    //   副作用: [なし],
    //   エラー: [なし]
    // }
    [[nodiscard]] SearchFamily family() const override;

    // {
    //   責務: [name: 表示名を返す],
    //   戻り値: [name: "alpha_beta"],
    //   副作用: [なし],
    //   エラー: [なし]
    // }
    [[nodiscard]] std::string name() const override;

    // {
    //   責務: [search: 局面をαβ探索し、指す手・評価値・停止理由を報告する],
    //   処理: [1: validate_settings で値域を検査する] [2: family が AlphaBeta か確かめる] [3: 予算を SearchOptions に写して探索する] [4: 停止理由を決める],
    //   引数: [root: 探索する局面（変更しない）] [settings: 共通設定（family は AlphaBeta）],
    //   戻り値: [report: 探索の結果],
    //   副作用: [なし],
    //   エラー: [family が AlphaBeta でない、または値域外なら invalid_argument]
    // }
    [[nodiscard]] SearchReport<shogi::Move> search(const shogi::Position& root,
                                                   const SearchSettings& settings) const override;

    // {
    //   責務: [search_timed: 時間予算モードで探索し、共通の報告に詰め替える],
    //   処理: [1: AlphaBetaSearch::search_timed で探索する] [2: 止まった理由を StopReason に写す]
    //   [3: completion_ratio を depth_reached / max_depth にする],
    //   引数: [root: 探索する局面（変更しない）] [options: 時間予算の設定（回数の予算の SearchSettings とは別の型）],
    //   戻り値: [report: 探索の結果],
    //   副作用: [時計を読む],
    //   エラー: [options が値域外なら invalid_argument],
    //   補足: [結果は実行時間に依存する。決定性が要る時は search を使う]
    // }
    [[nodiscard]] SearchReport<shogi::Move> search_timed(const shogi::Position& root,
                                                         const alpha_beta::TimeBudgetOptions& options) const;

  private:
    alpha_beta::AlphaBetaSearch search_;
};

} // namespace kadoka::search_family
