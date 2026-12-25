#pragma once

#include "kadoka/best/participant_registry.hpp"
#include "kadoka/engine.hpp"

#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace kadoka::shogi::pure_candidates {

/*
{
  "責務": { "candidate_techniques": "Registry へ登録する 11 候補の手法名を、固定の順序で返す" },
  "処理": [
    "minimax・alpha_beta・evaluation・uniform_random・epsilon_greedy・softmax_move_sampling・topk_random・rank_sampling・median_rank_random・median_score_random・mcts_uct の順に返す",
    "手法名から family（pure_<手法>）を作る呼び出し側は、この並びを使う"
  ],
  "戻り値": { "techniques": "手法名の一覧（ASCII token）" },
  "補足": ["Issue #493 の実装済み 11 件（PURE_43_CANDIDATE_SPEC.md の欠落リスト参照）"]
}
*/
[[nodiscard]] const std::vector<std::string_view>& candidate_techniques();

/*
{
  "責務": { "make_candidate_participants": "11 候補の競技個体を作る（kind=classical、layer=raw、family と model_id は pure_<手法>）" },
  "処理": [
    "各候補の既定設定（#493 の初期値）を search_config_hash に入れる",
    "model_version は v1、orchestrator_config_hash は mode=none、time_control_config_hash は node_or_time_limit の正規化 map の hash にする",
    "個体 ID は participant_id() で生成する"
  ],
  "戻り値": { "participants": "11 件の個体（候補一覧の順）" },
  "補足": [
    "kind を pure_candidate にせず classical を使う。既存の Registry v1 の種別は classical・external・experimental だけで、他の pure 手法と同じ扱いにする（#493）",
    "layer を pure にせず raw を使う。Registry v1 の層は raw・integrated・full だけのため（#493）"
  ]
}
*/
[[nodiscard]] std::vector<best::Participant> make_candidate_participants();

/*
{
  "責務": { "make_candidate_engine": "手法名から既定設定の Engine を作る" },
  "引数": { "technique": "candidate_techniques() に含まれる手法名" },
  "戻り値": { "engine": "既定設定の Engine（name() は pure_<手法>）" },
  "エラー": { "std::invalid_argument": "未知の手法名" }
}
*/
[[nodiscard]] std::unique_ptr<Engine> make_candidate_engine(std::string_view technique);

/*
{
  "責務": { "register_candidate_participants": "11 候補の個体を共通 ParticipantRegistry へ登録する" },
  "引数": { "registry": "登録先の共通 Registry" },
  "副作用": { "registry": "11 件の個体が追加される" },
  "エラー": { "std::invalid_argument": "同じ ID が登録済み、または個体が不正" }
}
*/
void register_candidate_participants(best::ParticipantRegistry& registry);

} // namespace kadoka::shogi::pure_candidates
