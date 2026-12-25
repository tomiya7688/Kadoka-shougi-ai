#pragma once

// 翡翠山の秘水（Mamba/SSM 型 AI）を共通 ParticipantRegistry へ登録する競技個体を作る。
// 依存: kadoka_shogi_mamba_registry（kadoka_best の participant_registry・manifest）、kadoka_shogi_mamba（MambaConfig）

#include "kadoka/best/participant_registry.hpp"
#include "kadoka/mamba/mamba_model.hpp"

namespace kadoka::mamba {

// Registry の family と model_id に使う機械名（英字）
inline constexpr const char* kMambaFamilyId = "mamba_ssm";

/*
{
  "責務": { "make_mamba_participant": "翡翠山の秘水の設定から、Registry に登録する実験 AI の個体を作る" },
  "処理": [
    "種別を experimental、層を raw、family と model_id を mamba_ssm にする",
    "model_version を v0 にする（重みは固定シードの仮の値であり、学習していないことを示す。仮の値 #550）",
    "モデルの大きさ・シード・換算係数から search_config_hash を作る",
    "探索は1回の順伝播で、ノードを持たないため orchestrator と時間制御の設定 hash を固定の値から作る",
    "個体の内容から ID を計算する"
  ],
  "引数": { "config": "登録する MambaModel の設定（次元・シード・換算係数）" },
  "戻り値": { "participant": "設定 hash と ID を設定した個体" },
  "副作用": {},
  "エラー": { "invalid_argument": "設定が不正で、MambaModel を作れない時、または個体の ID を作れない時" },
  "補足": [
    "学習済みの重みでないため、種別は classical や external ではなく experimental にする",
    "登録の承認（第2回リーグへの参加）は別途で、この関数は Registry への登録だけを行う（#550）"
  ]
}
*/
kadoka::best::Participant make_mamba_participant(const MambaConfig& config);

} // namespace kadoka::mamba
