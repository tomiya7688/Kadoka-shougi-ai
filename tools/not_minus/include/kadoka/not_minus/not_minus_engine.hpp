#pragma once

/* {"責務": "ノットマイナスAIをCoreのEngineとして動かすadapterと、Registry登録用の個体情報を提供する", "依存": ["kadoka_shogi_core（Engine・合法手・局面）", "kadoka_shogi_alpha_beta（KingSafetyEvaluator）", "kadoka_shogi_best_manifest（競技個体）", "kadoka_shogi_not_minus（NotMinusSelector）"]} */

#include "kadoka/alpha_beta/alpha_beta_search.hpp"
#include "kadoka/best/participant_registry.hpp"
#include "kadoka/engine.hpp"
#include "kadoka/not_minus/not_minus_selector.hpp"

#include <string>

namespace kadoka::not_minus {

/* {"責務": "kNotMinusId: Registry ID と競技個体の family に使う識別子", "補足": "設定の既定値を変えたら、make_not_minus_participant の設定 hash も変わる"} */
inline constexpr const char* kNotMinusId = "not_minus";

/* {"責務": "NotMinusEngine: ノットマイナスの選択器を Engine として動かす。合法手・終局判定は Core に従う", "処理": ["1: 制限の深さ・ノード上限を、指定があり有効な時だけ使い、無ければ構築時の設定を使う", "2: NotMinusSelector で1手を選ぶ", "3: 選んだ手・根の視点の評価値・ノード数を SearchResult にする"], "フィールド": {"options_": "既定の探索設定（構築時に固定）", "evaluator_": "候補の評価に使う評価関数（KingSafetyEvaluator。選択器より長く生きる）"}, "補足": ["time_limit は使わない（時間制限は未接続。#358 の時間管理の依存）。ノード上限と深さで予算を制御する", "history は使わない（履歴つき探索は未対応。#217 の完了後に接続する）"]} */
class NotMinusEngine final : public shogi::Engine {
  public:
    using shogi::Engine::search;

    /* {"責務": "NotMinusEngine: 探索の設定を保持して探索器を作る", "引数": {"options": "既定の探索設定（child_depth は 1 以上 64 以下、node_limit は 1 以上）"}, "戻り値": {"engine": "作った探索器"}, "副作用": "なし", "エラー": "child_depth が 1 未満か 64 超、または node_limit が 1 未満なら std::invalid_argument"} */
    explicit NotMinusEngine(NotMinusOptions options = {});

    /* {"責務": "name: Engine の表示名（Registry ID）を返す", "戻り値": {"name": "not_minus"}, "副作用": "なし", "エラー": "なし"} */
    [[nodiscard]] std::string name() const override;

    /* {"責務": "search: 局面の根手をノットマイナスの方式で選ぶ", "処理": ["1: 深さ・ノード上限の指定を有効な範囲で採り、無効なら既定値に置き換える", "2: 合法手が無ければ詰み相当の結果を返す", "3: 選択器で1手を選び、選んだ手の評価値（根の視点）と記録を結果にする"], "引数": {"position": "探索する局面（変更しない）", "limits": "探索の制限（depth_limit と node_limit を使う。time_limit は使わない）"}, "戻り値": {"result": "選んだ手（合法手が無ければ空）・根の視点の評価値・使ったノード数・深さ・停止理由の説明"}, "副作用": "なし（局面は変更しない）", "エラー": "なし（不正な制限は既定値に置き換える）"} */
    [[nodiscard]] shogi::SearchResult search(const shogi::Position& position,
                                             const shogi::SearchLimits& limits) override;

  private:
    NotMinusOptions options_;
    alpha_beta::KingSafetyEvaluator evaluator_;
};

/* {"責務": "make_not_minus_participant: Registry に登録する not_minus の競技個体を作る", "処理": ["1: family・層・種別・モデル参照を設定する", "2: 既定設定の各 hash を compute_config_hash で作る", "3: 個体の ID を計算する"], "引数": {}, "戻り値": {"participant": "設定 hash と ID を設定した個体"}, "副作用": "なし", "エラー": "なし"} */
[[nodiscard]] kadoka::best::Participant make_not_minus_participant();

} // namespace kadoka::not_minus
