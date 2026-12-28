#include "kadoka/random_family/random_family_registry.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <map>
#include <sstream>
#include <string>

namespace kadoka::random_family {

namespace {

/* {"責務": "format_double: 実数を、往復しても同じ値に戻る桁数の文字列にする（config hash の入力を一意にするため）", "処理": ["1: 有効桁17の表記にする"], "引数": {"value": "実数"}, "戻り値": {"text": "文字列"}, "副作用": "なし", "エラー": "なし"} */
std::string format_double(double value) {
    std::ostringstream out;
    out.precision(17);
    out << value;
    return out.str();
}

/* {"責務": "join_numbers: 数値の列を区切り文字 , でつないだ文字列にする", "処理": ["1: 各値を format_double で文字列にして , で連結する"], "引数": {"values": "実数の列"}, "戻り値": {"text": "連結した文字列"}, "副作用": "なし", "エラー": "なし"} */
template <typename Container> std::string join_numbers(const Container& values) {
    std::string text;
    for (const auto value : values) {
        if (!text.empty())
            text += ",";
        text += format_double(static_cast<double>(value));
    }
    return text;
}

/* {"責務": "avoid_preset_name: 悪手回避の preset を config hash 用の名前にする", "処理": ["1: 3種を固定名に対応付ける"], "引数": {"preset": "悪手回避の強さ"}, "戻り値": {"name": "固定名"}, "副作用": "なし", "エラー": "なし"} */
std::string avoid_preset_name(AvoidPreset preset) {
    switch (preset) {
    case AvoidPreset::Loose:
        return "loose";
    case AvoidPreset::Standard:
        return "standard";
    case AvoidPreset::Strict:
        return "strict";
    }
    return "unknown";
}

/* {"責務": "search_config_map: 方式の再現に効く全パラメータを、hash 用の名前付き設定mapにする", "処理": ["1: 方式名と探索・評価・分布の各パラメータを文字列にして並べる", "2: 対局ごとの識別子（participant_id・game_id）は入れない"], "引数": {"config": "検証済みの設定"}, "戻り値": {"map": "名前と値の設定map"}, "副作用": "なし", "エラー": "なし"} */
std::map<std::string, std::string> search_config_map(const RandomFamilyConfig& config) {
    return {
        {"family", std::string(family_name(config.family))},
        {"global_seed", std::to_string(config.global_seed)},
        {"child_depth", std::to_string(config.child_depth)},
        {"node_limit", std::to_string(config.node_limit)},
        {"avoid_preset", avoid_preset_name(config.avoid_preset)},
        {"softmax_temperature", format_double(config.softmax_temperature)},
        {"top_k", std::to_string(config.top_k)},
        {"adaptive_top_k", config.adaptive_top_k ? "true" : "false"},
        {"adaptive_margin", std::to_string(config.adaptive_margin)},
        {"epsilon", format_double(config.epsilon)},
        {"rank_lambda", format_double(config.rank_lambda)},
        {"confidence_scale", format_double(config.confidence_scale)},
        {"confidence_max_epsilon", format_double(config.confidence_max_epsilon)},
        {"phase_epsilon", join_numbers(config.phase_epsilon)},
        {"opening_plies_end", std::to_string(config.opening_plies_end)},
        {"endgame_start_ply", std::to_string(config.endgame_start_ply)},
        {"budget_min_depth", std::to_string(config.budget_min_depth)},
        {"budget_max_depth", std::to_string(config.budget_max_depth)},
        {"evaluator_alpha", join_numbers(config.evaluator_alpha)},
        {"opening_min_plies", std::to_string(config.opening_min_plies)},
        {"opening_max_plies", std::to_string(config.opening_max_plies)},
        {"branch_plies", join_numbers(config.branch_plies)},
        {"root_sample_size", std::to_string(config.sites.root.sample_size)},
        {"leaf_noise_amplitude", std::to_string(config.sites.leaf.noise_amplitude)},
        {"selection_random", config.sites.selection.enabled ? "true" : "false"},
    };
}

} /* namespace */

/* {"責務": "registrable_families: Registry へ登録する対象の方式（R0〜R12）を、定義順に返す", "引数": {}, "戻り値": {"families": "R0〜R12 の方式の列"}} */
std::vector<Family> registrable_families() {
    return {
        Family::Uniform,
        Family::RandomAvoid,
        Family::Softmax,
        Family::TopK,
        Family::EpsilonGreedy,
        Family::RankRandom,
        Family::ConfidenceRandom,
        Family::PhaseRandom,
        Family::SearchBudgetRandom,
        Family::EvaluatorMix,
        Family::Persona,
        Family::OpeningRandom,
        Family::BranchRandom,
    };
}

/* {"責務": "make_random_family_participant: 設定から ParticipantRegistry に登録する競技個体を作る", "引数": {"config": "方式と全パラメータ"}, "戻り値": {"participant": "config hash と ID を設定した個体"}} */
best::Participant make_random_family_participant(const RandomFamilyConfig& config) {
    /* 設定の検証を選択器に任せる（範囲外は invalid_argument）。 */
    const RandomFamilySelector selector(config);
    const RandomFamilyConfig& checked = selector.config();

    best::Participant participant;
    participant.kind = best::ParticipantKind::classical;
    participant.family = std::string(family_name(checked.family));
    participant.layer = best::LayerType::raw;
    participant.model_id = participant.family;
    participant.model_version = "v1";
    participant.search_config_hash = best::compute_config_hash(search_config_map(checked));
    participant.orchestrator_config_hash = best::compute_config_hash({{"mode", "none"}});
    /* 時間制御は使わず、探索量は node_limit で決める（#323 の画面で扱う時間制御は後続）。 */
    participant.time_control_config_hash = best::compute_config_hash({{"limit", "node_limit_only"}});
    participant.id = best::participant_id(participant);
    return participant;
}

/* {"責務": "register_random_family_participant: 個体を作って共通 ParticipantRegistry へ登録する", "引数": {"registry": "登録先の共通 Registry", "config": "方式と全パラメータ"}, "戻り値": {"participant": "登録した個体"}} */
best::Participant register_random_family_participant(best::ParticipantRegistry& registry,
                                                     const RandomFamilyConfig& config) {
    best::Participant participant = make_random_family_participant(config);
    registry.register_participant(participant);
    return participant;
}

} /* namespace kadoka::random_family */
