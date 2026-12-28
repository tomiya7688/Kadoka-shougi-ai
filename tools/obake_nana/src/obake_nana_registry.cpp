#include "kadoka/obake_nana/obake_nana_registry.hpp"

#include <map>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace kadoka::shogi::obake_nana {

namespace {

/*
{
  "責務": {
    "search_config_map": "夜のおばけ なな の設定を hash 入力の map にする"
  },
  "処理": [
    "seed・period・初期位相・勝利機会優先の有無を文字列にして map へ入れる"
  ],
  "引数": {
    "config": "夜のおばけ なな の設定"
  },
  "戻り値": {
    "map": "設定名から値の文字列への map"
  },
  "副作用": [],
  "エラー": []
}
*/
std::map<std::string, std::string> search_config_map(const ObakeNanaConfig& config) {
    std::map<std::string, std::string> out;
    out["seed"] = std::to_string(config.seed);
    out["period"] = std::to_string(config.period);
    // 初期位相は夜を 0、昼を 1 として保存する（保存形式を変えないため固定の数値にする）
    out["initial_phase"] = config.initial_phase == Phase::Night ? "0" : "1";
    out["prefer_win_opportunity"] = config.prefer_win_opportunity ? "1" : "0";
    return out;
}

} // namespace

kadoka::best::Participant make_obake_nana_participant(const ObakeNanaConfig& config) {
    if (config.period == 0)
        throw std::invalid_argument("obake_nana: period must be positive");
    kadoka::best::Participant participant;
    participant.kind = kadoka::best::ParticipantKind::classical;
    participant.family = "obake_nana";
    participant.layer = kadoka::best::LayerType::raw;
    participant.model_id = "obake_nana";
    participant.model_version = "1";
    participant.search_config_hash = kadoka::best::compute_config_hash(search_config_map(config));
    // オーケストレーターと時間制御を使わない個体なので、固定の none を hash の入力にする
    participant.orchestrator_config_hash = kadoka::best::compute_config_hash({{"orchestrator", "none"}});
    participant.time_control_config_hash = kadoka::best::compute_config_hash({{"time_control", "none"}});
    const std::vector<std::string> problems = kadoka::best::validate_participant(participant);
    if (!problems.empty())
        throw std::invalid_argument("obake_nana: invalid participant: " + problems.front());
    participant.id = kadoka::best::participant_id(participant);
    return participant;
}

kadoka::best::ParticipantId register_obake_nana(kadoka::best::ParticipantRegistry& registry,
                                                const ObakeNanaConfig& config) {
    kadoka::best::Participant participant = make_obake_nana_participant(config);
    kadoka::best::ParticipantId id = participant.id;
    registry.register_participant(std::move(participant));
    return id;
}

} // namespace kadoka::shogi::obake_nana
