#pragma once

// {
//   責務: [SVMで合法後継を評価する根手探索をCoreのEngineとして動かすadapterと、Registry登録用の個体情報を提供する],
//   依存: [kadoka_shogi_core（合法手・局面遷移・終局判定）] [kadoka_shogi_best_manifest（競技個体）] [kadoka_shogi_pure_svm（SvmModel）]
// }

#include "kadoka/best/participant_registry.hpp"
#include "kadoka/engine.hpp"
#include "kadoka/svm/svm_model.hpp"

#include <cstdint>
#include <string>

namespace kadoka::svm {

// 登録ID（Registry ID）の識別子。Issue #479 で固定する
inline constexpr const char* kPureSvmId = "pure_svm";

/*
{
  "責務": { "PureSvmOptions": "SVM Engine の探索設定を保持する" },
  "フィールド": {
    "seed": "合法後継の評価順を並べ替える乱数 seed（固定 seed で再現する）",
    "default_node_limit": "search の node_limit が無い時の評価数の上限（暫定値 #479）"
  },
  "補足": ["既定値は暫定の設定。変えた時は設定の hash も変わる"]
}
*/
struct PureSvmOptions {
    std::uint64_t seed{0};
    std::int64_t default_node_limit{4096}; // 暫定値 #479
};

/*
{
  "責務": { "PureSvmEngine": "学習済み SVM で合法後継を評価し、相手の評価が最も低くなる手を選ぶ Engine" },
  "処理": [
    "合法手を生成し、無ければ負けの評価を返す",
    "合法後継を seed 付きの順に1つずつ評価する（時間上限・評価数の上限を確認してから評価する）",
    "終局の後継は勝敗から評価し、それ以外は後継の手番側の評価を符号反転して根手の評価にする",
    "評価が1つも終わらなければ最初の合法手を返す（合法fallback）"
  ],
  "フィールド": { "model_": "固定の学習済みモデル（対局中は変えない）", "options_": "探索の設定" },
  "補足": [
    "独自の合法手生成をせず、合法手と終局判定は Core に従う",
    "千日手は履歴を使う Core の判定に任せる（この Engine は履歴を読まない）"
  ]
}
*/
class PureSvmEngine final : public shogi::Engine {
  public:
    using shogi::Engine::search;

    // {
    //   責務: [PureSvmEngine: 学習済みモデルと探索設定を保持する],
    //   引数: [model: 固定の学習済みモデル] [options: 探索の設定],
    //   戻り値: [engine: 作った Engine],
    //   副作用: [なし],
    //   エラー: [default_node_limit が1未満、または特徴量の次元がモデルと合わない場合 std::invalid_argument]
    // }
    explicit PureSvmEngine(SvmModel model, PureSvmOptions options = {});

    // {
    //   責務: [name: Engine の表示名（Registry ID）を返す],
    //   戻り値: [name: "pure_svm"],
    //   副作用: [なし],
    //   エラー: [なし]
    // }
    [[nodiscard]] std::string name() const override;

    // {
    //   責務: [search: 合法後継を SVM で評価し、最も良い根手を選ぶ],
    //   処理: [1: 合法手を生成する] [2: 評価順を seed で並べる] [3: 時間と評価数の上限を確かめながら後継を評価する] [4: 完了した評価の中で最良の手を返す],
    //   引数: [position: 探索する局面（変更しない）] [limits: 探索の制限（node_limit・time_limit）],
    //   戻り値: [result: 合法手（無ければ空）・評価値（手番側の視点、cp）・評価数・深さ1・停止理由を含む説明],
    //   副作用: [なし（局面は変更しない）],
    //   エラー: [なし（不正な制限は既定値に置き換える）]
    // }
    [[nodiscard]] shogi::SearchResult search(const shogi::Position& position,
                                             const shogi::SearchLimits& limits) override;

  private:
    SvmModel model_;
    PureSvmOptions options_;
};

/*
{
  "責務": { "make_pure_svm_participant": "Registry に登録する pure_svm の競技個体を作る" },
  "処理": [
    "family と model_id に pure_svm を入れ、種別 classical・層 raw にする",
    "探索設定と学習設定（カーネル・C・epsilon・gamma・seed・データ量）を search_config_hash に入れる",
    "orchestrator と時間設定の hash を作り、個体 ID を生成する"
  ],
  "引数": { "options": "探索の設定", "train": "学習の設定" },
  "戻り値": { "participant": "config hash と ID を設定した個体" },
  "副作用": { "なし": "" },
  "エラー": { "なし": "" }
}
*/
[[nodiscard]] kadoka::best::Participant make_pure_svm_participant(const PureSvmOptions& options = {},
                                                                  const SvmTrainConfig& train = {});

} // namespace kadoka::svm
