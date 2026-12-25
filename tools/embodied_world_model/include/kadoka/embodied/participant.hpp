#pragma once

#include "kadoka/best/participant_registry.hpp"
#include "kadoka/embodied/world_model.hpp"

#include <map>
#include <string>

namespace kadoka::embodied {

/*
{
  "責務": {
    "EmbodiedParticipantSpec": "危ない筋肉を競技個体として登録するときの、モデル外から決める項目を保持する"
  },
  "処理": [
    "family・model_version・layer・時間制御と orchestrator の hash を呼び出し側から受け取る",
    "既定値を持たず、呼び出し側が毎回すべて指定する"
  ],
  "フィールド": {
    "family": "AI系列を示す ASCII token（例: embodied_muscle）",
    "model_version": "モデル版を示す ASCII token",
    "layer": "Raw / Integrated / Full の層。未定のため呼び出し側が決める",
    "orchestrator_config_hash": "orchestrator 設定の sha256 hash。危ない筋肉の orchestrator は未実装のため呼び出し側が渡す",
    "time_control_config_hash": "時間制御設定の sha256 hash。時間制御は未実装のため呼び出し側が渡す"
  },
  "副作用": {},
  "エラー": {},
  "補足": [
    "kind は experimental に固定する（研究用の実験 AI のため）",
    "時間制御と orchestrator の hash は値を固定せず、呼び出し側の値をそのまま検証する"
  ]
}
*/
struct EmbodiedParticipantSpec {
    std::string family;
    std::string model_version;
    best::LayerType layer;
    std::string orchestrator_config_hash;
    std::string time_control_config_hash;
};

/*
{
  "責務": {
    "embodied_config_map": "ModelConfig の再現に必要な項目を、hash 計算用の正規化 map にする"
  },
  "処理": [
    "寸法・学習率・seed・計算上限 profile の全項目を文字列にする",
    "学習率は往復誤差が出ない形式（%.17g）で書く"
  ],
  "引数": {
    "config": "モデルの設定"
  },
  "戻り値": {
    "std::map<std::string, std::string>": "キーと値の文字列 map"
  },
  "エラー": {},
  "副作用": {},
  "補足": [
    "同じ設定なら同じ map になるため、個体 ID が安定する"
  ]
}
*/
[[nodiscard]] std::map<std::string, std::string> embodied_config_map(const ModelConfig& config);

/*
{
  "責務": {
    "make_embodied_participant": "危ない筋肉のモデル設定と spec から、検証済みの競技個体を作る"
  },
  "処理": [
    "observation_dim・action_count が 0 なら拒否する",
    "model_id を固定 token（embodied_world_model_v1）にし、kind を experimental にする",
    "search_config_hash を embodied_config_map の hash にする",
    "best::participant_id で id を作り、登録 API と同じ検証を通す"
  ],
  "引数": {
    "config": "モデルの設定（寸法・学習率・seed・計算上限）",
    "spec": "モデル外から決める項目"
  },
  "戻り値": {
    "best::Participant": "id 付きの競技個体"
  },
  "エラー": "寸法が 0、または family・hash などが不正なら std::invalid_argument を送出する",
  "副作用": {},
  "補足": [
    "この関数は Registry へ登録しない。登録は呼び出し側が register_participant で行う",
    "対局（League 対局）と順位付けは未実装のため、この関数の範囲に含めない"
  ]
}
*/
[[nodiscard]] best::Participant make_embodied_participant(const ModelConfig& config,
                                                          const EmbodiedParticipantSpec& spec);

} // namespace kadoka::embodied
