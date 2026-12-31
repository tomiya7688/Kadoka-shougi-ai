#pragma once

// {
//   責務: [隣の席の秋沢愛菜の公式AIとして、箱入り娘の安全圏と逃走自由度を評価する根手探索をCoreのEngineとして動かす。Registry登録用の個体情報も提供する],
//   依存: [kadoka_shogi_core（合法手・局面遷移・終局）] [kadoka_shogi_alpha_beta（駒得の評価と詰み点）] [kadoka_shogi_best_manifest（競技個体）] [kadoka_shogi_akizawa_aina（箱の特徴量）]
// }

#include "kadoka/akizawa/box_features.hpp"
#include "kadoka/best/participant_registry.hpp"
#include "kadoka/engine.hpp"

#include <cstddef>
#include <cstdint>
#include <string>

namespace kadoka::akizawa {

// 登録ID（Registry ID）の識別子
inline constexpr const char* kAkizawaAinaId = "akizawa_aina";

/*
{
  "責務": { "AkizawaAinaOptions": "秋沢愛菜の根手探索の設定を保持する" },
  "フィールド": {
    "seed": "根手の評価順の回転と同点時の選び方に使う seed（決定的）",
    "minimax_depth": "根手の評価に使う固定深さのminimax（search の depth_limit があればそれを使う）",
    "default_node_limit": "search の node_limit が無い時の探索ノード数の上限（仮の値 #340）",
    "default_time_ms": "search の time_limit が無い時の時間上限（ミリ秒。0 は時間制限なし）"
  },
  "補足": ["既定値は仮の設定。値を変えた時は設定の hash も変える（#340）"]
}
*/
struct AkizawaAinaOptions {
    std::uint64_t seed = 0;
    int minimax_depth = 2;
    std::int64_t default_node_limit = 20000; // 仮の値 #340
    std::int64_t default_time_ms = 0;        // 仮の値 #340 0は時間制限なし
};

/*
{
  "責務": { "AkizawaAinaEngine": "箱入り娘の安全圏・逃走自由度を含む静的評価で根手を選ぶEngine。合法手・終局判定はCoreに従い、独自の合法手生成をしない" },
  "処理": [
    "合法手を生成し、無ければ詰みの結果を返す",
    "各根手を固定深さのminimaxで評価する（ノード上限と時間上限を超えたら、その根手の評価を捨てて止める）",
    "箱が危険な時は、箱から玉を出す根手に UnboxValue を上限つきで足す",
    "評価が終わった根手の最良を返す。1つも終わらなければ合法手の先頭（seed で回転）を返す（合法fallback）"
  ],
  "フィールド": { "options_": "探索の設定（構築時に固定）" },
  "補足": [
    "静的評価は駒得（MaterialEvaluator）と箱の評価（box_utility）の和。箱の評価は上限つきで駒得を上回らない",
    "千日手・終局の扱いは Core に従う。この Engine は千日手を独自に判定しない",
    "手番側の視点のスコアを返す"
  ]
}
*/
class AkizawaAinaEngine final : public shogi::Engine {
  public:
    using shogi::Engine::search;

    // {
    //   責務: [AkizawaAinaEngine: 探索の設定を保持して探索器を作る],
    //   引数: [options: 探索の設定],
    //   戻り値: [engine: 作った探索器],
    //   副作用: [なし],
    //   エラー: [minimax_depth が1未満、default_node_limit が1未満、default_time_ms が負ならinvalid_argument]
    // }
    explicit AkizawaAinaEngine(AkizawaAinaOptions options = {});

    // {
    //   責務: [name: Engineの表示名（Registry ID）を返す],
    //   戻り値: [name: "akizawa_aina"],
    //   副作用: [なし],
    //   エラー: [なし]
    // }
    [[nodiscard]] std::string name() const override;

    // {
    //   責務: [search: 局面の根手を箱の評価つきの探索で選ぶ],
    //   処理: [1: 合法手を生成する] [2: 根手ごとに固定深さminimaxで評価する（予算切れなら打ち切る）] [3: 最良の根手と評価値を返す] [4: 評価が無ければ合法手の先頭を返す],
    //   引数: [position: 探索する局面（変更しない）] [limits: 探索の制限（node_limit・time_limit・depth_limit）],
    //   戻り値: [result: 合法手（無ければ空）・評価値（手番側の視点）・使ったノード数・深さ・停止理由と箱の状態の説明],
    //   副作用: [なし（局面は変更しない）],
    //   エラー: [なし（不正な制限は既定値に置き換える）]
    // }
    [[nodiscard]] shogi::SearchResult search(const shogi::Position& position,
                                             const shogi::SearchLimits& limits) override;

    // {
    //   責務: [history_aware: 履歴を使うことを返す],
    //   戻り値: [true]
    // }
    [[nodiscard]] bool history_aware() const override {
        return true;
    }

    // {
    //   責務: [search: 履歴つきで根手を選び、履歴依存の箱状態を説明に足す],
    //   引数: [request: 局面・制限・履歴],
    //   戻り値: [result: 通常の search の結果。info に phase= を追加],
    //   エラー: [履歴が空か末尾が局面と違う時は std::invalid_argument]
    // }
    [[nodiscard]] shogi::SearchResult search(const shogi::SearchRequest& request) override;

  private:
    AkizawaAinaOptions options_;
};

// {
//   責務: [make_akizawa_aina_participant: Registryに登録する akizawa_aina の競技個体を作る],
//   処理: [1: family・層・種別・モデル参照を設定する] [2: 既定設定の各hashを compute_config_hash で作る] [3: 個体のIDを計算する],
//   引数: [なし],
//   戻り値: [participant: 設定hashとIDを設定した個体],
//   副作用: [なし],
//   エラー: [なし]
// }
[[nodiscard]] kadoka::best::Participant make_akizawa_aina_participant();

} // namespace kadoka::akizawa
