#pragma once

// トラップネズミの AI Pool / League への登録（Issue #307）。
// 公式個体を共通の ParticipantRegistry へ登録する情報を作る。対局予定や Rating は Registry の責務ではない。

#include "kadoka/best/participant_registry.hpp"

namespace kadoka::trap {

/*
{
  "責務": { "official_trap_nezumi_participant": "トラップネズミの公式個体を、共通 ParticipantRegistry へ登録できる形で作る" },
  "処理": [
    "family・model_id・model_version を固定の値（trap_nezumi、trap-nezumi-om、trap-nezumi-om-v1）にする",
    "探索・orchestrator・時間制御の各 config hash を固定の sha256 値にする（値の作り方は補足）",
    "participant_id で ID を作り、個体に設定する"
  ],
  "戻り値": { "participant": "登録できる公式個体（ID 設定済み）" },
  "副作用": "なし",
  "エラー": "個体が検証に通らない時は invalid_argument（固定値のため通常は起きない）",
  "補足": [
    "search_config_hash は sha256(trap_nezumi|search|alpha_beta|depth=2|evaluator=material)",
    "orchestrator_config_hash は sha256(trap_nezumi|orchestrator|config_hash=b0b23648f3e456cc|model=trap-nezumi-om-v1)",
    "time_control_config_hash は sha256(trap_nezumi|time_control|byoyomi_ms=200)。実際の持ち時間の正本は未決定（仮値、#307）",
    "kind は classical（古典的な αβ 探索に統計の補正を重ねた個体）、layer は raw（学習済みモデルを使わない）",
    "仮値・時間制御は #307 の実測後に見直す"
  ]
}
*/
[[nodiscard]] best::Participant official_trap_nezumi_participant();

} // namespace kadoka::trap
