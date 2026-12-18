#include "kadoka/yuki/yuki_participant.hpp"

namespace kadoka::yuki {

std::string search_config_hash(const YukiOptions& o) {
    const auto flag = [](bool b) { return std::string(b ? "1" : "0"); };
    return best::compute_config_hash({{"search", "yuki_pvs"},
                                      {"tt_mb", std::to_string(o.tt_mb)},
                                      {"use_tt", flag(o.use_tt)},
                                      {"pvs", flag(o.pvs)},
                                      {"aspiration", flag(o.aspiration)},
                                      {"aspiration_window_cp", std::to_string(o.aspiration_window_cp)},
                                      {"quiescence", flag(o.quiescence)},
                                      {"qsearch_max_ply", std::to_string(o.qsearch_max_ply)},
                                      {"lmr", flag(o.lmr)},
                                      {"null_move", flag(o.null_move)},
                                      {"futility", flag(o.futility)},
                                      {"check_extension", flag(o.check_extension)},
                                      {"history_heuristic", flag(o.history_heuristic)}});
}

best::Participant make_yuki_participant(const std::string& model_version, const YukiOptions& options,
                                        const std::string& time_control) {
    best::Participant p;
    p.kind = best::ParticipantKind::classical;
    p.family = "yuki";
    p.layer = best::LayerType::raw;
    p.model_id = "yuki.nnue.king_bucket9";
    p.model_version = model_version;
    p.search_config_hash = search_config_hash(options);
    p.orchestrator_config_hash =
        best::compute_config_hash({{"mode", "single_expert"}, {"feature_set", kFeatureSetName}});
    p.time_control_config_hash = best::compute_config_hash({{"time_control", time_control}});
    p.id = best::participant_id(p);
    return p;
}

} // namespace kadoka::yuki
