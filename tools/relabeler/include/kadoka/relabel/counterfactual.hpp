#pragma once

#include "kadoka/best/participant_registry.hpp"
#include "kadoka/league/rating_store.hpp"
#include "kadoka/relabel/relabeler.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace kadoka::relabel {

/*
{
  "責務": { "CounterfactualConfidence": "反事実値の信頼度と不確かさを、推定器の同意率と評価値の散らばりで表す" },
  "フィールド": {
    "estimator_count": "評価を完了した推定器数。2以上でなければ不確かさを定義できないため保存しない",
    "score_spread_cp": "完了した推定器の評価値の最大と最小の差（cp）。不確かさとして使う",
    "agreement": "同じ候補手を選んだ推定器の割合（0以上1以下）。信頼度として使う"
  },
  "補足": [
    "反事実値は推定器由来の値であり、実際の対局結果から導かない",
    "confidenceは推定器間の一致であり、真の価値の確からしさではない"
  ]
}
*/
struct CounterfactualConfidence {
    std::size_t estimator_count = 0;
    std::int64_t score_spread_cp = 0;
    double agreement = 0.0;
};

/*
{
  "責務": { "CounterfactualEntry": "同一局面で実際に選ばれなかった候補手を、推定器の値と不確かさ付きで1件保存する" },
  "フィールド": {
    "dataset_id": "元データ集合ID（RelabelSourceの値をそのまま写す）",
    "dataset_revision": "上書きされない元revision（RelabelSourceの値をそのまま写す）",
    "sample_id": "元サンプルID（RelabelSourceの値をそのまま写す）",
    "observed_action_usi": "実際に棋譜で選ばれた着手。元サンプルに無ければ空",
    "candidate_action_usi": "推定器が選んだ観測着手とは異なる候補手",
    "estimated_return_cp": "推定器が返した評価値（局面の手番側視点、cp）",
    "estimator": "値を出した推定器のParticipantId",
    "model_version": "推定器のmodel version",
    "config_hash": "推定器の評価設定hash",
    "reported_nodes": "推定器が報告した探索node数",
    "search_budget": "評価時に全推定器へ渡した探索制限",
    "confidence": "推定器間の同意率と評価値の散らばり。必ず埋める",
    "hindsight_result": "対局の最終結果（先手視点）。反事実値とは別の列で、本処理では未設定"
  },
  "補足": [
    "hindsight_resultは推定値へ混ぜない。実際に負けたことから候補手の勝敗を推定しない",
    "hindsight_resultの設定は棋譜と対局結果の接続（依存: 対局結果と元サンプルの接続）で行う"
  ]
}
*/
struct CounterfactualEntry {
    std::string dataset_id;
    std::string dataset_revision;
    std::string sample_id;
    std::optional<std::string> observed_action_usi;
    std::string candidate_action_usi;
    std::int32_t estimated_return_cp = 0;
    best::ParticipantId estimator;
    std::string model_version;
    std::string config_hash;
    std::uint64_t reported_nodes = 0;
    shogi::SearchLimits search_budget;
    CounterfactualConfidence confidence;
    std::optional<league::GameResult> hindsight_result;
};

/*
{
  "責務": { "build_counterfactual_entries": "複数推定器の再評価結果から、観測着手以外の候補手を不確かさ付きで取り出す" },
  "処理": [
    "完了し着手を返した評価だけを数える",
    "完了数が2未満なら不確かさを定義できないため空を返す",
    "評価値の最大と最小の差を不確かさとして求める",
    "観測着手と同じ候補手は反事実ではないので除く",
    "候補手ごとに同意率を求め、推定器ごとに1件作る"
  ],
  "引数": { "record": "単一サンプルの再評価結果。元サンプルと各推定器の結果を含む" },
  "戻り値": { "entries": "推定器ごとの反事実エントリ。不確かさの無いエントリは含まない" },
  "副作用": { "record": "変更しない" },
  "補足": [
    "failedの結果や着手を返さない結果は数えない",
    "推定器が1つだけの場合は空を返す。単独推定器の値を反事実として保存しない"
  ]
}
*/
[[nodiscard]] std::vector<CounterfactualEntry> build_counterfactual_entries(const RelabelRecord& record);

/*
{
  "責務": { "is_storable_counterfactual": "反事実エントリに不確かさが定義されているかを判定し、保存してよいかを返す" },
  "処理": [
    "推定器が2個以上かを確認する（不確かさは推定器間の比較で定まるため）",
    "同意率が0以上1以下かを確認する",
    "評価値の散らばりが負でないかを確認する"
  ],
  "引数": { "entry": "判定する反事実エントリ。手で組んだ値も対象" },
  "戻り値": { "storable": "不確かさが揃っていればtrue。揃っていなければfalse" },
  "副作用": { "entry": "変更しない" },
  "補足": [
    "build_counterfactual_entriesが作るエントリは常にtrueになる",
    "保存処理は本関数がtrueのエントリだけを受け付けること（保存先の仕様は未定: 仕様不足）"
  ]
}
*/
[[nodiscard]] bool is_storable_counterfactual(const CounterfactualEntry& entry);

} /* namespace kadoka::relabel */
