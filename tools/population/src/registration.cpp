#include "kadoka/population/registration.hpp"

#include "kadoka/best/manifest.hpp"

#include <map>
#include <utility>

namespace kadoka::population {

namespace {

/* {
  "責務": "search_label: 探索方法の名前を config map 用に返す（engine の identity と同じ名前）",
  "処理": ["1: 種類から固定の名前を選ぶ"],
  "引数": {"kind": "探索方法"},
  "戻り値": "名前",
  "副作用": "なし",
  "エラー": "なし"
} */
std::string search_label(SearchKind kind) {
    switch (kind) {
    case SearchKind::PureCountGreedy:
        return "greedy";
    case SearchKind::AlphaBeta:
        return "alphabeta";
    case SearchKind::Pvs:
        return "pvs";
    }
    return "unknown";
}

/* {
  "責務": "search_map: 探索と評価の設定を config map にする",
  "処理": ["1: 探索の種類・深さ・段階の深さ・ノード上限・リスクを入れる", "2: 評価の種類・個体数の重み・玉安全点を入れる"],
  "引数": {"config": "設定"},
  "戻り値": "config map",
  "副作用": "なし",
  "エラー": "なし"
} */
std::map<std::string, std::string> search_map(const SakeyoiConfig& config) {
    return {
        {"search", search_label(config.search)},
        {"evaluator", config.evaluator == EvaluatorKind::Learned ? "learned" : "population"},
        {"base_depth", std::to_string(config.base_depth)},
        {"phase_depth", config.phase_depth ? "on" : "off"},
        {"node_limit", std::to_string(config.node_limit)},
        {"risk", config.risk == RiskMode::Adaptive ? "adaptive" : "fixed"},
        {"per_piece", std::to_string(config.weights.per_piece)},
        {"correction_percent", std::to_string(config.weights.piece_value_correction_percent)},
        {"king_safety_percent", std::to_string(config.king_safety_percent)},
    };
}

/* {
  "責務": "time_map: 時間制御の設定を config map にする",
  "処理": ["1: 時間の基準（なしなら none）を入れる", "2: 段階ごとの時間の割合（序盤・中盤・終盤）を入れる"],
  "引数": {"config": "設定"},
  "戻り値": "config map",
  "副作用": "なし",
  "エラー": "なし"
} */
std::map<std::string, std::string> time_map(const SakeyoiConfig& config) {
    return {
        {"time_budget_ms", config.time_budget_ms ? std::to_string(*config.time_budget_ms) : std::string("none")},
        // 段階ごとの割合は engine.cpp の phase_time_percent と同じ値（#325 仮の値）。
        {"phase_time_percent", "50/100/150"},
    };
}

} // namespace

/* {
  "責務": "make_participant: 酒酔いアメーバの設定から、ParticipantRegistry の個体（ID 付き）を作る",
  "処理": ["1: 探索・時間制御・オーケストレータの設定をそれぞれ config map にして config_hash を作る", "2: model_id と model_version を決める（学習型は重みの digest）", "3: 種別は学習型なら experimental、それ以外は classical にする", "4: participant_id で ID を作って個体に入れる"],
  "引数": {"name": "参照変種の登録名（公式は kSakeyoiAmebaId）", "config": "設定", "model_digest": "学習型のモデルの digest（使わないなら空）"},
  "戻り値": "ID を含む有効な個体",
  "副作用": "なし",
  "エラー": "config map が不正な UTF-8 なら std::invalid_argument（通常は起きない）"
} */
best::Participant make_participant(std::string_view name, const SakeyoiConfig& config, std::string_view model_digest) {
    const bool learned = config.evaluator == EvaluatorKind::Learned;
    best::Participant participant;
    participant.kind = learned ? best::ParticipantKind::experimental : best::ParticipantKind::classical;
    participant.family = std::string(kSakeyoiFamily);
    participant.layer = best::LayerType::raw;
    participant.model_id = learned ? "population-forecast" : std::string(name);
    participant.model_version = learned && !model_digest.empty() ? std::string(model_digest) : "v1";
    participant.search_config_hash = best::compute_config_hash(search_map(config));
    // 単一のエンジンで動かすため、オーケストレータは無し（#325 の仮の構成）。
    participant.orchestrator_config_hash = best::compute_config_hash({{"orchestrator", "none"}});
    participant.time_control_config_hash = best::compute_config_hash(time_map(config));
    participant.id = best::participant_id(participant);
    return participant;
}

/* {
  "責務": "registered_sakeyoi_participants: 公式AIと参照変種（Pure/Reference）の全個体を、登録順に作る",
  "処理": ["1: 公式AIの設定（Pvs・適応リスク・時間制御なし）で個体を作る", "2: reference_variants の各変種を個体にする"],
  "引数": {},
  "戻り値": "個体の列（公式AIが先頭）",
  "副作用": "なし",
  "エラー": "なし"
} */
std::vector<best::Participant> registered_sakeyoi_participants() {
    SakeyoiConfig official;
    official.search = SearchKind::Pvs;
    official.risk = RiskMode::Adaptive;
    std::vector<best::Participant> out;
    out.push_back(make_participant(kSakeyoiAmebaId, official, ""));
    for (const auto& variant : reference_variants())
        out.push_back(make_participant(variant.name, variant.config, ""));
    return out;
}

/* {
  "責務": "register_sakeyoi_participants: 酒酔いアメーバの個体を Registry に登録する",
  "処理": ["1: registered_sakeyoi_participants の各個体を登録する", "2: 重複 ID は ParticipantRegistry が拒否する（二重登録の検出）"],
  "引数": {"registry": "登録先の Registry"},
  "戻り値": "登録した個体数",
  "副作用": "registry に個体を追加する",
  "エラー": "重複や不正な個体は ParticipantRegistry の例外（std::invalid_argument）"
} */
std::size_t register_sakeyoi_participants(best::ParticipantRegistry& registry) {
    std::size_t count = 0;
    for (auto& participant : registered_sakeyoi_participants()) {
        registry.register_participant(std::move(participant));
        ++count;
    }
    return count;
}

} // namespace kadoka::population
