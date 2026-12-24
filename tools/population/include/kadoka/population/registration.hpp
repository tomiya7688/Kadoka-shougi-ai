#pragma once
// {
//   責務: [酒酔いアメーバの参加者登録の接続口。公式AIと参照変種を、共通の ParticipantRegistry（tools/kadoka_best）の個体として作り、登録・保存できるようにする（#325 完了条件の League participant・Pure/Reference variants）],
//   依存: [kadoka_shogi_population（SakeyoiEngine・reference_variants）, kadoka_shogi_best_manifest（ParticipantRegistry・compute_config_hash）],
//   補足: [League の対局予定・Rating への登録は未確定（依存: #323 League 登録、#205 参加者登録）。ここは Registry への登録までを担当する]
// }
#include "kadoka/best/participant_registry.hpp"
#include "kadoka/population/engine.hpp"

#include <string>
#include <string_view>
#include <vector>

namespace kadoka::population {

// 参加者の family（AI系列を示す ASCII token）。#325 の仮の値（公式名の ASCII 表記）。
inline constexpr std::string_view kSakeyoiFamily = "sakeyoi-ameba";

/* {
  "責務": "make_participant: 酒酔いアメーバの設定から、ParticipantRegistry の個体（ID 付き）を作る",
  "処理": ["1: 探索・時間制御・オーケストレータの設定をそれぞれ config map にして config_hash を作る", "2: model_id と model_version を決める（学習型は重みの digest）", "3: 種別は学習型なら experimental、それ以外は classical にする", "4: participant_id で ID を作って個体に入れる"],
  "引数": {"name": "参照変種の登録名（公式は kSakeyoiAmebaId）", "config": "設定", "model_digest": "学習型のモデルの digest（使わないなら空）"},
  "戻り値": "ID を含む有効な個体",
  "副作用": "なし",
  "エラー": "config map が不正な UTF-8 なら std::invalid_argument（通常は起きない）"
} */
[[nodiscard]] best::Participant make_participant(std::string_view name, const SakeyoiConfig& config,
                                                 std::string_view model_digest);

/* {
  "責務": "registered_sakeyoi_participants: 公式AIと参照変種（Pure/Reference）の全個体を、登録順に作る",
  "処理": ["1: 公式AIの設定（Pvs・適応リスク・時間制御なし）で個体を作る", "2: reference_variants の各変種を個体にする"],
  "引数": {},
  "戻り値": "個体の列（公式AIが先頭）",
  "副作用": "なし",
  "エラー": "なし"
} */
[[nodiscard]] std::vector<best::Participant> registered_sakeyoi_participants();

/* {
  "責務": "register_sakeyoi_participants: 酒酔いアメーバの個体を Registry に登録する",
  "処理": ["1: registered_sakeyoi_participants の各個体を登録する", "2: 重複 ID は ParticipantRegistry が拒否する（二重登録の検出）"],
  "引数": {"registry": "登録先の Registry"},
  "戻り値": "登録した個体数",
  "副作用": "registry に個体を追加する",
  "エラー": "重複や不正な個体は ParticipantRegistry の例外（std::invalid_argument）"
} */
std::size_t register_sakeyoi_participants(best::ParticipantRegistry& registry);

} // namespace kadoka::population
