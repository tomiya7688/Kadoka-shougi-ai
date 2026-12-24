#pragma once

/* {
  "責務": { "information_gain_engine": "情報獲得優先度の探索（information_gain_priority）を、Core の Engine として根手の選択に使う adapter と設定を提供する" },
  "依存": {
    "kadoka_shogi_core": "合法手生成・局面遷移・Engine 基底",
    "kadoka_shogi_alpha_beta": "評価関数の境界（MaterialEvaluator）と詰み点",
    "kadoka_shogi_pure_information_gain_search": "探索優先度と予算付き探索ループ"
  },
  "補足": [
    "Issue #555 の完了条件のうち、Core adapter と合法fallback と時間・ノード上限の契約だけを扱う",
    "Registry 登録（正式参加）と対局比較（#473 の共通枠）は別承認・別Issueのため含めない"
  ]
} */

#include "kadoka/engine.hpp"
#include "kadoka/information_gain/information_gain_priority.hpp"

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
  "責務": { "InformationGainPriorityOptions": "情報獲得優先度の探索の設定（根手の評価回数・固定深さ・ノード上限・事前分散）を保持する" },
  "フィールド": {
    "max_expansions": "根手の評価回数の上限。0なら評価せず合法fallbackを返す（暫定値 #555）",
    "minimax_depth": "根手の評価に使う固定深さのminimax。search の depth_limit があればそれを使う（既定 2。#555 で確定）",
    "default_node_limit": "search の node_limit が無い時の探索ノード数の上限（暫定値 #555）",
    "prior_variance": "未訪問の根手に入れる事前分散（評価値の単位は cp の二乗。暫定値 #555）"
  },
  "補足": ["既定値は暫定の設定。対局試験の結果で変わり得るため、確定時に設定の hash も変える（#555）"]
} */
struct InformationGainPriorityOptions {
    std::size_t max_expansions = 64; // 暫定値 #555
    int minimax_depth = 2;
    std::int64_t default_node_limit = 20000; // 暫定値 #555
    double prior_variance = 10000.0;         // 暫定値 #555
};

/* {
  "責務": { "settings_fingerprint": "設定の版を識別する文字列を作る。同じ設定なら同じ文字列、どれか1つでも変われば別の文字列になる（設定とモデル版の識別、#555）" },
  "引数": { "options": "識別する探索の設定" },
  "戻り値": { "fingerprint": "\"igp-settings-v1:\" に設定を正規化した文字列の FNV-1a 64bit の16進数を続けた文字列" },
  "処理": [
    "各フィールドを固定の書式（小数は %.17g）で1行に並べる",
    "その文字列を FNV-1a 64bit で畳み込み、16進数16桁にする（処理系に依存しない値）"
  ],
  "副作用": "なし",
  "エラー": "なし（不正な値も文字列として扱う。検査は構築時に行う）",
  "補足": ["既定値の確定時は、この文字列も変わることを試験で確認する（#555）"]
} */
std::string settings_fingerprint(const InformationGainPriorityOptions& options);

/* {
  "責務": { "InformationGainPrioritySearchEngine": "情報獲得優先度の探索を Core の Engine として動かす。合法手・終局判定は Core に従い、独自の合法手生成をしない" },
  "処理": [
    "合法手を生成し、無ければ詰み相当の結果を返す",
    "各根手を固定深さのminimaxで評価する候補として、情報獲得優先度の探索に評価を任せる（評価は1根手1回。同じ根手の再評価は値を使い回す）",
    "評価が得られた根手のうち評価値が最大のものを返す（同点は合法手の順序が小さい方）",
    "評価が1つも得られなければ合法手の先頭を返す（合法fallback）"
  ],
  "フィールド": { "options_": "探索の設定（構築時に固定）" },
  "補足": [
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

  private:
    InformationGainPriorityOptions options_;
};

} // namespace kadoka::information_gain
