#pragma once

/* {
  "責務": { "pure_information_gain_engine": "根候補の情報獲得による探索優先度（information_gain_priority）を Core の Engine として動かす adapter と、Registry 登録用の個体情報を提供する" },
  "依存": {
    "kadoka_shogi_core": "合法手生成・局面遷移",
    "kadoka_shogi_alpha_beta": "評価関数の境界（MaterialEvaluator）と詰み点",
    "kadoka_shogi_best_manifest": "競技個体（Participant）と Registry"
  },
  "補足": ["Issue #555 の Engine 部分。League の対局ハーネスと #473 の同予算比較・固有手法の除去 ablation は含まない（後続で扱う）"]
} */

#include "kadoka/best/participant_registry.hpp"
#include "kadoka/engine.hpp"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <string>

namespace kadoka::information_gain {

/* {
  "責務": { "kPureInformationGainSearchId": "Registry ID（個体の識別子）の文字列" },
  "値": "pure_information_gain_search"
} */
inline constexpr const char* kPureInformationGainSearchId = "pure_information_gain_search";

/* {
  "責務": { "PureInformationGainOptions": "情報獲得探索の根手探索の設定を保持する" },
  "フィールド": {
    "max_expansions": "根手の評価回数の上限。既定 64 は暫定値（#555 で同予算比較により確定する）",
    "budget": "根手評価の計算費用の合計上限。根手1回の費用は 1 とする（深さ固定の評価で費用が近いと仮定する。#555）",
    "prior_variance": "未訪問の根手に入れる事前分散。既定 1.0 は暫定値（#555 で確定する）",
    "minimax_depth": "根手の評価に使う固定深さ。既定 2 は Tabu Search（#485）の対照と揃えるため（#555）",
    "default_node_limit": "search の node_limit が無い時の探索ノード数の上限。既定 20000 は Tabu Search（#485）と揃えた暫定値（#555）",
    "uniform_selection": "true なら情報獲得の項を外し、訪問数の少ない根手から評価する除去 ablation。既定 false（本来の手法）。#555 の固有手法除去の比較用であり、同予算比較そのものは #473 の枠で行う"
  },
  "補足": ["既定値は暫定の設定（#555）。変えた時は search_config_hash も変わり、個体 ID が変わる（#555）"]
} */
struct PureInformationGainOptions {
    std::size_t max_expansions = 64;
    double budget = 64.0;
    double prior_variance = 1.0;
    int minimax_depth = 2;
    std::int64_t default_node_limit = 20000;
    bool uniform_selection = false;
};

/* {
  "責務": { "PureInformationGainSearchEngine": "情報獲得探索の根手探索を Core の Engine として動かす。合法手・終局判定は Core に従い、独自の合法手生成をしない" },
  "処理": [
    "合法手を生成し、無ければ終局を示す結果を返す",
    "根手ごとに、事前の平均を静的評価から作り、固定深さ minimax の評価を情報獲得探索で繰り返す",
    "評価が1つも終わらなければ最初の合法手を返す（合法 fallback）"
  ],
  "フィールド": {
    "options_": "探索の設定（構築時に固定）",
    "cancel_requested_": "取消要求の旗。request_cancel で立ち、評価の途中で探索を止める"
  },
  "補足": ["評価器は alpha_beta::MaterialEvaluator に固定する。手番側の視点のスコアを返す"]
} */
class PureInformationGainSearchEngine final : public shogi::Engine {
  public:
    using shogi::Engine::search;

    /* {
      "責務": { "PureInformationGainSearchEngine": "探索の設定を保持して探索器を作る" },
      "引数": { "options": "探索の設定" },
      "戻り値": { "engine": "作った探索器" },
      "副作用": ["なし"],
      "例外": { "std::invalid_argument": "max_expansions が0、予算が負か有限でない、事前分散が0以下、minimax_depth が1未満、default_node_limit が1未満の時" }
    } */
    explicit PureInformationGainSearchEngine(PureInformationGainOptions options = {});

    /* {
      "責務": { "name": "Engine の表示名（Registry ID）を返す" },
      "戻り値": { "name": "pure_information_gain_search" },
      "副作用": ["なし"],
      "例外": ["なし"]
    } */
    [[nodiscard]] std::string name() const override;

    /* {
      "責務": { "search": "局面の根手を情報獲得探索で選ぶ" },
      "処理": [
        "合法手を生成する",
        "根手ごとの事前の平均と分散を作り、run_search に評価関数を渡す",
        "最良の根手と評価値を返す。評価が無ければ最初の合法手を返す"
      ],
      "引数": {
        "position": "探索する局面（変更しない）",
        "limits": "探索の制限（node_limit・time_limit・depth_limit）"
      },
      "戻り値": { "result": "合法手（無ければ空）・評価値（手番側の視点）・使ったノード数・深さ・停止理由の説明" },
      "副作用": ["なし（局面は変更しない）"],
      "例外": ["なし（不正な制限は既定値に置き換える）"]
    } */
    [[nodiscard]] shogi::SearchResult search(const shogi::Position& position,
                                             const shogi::SearchLimits& limits) override;

    /* {
      "責務": { "request_cancel": "進行中・次回の探索を取り消す旗を立てる" },
      "引数": { "なし": "" },
      "戻り値": { "なし": "" },
      "副作用": ["取消旗を立てる。clear_cancel まで残る"],
      "例外": ["なし"]
    } */
    void request_cancel() noexcept;

    /* {
      "責務": { "clear_cancel": "取消旗を下ろす" },
      "引数": { "なし": "" },
      "戻り値": { "なし": "" },
      "副作用": ["取消旗を下ろす"],
      "例外": ["なし"]
    } */
    void clear_cancel() noexcept;

    /* {
      "責務": { "cancel_requested": "取消旗が立っているかを返す" },
      "戻り値": { "requested": "取消旗が立っていれば true" },
      "副作用": ["なし"],
      "例外": ["なし"]
    } */
    [[nodiscard]] bool cancel_requested() const noexcept;

  private:
    PureInformationGainOptions options_;
    std::atomic<bool> cancel_requested_{false};
};

/* {
  "責務": { "make_pure_information_gain_participant": "Registry に登録する pure_information_gain_search の競技個体を作る" },
  "引数": { "なし": "" },
  "戻り値": { "participant": "family・モデル版・設定 hash と ID を設定した個体" },
  "副作用": ["なし"],
  "例外": ["なし"]
} */
[[nodiscard]] kadoka::best::Participant make_pure_information_gain_participant();

} // namespace kadoka::information_gain
