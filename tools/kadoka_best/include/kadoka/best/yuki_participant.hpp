#pragma once

#include "kadoka/best/participant_registry.hpp"

#include <string>
#include <string_view>
#include <vector>

namespace kadoka::best {

/* {
  "責務": "[YukiPoolEntry: 公式ユキムラの AI Pool 登録記録（重みの sha256 と各設定 hash）を保持する。重みの計算本体は含めない]",
  "フィールド": "[weight_sha256: 重みファイルの sha256:<64桁小文字hex>] [search_config_hash: 探索設定の config hash] [orchestrator_config_hash: orchestrator 設定の config hash] [time_control_config_hash: 時間制御設定の config hash]",
  "補足": "[値は yuki_pool.py が作る登録記録か呼出し側が与える。学習済み重みは #305 の依存のため既定の値は持たない]"
} */
struct YukiPoolEntry {
    std::string weight_sha256;
    std::string search_config_hash;
    std::string orchestrator_config_hash;
    std::string time_control_config_hash;
};

/* {
  "責務": "[yuki_model_version: 重みの sha256 から個体の model_version（ASCII token）を決める]",
  "引数": "[weight_sha256: sha256:<hex> 形式の重み hash]",
  "戻り値": "[sha256-<hex> 形式の model_version。':' は token に使えないため '-' に置き換える]",
  "処理": "[1: 接頭辞 sha256: を sha256- に置き換える 2: 置き換えた文字列を返す]"
} */
[[nodiscard]] std::string yuki_model_version(const std::string& weight_sha256);

/* {
  "責務": "[validate_yuki_pool_entry: 登録記録が公式ユキムラの個体として登録可能かを検査する]",
  "引数": "[entry: 検査する登録記録]",
  "戻り値": "[問題がなければ空、それ以外は人間向けエラー一覧]",
  "処理": "[1: 重み hash の形式を検査する 2: 重み hash が正しい時だけ個体の model_version を作る 3: 設定 hash を含めて validate_participant で検査し、全エラーを集める]"
} */
[[nodiscard]] std::vector<std::string> validate_yuki_pool_entry(const YukiPoolEntry& entry);

/* {
  "責務": "[make_yuki_participant: 登録記録から公式ユキムラの競技個体（ID 付き）を作る]",
  "引数": "[entry: 検証済みの登録記録]",
  "戻り値": "[kind=experimental、family=yuki、layer=full、model_id=official.yuki の個体。IDは participant_id で生成済み]",
  "処理": "[1: 登録記録を検証し不正なら例外 2: 固定の系統情報と重み由来の model_version を設定する 3: participant_id で ID を生成する]",
  "エラー": "[登録記録が不正なら std::invalid_argument]"
} */
[[nodiscard]] Participant make_yuki_participant(const YukiPoolEntry& entry);

/* {
  "責務": "[register_yuki_participant: 登録記録から作った個体を ParticipantRegistry へ登録する]",
  "引数": "[registry: 登録先] [entry: 登録記録]",
  "戻り値": "[登録した個体の ParticipantId]",
  "処理": "[1: make_yuki_participant で個体を作る 2: register_participant で登録する（重複は invalid_argument）]",
  "副作用": "[registry に個体を1件追加する]",
  "エラー": "[不正な登録記録、または同じIDの登録済みは std::invalid_argument]"
} */
ParticipantId register_yuki_participant(ParticipantRegistry& registry, const YukiPoolEntry& entry);

/* {
  "責務": "[parse_yuki_pool_registry: yuki_pool.py が書く pool_registry.json から登録記録の一覧を復元する]",
  "引数": "[document: pool_registry.json の内容]",
  "戻り値": "[登録順の YukiPoolEntry 一覧]",
  "処理": "[1: JSON を解析し schema_version=1 を確かめる 2: 各エントリを読み、登録記録として検証する 3: 保存された model_version が重み由来の値と一致し、重複しないことを確かめる]",
  "エラー": "[構文・構造・値が不正なら std::invalid_argument]"
} */
[[nodiscard]] std::vector<YukiPoolEntry> parse_yuki_pool_registry(std::string_view document);

} // namespace kadoka::best
