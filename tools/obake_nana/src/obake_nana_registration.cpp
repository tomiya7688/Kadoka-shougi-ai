#include "kadoka/obake_nana/obake_nana_registration.hpp"

#include "kadoka/best/manifest.hpp"

#include <stdexcept>
#include <string>
#include <utility>

namespace kadoka::shogi::obake_nana {

namespace {

/*
{
  "責務": { "phase_name": "初期位相を棋譜 metadata 用の固定名にする" },
  "引数": { "phase": "位相" },
  "戻り値": { "name": "night または day" }
}
*/
const char* phase_name(Phase phase) {
    return phase == Phase::Night ? "night" : "day";
}

/*
{
  "責務": { "config_map": "設定を ParticipantRegistry の config map にする（hash の材料）" },
  "処理": [
    "周期・初期位相・seed・勝利機会優先を key と値の組にする",
    "勝利機会優先は on または off の固定名にする"
  ],
  "引数": { "config": "昼夜の設定" },
  "戻り値": { "map": "config map" },
  "副作用": { "なし": "引数を変更しない" },
  "エラー": { "なし": "周期 0 の検証は呼び出し側で行う" }
}
*/
std::map<std::string, std::string> config_map(const ObakeNanaConfig& config) {
    return {
        {"period", std::to_string(config.period)},
        {"initial_phase", phase_name(config.initial_phase)},
        {"seed", std::to_string(config.seed)},
        {"prefer_win_opportunity", config.prefer_win_opportunity ? "on" : "off"},
        {"selection", "seeded_tie_break_over_legal_moves"},
    };
}

} // namespace

/*
{
  "責務": { "make_obake_nana_participant": "夜のおばけ なな の設定から、ParticipantRegistry に登録する個体（ID 付き）を作る" },
  "引数": { "config": "昼夜と乱数の設定" },
  "戻り値": { "participant": "ID と config hash を設定した個体" },
  "エラー": { "std::invalid_argument": "config.period が 0" }
}
*/
best::Participant make_obake_nana_participant(const ObakeNanaConfig& config) {
    if (config.period == 0) {
        throw std::invalid_argument("obake nana period must be positive");
    }
    best::Participant participant;
    participant.kind = best::ParticipantKind::classical;
    participant.family = std::string(kObakeNanaFamily);
    participant.layer = best::LayerType::raw;
    participant.model_id = std::string(kObakeNanaRegistryId);
    participant.model_version = "v1";
    participant.search_config_hash = best::compute_config_hash(config_map(config));
    // 単一の Engine で動かすため、オーケストレータは無し（#467 の基本版）。
    participant.orchestrator_config_hash = best::compute_config_hash({{"mode", "none"}});
    participant.time_control_config_hash = best::compute_config_hash({{"limit", "node_or_time_limit"}});
    participant.id = best::participant_id(participant);
    return participant;
}

/*
{
  "責務": { "register_obake_nana_participant": "個体を作って共通 ParticipantRegistry へ登録する" },
  "引数": { "registry": "登録先の共通 Registry", "config": "個体の設定" },
  "戻り値": { "participant": "登録した個体" },
  "副作用": { "registry": "個体が1件追加される" },
  "エラー": { "std::invalid_argument": "同じ ID が登録済み、または個体が不正、または config.period が 0" }
}
*/
best::Participant register_obake_nana_participant(best::ParticipantRegistry& registry, const ObakeNanaConfig& config) {
    best::Participant participant = make_obake_nana_participant(config);
    registry.register_participant(participant);
    return participant;
}

/*
{
  "責務": { "obake_nana_league_metadata": "夜のおばけ なな の周期と初期位相を、棋譜・リーグ記録の metadata 用の key と値にする" },
  "引数": { "config": "昼夜の設定" },
  "戻り値": { "metadata": "period と initial_phase を含む map" },
  "副作用": { "なし": "引数を変更しない" }
}
*/
std::map<std::string, std::string> obake_nana_league_metadata(const ObakeNanaConfig& config) {
    return {
        {"period", std::to_string(config.period)},
        {"initial_phase", phase_name(config.initial_phase)},
    };
}

} // namespace kadoka::shogi::obake_nana
