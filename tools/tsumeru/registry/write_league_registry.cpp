/* {
  "責務": { "kadoka_tsumeru_write_registry（#196）": "つめるやつの既定の設定の個体を、共通 ParticipantRegistry の保存形式で標準出力に書く" },
  "依存": ["kadoka/tsumeru/tsumeru_participant.hpp（個体）", "kadoka/best/participant_registry.hpp（保存形式）"],
  "使い方": ["kadoka_tsumeru_write_registry > tools/tsumeru/registry/participants.v1.tsv で登録簿を作り直す"],
  "出力": "kadoka.participant_registry.v1 の tab 区切りテキスト",
  "補足": ["登録簿の内容は、テスト kadoka_tsumeru_registry_file_test が既定の設定の個体と照合する"]
} */

#include "kadoka/best/participant_registry.hpp"
#include "kadoka/tsumeru/tsumeru_engine.hpp"
#include "kadoka/tsumeru/tsumeru_participant.hpp"

#include <iostream>

/* {
  "責務": { "main": "既定の設定のつめるやつの個体を登録し、保存形式を標準出力に書く" },
  "処理": ["既定の TsumeruEngineConfig から個体を作る", "ParticipantRegistry に登録する", "serialize_registry の結果を書く"],
  "引数": { "argc": "引数の数（使わない）", "argv": "引数（使わない）" },
  "戻り値": { "exit_code": "成功なら 0" },
  "副作用": "標準出力に書く",
  "エラー": "個体が不正なら std::invalid_argument を送出する（プロセスは異常終了する）"
} */
int main() {
    kadoka::best::ParticipantRegistry registry;
    registry.register_participant(
        kadoka::tsumeru::make_tsumeru_participant(kadoka::tsumeru::TsumeruEngineConfig{}));
    std::cout << kadoka::best::serialize_registry(registry);
    return 0;
}
