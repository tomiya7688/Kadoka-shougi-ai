#pragma once

// {
//   責務: [MTD(f)探索をCoreのEngineとして動かすadapterと、Registry登録用の個体情報を提供する],
//   依存: [kadoka_shogi_core（合法手・局面遷移）] [kadoka_shogi_alpha_beta（評価関数と詰み点）] [kadoka_shogi_best_manifest（競技個体）]
// }

#include "kadoka/best/participant_registry.hpp"
#include "kadoka/engine.hpp"
#include "kadoka/mtdf/mtdf_search.hpp"

#include <cstddef>
#include <cstdint>
#include <string>

namespace kadoka::mtdf {

// 登録ID（Registry ID）の識別子
inline constexpr const char* kPureMtdfSearchId = "pure_mtdf_search";

/*
{
  "責務": { "PureMtdfOptions": "MTD(f)探索の既定の設定を保持する" },
  "フィールド": {
    "max_depth": "反復深化の最大の深さ（1以上。search の depth_limit があればそれを使う）",
    "default_node_limit": "search の node_limit が無い時のノード数の上限（1以上）",
    "use_transposition_table": "置換表を使うか",
    "tt_max_entries": "置換表の項目数の上限（置換表を使う時は1以上）",
    "use_previous_guess": "前の深さの値を次の深さの初期推定にするか"
  },
  "補足": ["既定値は暫定の設定（#554）。対局試験の結果で変わり得るため、変えた時は設定の hash も変える"]
}
*/
struct PureMtdfOptions {
    int max_depth = 3;                        // 暫定値 #554
    std::uint64_t default_node_limit = 20000; // 暫定値 #554
    bool use_transposition_table = true;
    std::size_t tt_max_entries = 65536; // 暫定値 #554
    bool use_previous_guess = true;
};

/*
{
  "責務": { "PureMtdfSearchEngine": "MTD(f)探索をCoreのEngineとして動かす。合法手・終局判定はCoreに従い、独自の合法手生成をしない" },
  "処理": [
    "合法手を生成し、無ければ詰み点を返す",
    "深さ・ノード上限・時間上限を決めて MtdfSearch で探索する（期限中は完了した最後の深さの結果を返す）",
    "深さ1も完了しなければ合法手の先頭を返す（合法fallback）"
  ],
  "フィールド": { "options_": "探索の既定の設定（構築時に固定）" },
  "補足": [
    "評価器は alpha_beta::MaterialEvaluator に固定する（pure_alpha_beta と同じ評価器。比較の条件を揃える）",
    "limits の depth_limit・node_limit・time_limit が0の時は既定の値に置き換える",
    "相手の協力を前提にしない。手番側の視点のスコアを返す"
  ]
}
*/
class PureMtdfSearchEngine final : public shogi::Engine {
  public:
    using shogi::Engine::search;

    // {
    //   責務: [PureMtdfSearchEngine: 探索の既定の設定を保持して探索器を作る],
    //   引数: [options: 探索の既定の設定],
    //   戻り値: [engine: 作った探索器],
    //   副作用: [なし],
    //   エラー: [max_depth が0以下、default_node_limit が0、置換表を使う時に tt_max_entries が0ならinvalid_argument]
    // }
    explicit PureMtdfSearchEngine(PureMtdfOptions options = {});

    // {
    //   責務: [name: Engineの表示名（Registry ID）を返す],
    //   戻り値: [name: "pure_mtdf_search"],
    //   副作用: [なし],
    //   エラー: [なし]
    // }
    [[nodiscard]] std::string name() const override;

    // {
    //   責務: [search: 局面の根手をMTD(f)探索で選ぶ],
    //   処理: [1: 制限を決める] [2: MtdfSearch で探索する] [3: 最善手・評価値・ノード数・深さ・停止理由を結果にする],
    //   引数: [position: 探索する局面（変更しない）] [limits: 探索の制限（node_limit・time_limit・depth_limit）],
    //   戻り値: [result: 合法手（無ければ空）・評価値（手番側の視点）・使ったノード数・深さ・停止理由の説明],
    //   副作用: [なし（局面は変更しない）],
    //   エラー: [なし（不正な制限は既定値に置き換える）]
    // }
    [[nodiscard]] shogi::SearchResult search(const shogi::Position& position,
                                             const shogi::SearchLimits& limits) override;

  private:
    PureMtdfOptions options_;
};

// {
//   責務: [make_pure_mtdf_participant: Registryに登録する pure_mtdf_search の競技個体を作る],
//   引数: [なし],
//   戻り値: [participant: family・model・設定hashとIDを設定した個体],
//   副作用: [なし],
//   エラー: [なし]
// }
[[nodiscard]] kadoka::best::Participant make_pure_mtdf_participant();

} // namespace kadoka::mtdf
