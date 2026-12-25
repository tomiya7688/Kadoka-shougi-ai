#pragma once

/*
{
  "責務": { "core_engine": "Core の局面・合法手・終局・千日手判定に B*型区間探索を載せ、Engine 派生の名前なしAIと Registry 参加者を提供する（Issue #553）" },
  "依存": {
    "kadoka_shogi_core": "合法手・遷移・終局・千日手",
    "kadoka_shogi_alpha_beta": "固定の評価関数（MaterialEvaluator）",
    "kadoka_shogi_best_manifest": "参加者登録"
  }
}
*/

#include "kadoka/best/participant_registry.hpp"
#include "kadoka/engine.hpp"
#include "kadoka/pure_bstar/interval_search.hpp"

#include <cstdint>
#include <string>

namespace kadoka::pure_bstar {

/*
{
  "責務": { "PureBStarConfig": "B*型区間探索の初期設定（深さ上限・展開回数の上限・経験的区間の幅）を保持する" },
  "フィールド": {
    "max_depth": "深さ上限。1 以上 kMaxSearchDepth 以下（既定 4）",
    "expansion_budget": "既定の展開回数の上限（既定 2000）",
    "empirical_half_width": "非終局の葉の経験的区間の片側の幅（既定 300。駒価値の単位。校正は calibrate_half_width で行う）"
  },
  "補足": ["評価関数は固定の駒価値（MaterialEvaluator）を使い、学習や乱数は使わない"]
}
*/
struct PureBStarConfig {
    int max_depth = kMaxSearchDepth;
    std::uint64_t expansion_budget = 2000;
    double empirical_half_width = 300.0;
};

/*
{
  "責務": { "PureBStarIntervalEngine": "Core の局面と履歴を使い、B*型区間探索で手を選ぶ名前なしの Engine" },
  "フィールド": { "config_": "探索の初期設定" },
  "補足": [
    "name() は pure_bstar_interval_search を返す",
    "履歴つき探索を実装し、history_aware() は true を返す"
  ]
}
*/
class PureBStarIntervalEngine final : public shogi::Engine {
  public:
    /*
    {
      "責務": { "PureBStarIntervalEngine": "初期設定を保持する探索器を作る" },
      "引数": { "config": "探索の初期設定（深さ上限と経験的幅は範囲内であること）" },
      "副作用": { "なし": "内部状態は設定のみ" },
      "エラー": { "std::invalid_argument": "深さ上限または経験的幅が範囲外の時" }
    }
    */
    explicit PureBStarIntervalEngine(PureBStarConfig config = {});

    /*
    {
      "責務": { "name": "Engine の名前を返す" },
      "戻り値": { "name": "pure_bstar_interval_search" }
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
      "責務": { "search": "履歴つきの探索要求を B*型区間探索で処理する" },
      "処理": [
        "履歴の末尾が探索対象の局面と一致するか確かめる",
        "制限を探索の上限へ変換する",
        "Core の合法手・遷移・終局・千日手判定で探索し、結果を Engine の形式へ詰める"
      ],
      "引数": { "request": "探索対象の局面、制限、履歴" },
      "戻り値": { "result": "最善手・評価値（根の手番視点の区間の中点）・展開回数・停止理由を含む結果" },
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
    PureBStarConfig config_{};
};

/*
{
  "責務": { "make_registry_participant": "B*型区間探索の設定から、Registry へ登録する参加者情報を作る" },
  "処理": [
    "設定を固定の名前と値の map にし、設定 hash を作る",
    "family を pure_bstar_interval_search、種別を classical、層を raw にする",
    "個体 ID を参加者情報から作る"
  ],
  "引数": { "config": "探索の初期設定" },
  "戻り値": { "participant": "検証済みの参加者情報（ID を含む）" },
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "設定または参加者情報が登録条件を満たさない時" }
}
*/
[[nodiscard]] best::Participant make_registry_participant(const PureBStarConfig& config);

} // namespace kadoka::pure_bstar
