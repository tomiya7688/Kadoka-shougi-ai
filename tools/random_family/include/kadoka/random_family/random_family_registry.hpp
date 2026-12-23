#pragma once

/* {"責務": "Random Family（Issue #352）の選択器を共通の ParticipantRegistry へ登録可能な競技個体にする。R0〜R12 の各方式を、設定のhashを含む個体ID付きで作り、登録・検証に使う", "依存": ["kadoka_shogi_random_family（選択器と設定の検証）", "kadoka_shogi_best_manifest（ParticipantRegistry と config hash）"], "補足": "設計は doc/ai/RANDOM_FAMILY_V1.md。対局ハーネスへの接続は #351（MINOR比較）と #323（画面）の後続で、本ヘッダの範囲外"} */

#include "kadoka/best/participant_registry.hpp"
#include "kadoka/random_family/random_family.hpp"

#include <vector>

namespace kadoka::random_family {

/* {"責務": "registrable_families: Registry へ登録する対象の方式（R0〜R12）を、定義順に返す", "処理": ["1: 13方式を Family の定義順に並べる"], "引数": {}, "戻り値": {"families": "R0〜R12 の方式の列"}, "副作用": "なし", "エラー": "なし"} */
[[nodiscard]] std::vector<Family> registrable_families();

/* {"責務": "make_random_family_participant: 設定から ParticipantRegistry に登録する競技個体を作る（対局ごとの participant_id と game_id は個体IDに含めない）", "処理": ["1: 設定を RandomFamilySelector で検証する（範囲外は invalid_argument）", "2: family と model_id に方式の機械名を入れ、種別 classical・層 raw・model_version v1 にする", "3: 方式のパラメータ全体（global_seed を含む）から search_config_hash を作る", "4: orchestrator と時間制御の hash を作り、個体IDを生成する"], "引数": {"config": "方式と全パラメータ"}, "戻り値": {"participant": "config hash と ID を設定した個体"}, "副作用": "なし", "エラー": "設定が範囲外なら invalid_argument"} */
[[nodiscard]] best::Participant make_random_family_participant(const RandomFamilyConfig& config);

/* {"責務": "register_random_family_participant: 個体を作って共通 ParticipantRegistry へ登録する", "処理": ["1: make_random_family_participant で個体を作る", "2: Registry へ登録する（同じIDが既にあれば拒否する）"], "引数": {"registry": "登録先の共通 Registry", "config": "方式と全パラメータ"}, "戻り値": {"participant": "登録した個体"}, "副作用": "registry に個体が追加される", "エラー": "設定が範囲外、または同じIDが登録済みなら invalid_argument"} */
best::Participant register_random_family_participant(best::ParticipantRegistry& registry,
                                                     const RandomFamilyConfig& config);

} /* namespace kadoka::random_family */
