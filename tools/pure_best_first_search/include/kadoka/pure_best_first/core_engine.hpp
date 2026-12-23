#pragma once

// {
//   責務: [Core の局面・合法手・終局・千日手判定に Best-First 探索を載せ、Engine 派生の名前なしAIと Registry 参加者を提供する],
//   依存: [kadoka_shogi_core（合法手・遷移・終局・千日手）] [kadoka_shogi_alpha_beta（固定の評価関数）] [kadoka_shogi_best_manifest（参加者登録）]
// }

#include "kadoka/best/participant_registry.hpp"
#include "kadoka/engine.hpp"
#include "kadoka/pure_best_first/best_first_search.hpp"

#include <cstdint>
#include <string>

namespace kadoka::pure_best_first {

/*
{
  "責務": { "PureBestFirstConfig": "Best-First 探索の初期設定（深さ上限と展開回数の上限）を保持する" },
  "フィールド": {
    "max_depth": "深さ上限。1 以上 kMaxSearchDepth 以下（既定 4）",
    "expansion_budget": "既定の展開回数の上限（既定 2000。暫定の preset で #482 の比較で見直す）",
    "incremental_repetition": "千日手判定を差分判定にするか（既定 true）。false の時は子ごとに履歴全体で判定する（#482 の測定の比較用）"
  },
  "補足": ["評価関数は固定の駒価値（MaterialEvaluator）を使い、学習や乱数は使わない"]
}
*/
struct PureBestFirstConfig {
    int max_depth = kMaxSearchDepth;
    std::uint64_t expansion_budget = 2000;
    bool incremental_repetition = true;
};

/*
{
  "責務": { "PureBestFirstSearchEngine": "Core の局面と履歴を使い、Best-First 探索で手を選ぶ名前なしの Engine" },
  "フィールド": { "config_": "探索の初期設定" },
  "補足": [
    "name() は pure_best_first_search を返す",
    "履歴つき探索を実装し、history_aware() は true を返す"
  ]
}
*/
class PureBestFirstSearchEngine final : public shogi::Engine {
  public:
    /*
    {
      "責務": { "PureBestFirstSearchEngine": "初期設定を保持する探索器を作る" },
      "引数": { "config": "探索の初期設定（深さ上限は 1 以上 kMaxSearchDepth 以下であること）" },
      "副作用": { "なし": "内部状態は設定のみ" },
      "エラー": { "std::invalid_argument": "深さ上限が範囲外の時" }
    }
    */
    explicit PureBestFirstSearchEngine(PureBestFirstConfig config = {});

    /*
    {
      "責務": { "name": "Engine の名前を返す" },
      "戻り値": { "name": "pure_best_first_search" }
    }
    */
    [[nodiscard]] std::string name() const override;

    /*
    {
      "責務": { "search": "履歴を局面だけにして探索する（履歴を使わない呼び出し）" },
      "処理": ["局面だけの履歴を作り、履歴つき探索へ委譲する"],
      "引数": {
        "position": "探索する局面",
        "limits": "探索の時間・展開回数・深さの制限"
      },
      "戻り値": { "result": "最善手などを含む探索結果" },
      "副作用": { "なし": "局面と制限は変更しない" },
      "エラー": { "std::invalid_argument": "制限の値が不正な時" }
    }
    */
    [[nodiscard]] shogi::SearchResult search(const shogi::Position& position,
                                             const shogi::SearchLimits& limits) override;

    /*
    {
      "責務": { "search": "履歴つきの探索要求を Best-First 探索で処理する" },
      "処理": [
        "履歴の末尾が探索対象の局面と一致するか確かめる",
        "制限を探索の上限へ変換する",
        "Core の合法手・遷移・終局・千日手判定で探索し、結果を Engine の形式へ詰める"
      ],
      "引数": { "request": "探索対象の局面、制限、履歴" },
      "戻り値": {
        "result": "最善手・評価値（根の手番視点）・展開回数・停止理由を含む結果。depth は完全探索深度、nodes は展開回数。設定上限・最大生成深度・最大展開深度・評価数・終局数は info に書く"
      },
      "副作用": { "なし": "局面と履歴は変更しない" },
      "エラー": { "std::invalid_argument": "履歴が空、末尾が局面と不一致、または制限が不正な時" }
    }
    */
    [[nodiscard]] shogi::SearchResult search(const shogi::SearchRequest& request) override;

    /*
    {
      "責務": { "history_aware": "履歴つき探索を実装しているかを返す" },
      "戻り値": { "aware": "常に true" }
    }
    */
    [[nodiscard]] bool history_aware() const override;

  private:
    PureBestFirstConfig config_{};
};

/*
{
  "責務": { "make_registry_participant": "Best-First の設定から、Registry へ登録する参加者情報を作る" },
  "処理": [
    "設定を固定の名前と値の map にし、設定 hash を作る",
    "family を pure_best_first_search、種別を classical、層を raw にする",
    "個体 ID を参加者情報から作る"
  ],
  "引数": { "config": "探索の初期設定" },
  "戻り値": { "participant": "検証済みの参加者情報（ID を含む）" },
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "参加者情報が登録条件を満たさない時" }
}
*/
[[nodiscard]] best::Participant make_registry_participant(const PureBestFirstConfig& config);

} // namespace kadoka::pure_best_first
