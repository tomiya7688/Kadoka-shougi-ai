#pragma once

/* {
  "責務": { "information_gain_engine": "情報獲得優先度の探索（information_gain_priority）を、Core の Engine として根手の選択に使う adapter と設定を提供する" },
  "依存": {
    "kadoka_shogi_core": "合法手生成・局面遷移・Engine 基底",
    "kadoka_shogi_alpha_beta": "評価関数の境界（MaterialEvaluator）と詰み点",
    "kadoka_shogi_best_manifest": "競技個体の設定とモデル版（Participant）",
    "kadoka_shogi_pure_information_gain_search": "探索優先度と予算付き探索ループ"
  },
  "補足": [
    "Issue #555 の完了条件のうち、Core adapter と合法fallback と時間・ノード上限の契約だけを扱う",
    "Registry への実登録（正式参加）は別承認、#473 の純粋版との対局は #473 の実装が入ってから接続する（#555）"
  ]
} */

#include "kadoka/best/participant_registry.hpp"
#include "kadoka/engine.hpp"
#include "kadoka/information_gain/information_gain_priority.hpp"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <string>

namespace kadoka::information_gain {

/* {
  "責務": { "kInformationGainPriorityId": "Engine の表示名（識別子）。名称は提案で、ユーザー確定前の暫定値（#555）" },
  "値": "information_gain_priority_search"
} */
inline constexpr const char* kInformationGainPriorityId = "information_gain_priority_search";

/* {
  "責務": { "InformationGainPriorityOptions": "情報獲得優先度の探索の設定（評価回数・固定深さ・ノード上限・事前分散・選び方）を保持する" },
  "フィールド": {
    "max_expansions": "応手を調べる回数の上限。0なら評価せず合法fallbackを返す（暫定値 #555）",
    "minimax_depth": "根手の評価に使う固定深さのminimax。search の depth_limit があればそれを使う（既定 2。#555 で確定）",
    "default_node_limit": "search の node_limit が無い時の探索ノード数の上限（暫定値 #555）",
    "prior_variance": "未訪問の根手に入れる事前分散（評価値の単位は cp の二乗。暫定値 #555）",
    "selection": "根手の選び方。RoundRobin は固有手法を外した ablation（#555）"
  },
  "補足": ["既定値は暫定の設定。対局試験の結果で変わり得るため、確定時に設定の hash も変える（#555）"]
} */
struct InformationGainPriorityOptions {
    std::size_t max_expansions = 2048; // 暫定値 #555
    int minimax_depth = 2;
    std::int64_t default_node_limit = 20000; // 暫定値 #555
    double prior_variance = 10000.0;         // 暫定値 #555
    Selection selection = Selection::InformationGain;
};

/* {
  "責務": { "InformationGainPrioritySearchEngine": "情報獲得優先度の探索を Core の Engine として動かす。合法手・終局判定は Core に従い、独自の合法手生成をしない" },
  "処理": [
    "合法手を生成し、無ければ詰み相当の結果を返す",
    "根手と相手の応手を戦術手（駒取り・王手・成り）から順に並べる",
    "根手を1回調べるごとに未探索の応手を1つ読み、根手の値は調べた応手の最小（反証）にする",
    "未訪問の根手を先に調べ、その後は情報獲得の優先度で根手を選ぶ",
    "評価が得られた根手のうち値が最大のものを返す（同点は戦術順が先の方）",
    "評価が1つも得られなければ合法手の先頭を返す（合法fallback）"
  ],
  "フィールド": { "options_": "探索の設定（構築時に固定）" },
  "補足": [
    "全応手を調べ終えると固定深さのminimaxと同じ値になる",
    "評価器は alpha_beta::MaterialEvaluator に固定する（対照群と同じ評価器）",
    "相手の協力を前提にしない。手番側の視点のスコアを返す"
  ]
} */
class InformationGainPrioritySearchEngine final : public shogi::Engine {
  public:
    using shogi::Engine::search;

    /* {
      "責務": { "InformationGainPrioritySearchEngine": "探索の設定を保持して探索器を作る" },
      "引数": { "options": "探索の設定" },
      "戻り値": { "engine": "作った探索器" },
      "副作用": "なし",
      "エラー": "minimax_depth が1未満、default_node_limit が1未満、prior_variance が0以下または有限でない時は std::invalid_argument"
    } */
    explicit InformationGainPrioritySearchEngine(InformationGainPriorityOptions options = {});

    /* {
      "責務": { "name": "Engine の表示名（識別子）を返す" },
      "戻り値": { "name": "information_gain_priority_search" },
      "副作用": "なし",
      "エラー": "なし"
    } */
    [[nodiscard]] std::string name() const override;

    /* {
      "責務": { "search": "局面の根手を情報獲得優先度の探索で選ぶ" },
      "引数": {
        "position": "探索する局面（変更しない）",
        "limits": "探索の制限（node_limit・time_limit・depth_limit）"
      },
      "戻り値": { "result": "合法手（無ければ空）・評価値（手番側の視点）・使ったノード数・深さ・停止理由の説明" },
      "副作用": "なし（局面は変更しない）",
      "エラー": "なし（不正な制限は既定値に置き換える）"
    } */
    [[nodiscard]] shogi::SearchResult search(const shogi::Position& position,
                                             const shogi::SearchLimits& limits) override;

    /* {
      "責務": { "request_cancel": "実行中または次の探索へ中断を要求する" },
      "引数": { "なし": "" },
      "戻り値": { "なし": "" },
      "副作用": "clear_cancel を呼ぶまで探索は打ち切られ、合法手を返す",
      "エラー": "なし"
    } */
    void request_cancel() noexcept {
        cancel_.store(true);
    }

    /* {
      "責務": { "clear_cancel": "中断要求を取り消す" },
      "引数": { "なし": "" },
      "戻り値": { "なし": "" },
      "副作用": "中断の旗を下ろす",
      "エラー": "なし"
    } */
    void clear_cancel() noexcept {
        cancel_.store(false);
    }

  private:
    InformationGainPriorityOptions options_;
    std::atomic<bool> cancel_{false};
};

/* {
  "責務": { "make_information_gain_participant": "設定とモデル版を持つ競技個体を作る（Registry への登録はしない）" },
  "引数": { "options": "探索の設定。hash に含める" },
  "戻り値": { "participant": "設定hashとIDを設定した個体。学習モデルは無く model_version は探索方式の版" },
  "副作用": "なし",
  "エラー": "なし"
} */
[[nodiscard]] kadoka::best::Participant
make_information_gain_participant(const InformationGainPriorityOptions& options = {});

} // namespace kadoka::information_gain
