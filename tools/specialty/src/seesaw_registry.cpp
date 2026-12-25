#include "kadoka/specialty/seesaw_registry.hpp"

#include <map>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace kadoka::specialty::seesaw {

namespace {

// 数値を設定 hash 用に、同じ値が必ず同じ文字列になる形（17桁）へ変換する
std::string number_text(double value) {
    std::ostringstream out;
    out.precision(17);
    out << value;
    return out.str();
}

/*
{
  "責務": {
    "search_config_map": "Pure/Reference の探索設定を hash 入力の map にする"
  },
  "処理": [
    "成分の重みを name=値 で並べる",
    "preset・深さ・集約・割引・閾値を文字列にして map へ入れる"
  ],
  "引数": {
    "config": "探索設定"
  },
  "戻り値": {
    "map": "設定名から値の文字列への map"
  },
  "副作用": [],
  "エラー": []
}
*/
std::map<std::string, std::string> search_config_map(const SeesawPolicyConfig& config) {
    std::map<std::string, std::string> out;
    out["weight_piece"] = number_text(config.weights.piece);
    out["weight_ownership"] = number_text(config.weights.ownership);
    out["weight_shape"] = number_text(config.weights.shape);
    out["weight_control"] = number_text(config.weights.control);
    out["weight_mobility"] = number_text(config.weights.mobility);
    out["preset"] = std::to_string(static_cast<int>(config.preset));
    out["depth"] = std::to_string(config.depth);
    out["lookahead_mode"] = std::to_string(static_cast<int>(config.mode));
    out["discount"] = number_text(config.discount);
    out["near_equal_epsilon"] = number_text(config.near_equal_epsilon);
    out["survival_loss_limit"] = number_text(config.survival_loss_limit);
    return out;
}

} // namespace

kadoka::best::Participant make_seesaw_participant(const SeesawReference& reference) {
    kadoka::best::Participant participant;
    participant.kind = kadoka::best::ParticipantKind::classical;
    participant.family = "seesaw";
    participant.layer = kadoka::best::LayerType::raw;
    participant.model_id = std::string(reference.id);
    participant.model_version = "1";
    participant.search_config_hash = kadoka::best::compute_config_hash(search_config_map(reference.config));
    // オーケストレーターと時間制御を使わない個体なので、固定の none を hash の入力にする
    participant.orchestrator_config_hash = kadoka::best::compute_config_hash({{"orchestrator", "none"}});
    participant.time_control_config_hash = kadoka::best::compute_config_hash({{"time_control", "none"}});
    const std::vector<std::string> problems = kadoka::best::validate_participant(participant);
    if (!problems.empty())
        throw std::invalid_argument("seesaw: invalid participant: " + problems.front());
    participant.id = kadoka::best::participant_id(participant);
    return participant;
}

std::size_t register_seesaw_references(kadoka::best::ParticipantRegistry& registry) {
    std::size_t count = 0;
    for (const SeesawReference& reference : seesaw_references()) {
        registry.register_participant(make_seesaw_participant(reference));
        ++count;
    }
    return count;
}

} // namespace kadoka::specialty::seesaw
