#pragma once

// {
//   責務: [夜のおばけ なな の参加者登録の接続口。公式AIの設定（周期・初期位相・seed・勝利機会優先）を、共通の ParticipantRegistry（tools/kadoka_best）の個体として作り、登録できるようにする（Issue #467 の完了条件「リーグ登録」の Registry 部分）],
//   依存: [kadoka_shogi_obake_nana（ObakeNanaConfig）, kadoka_shogi_best_manifest（ParticipantRegistry・compute_config_hash）],
//   補足: [未実装（依存: #217 履歴つき SearchRequest の対局経路、#517 League 実対局）。昼夜の判定に対局履歴が必要なため、runtime の対局経路が履歴を渡すまで対局には使えない（#467）]
// }
#include "kadoka/best/participant_registry.hpp"
#include "kadoka/obake_nana/obake_nana.hpp"

#include <map>
#include <string>
#include <string_view>

namespace kadoka::shogi::obake_nana {

// Registry 上の識別子。夜のおばけ なな v1 の個体名として固定する（#467）。
inline constexpr std::string_view kObakeNanaRegistryId = "obake_nana_v1";

// 参加者の family（AI系列を示す ASCII token）。#467 の仮の値（公式名の ASCII 表記）。
inline constexpr std::string_view kObakeNanaFamily = "obake-nana";

/*
{
  "責務": { "make_obake_nana_participant": "夜のおばけ なな の設定から、ParticipantRegistry に登録する個体（ID 付き）を作る" },
  "処理": [
    "周期・初期位相・seed・勝利機会優先を search_config_hash に入れる（周期と位相は棋譜 metadata の材料になる）",
    "種別は classical、層は raw、family と model_id は kObakeNanaRegistryId にする",
    "orchestrator と時間制御の hash を作り、個体 ID を生成する"
  ],
  "引数": { "config": "昼夜と乱数の設定" },
  "戻り値": { "participant": "ID と config hash を設定した個体" },
  "副作用": { "なし": "引数と外部の状態を変更しない" },
  "エラー": { "std::invalid_argument": "config.period が 0（#467 の周期は暫定 preset #498 で、0 は不可）" }
}
*/
[[nodiscard]] best::Participant make_obake_nana_participant(const ObakeNanaConfig& config = {});

/*
{
  "責務": { "register_obake_nana_participant": "個体を作って共通 ParticipantRegistry へ登録する" },
  "処理": [
    "make_obake_nana_participant で個体を作る",
    "registry へ登録する。同じ ID が登録済みなら ParticipantRegistry が拒否する"
  ],
  "引数": { "registry": "登録先の共通 Registry", "config": "個体の設定" },
  "戻り値": { "participant": "登録した個体" },
  "副作用": { "registry": "個体が1件追加される" },
  "エラー": { "std::invalid_argument": "同じ ID が登録済み、または個体が不正、または config.period が 0" }
}
*/
best::Participant register_obake_nana_participant(best::ParticipantRegistry& registry,
                                                  const ObakeNanaConfig& config = {});

/*
{
  "責務": { "obake_nana_league_metadata": "夜のおばけ なな の周期と初期位相を、棋譜・リーグ記録の metadata 用の key と値にする" },
  "処理": [
    "周期を十進の文字列にする",
    "初期位相を night または day の固定名にする"
  ],
  "引数": { "config": "昼夜の設定" },
  "戻り値": { "metadata": "key から値への map（period と initial_phase を含む）" },
  "副作用": { "なし": "引数を変更しない" },
  "エラー": { "なし": "周期の検証は呼び出し側の make_obake_nana_participant で行う" }
}
*/
[[nodiscard]] std::map<std::string, std::string> obake_nana_league_metadata(const ObakeNanaConfig& config);

} // namespace kadoka::shogi::obake_nana
