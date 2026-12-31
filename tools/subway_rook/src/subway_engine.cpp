#include "kadoka/subway/subway_engine.hpp"

#include "kadoka/subway/root_search.hpp"

#include <algorithm>
#include <stdexcept>
#include <string>
#include <vector>

namespace kadoka::shogi::subway {

namespace {

/*
{
  "責務": { "state_name": "Railway State を説明用の名前にする" },
  "引数": { "state": "Railway State" },
  "戻り値": { "name": "英字の名前" }
}
*/
const char* state_name(RailwayState state) {
    switch (state) {
    case RailwayState::StationBuilding:
        return "station_building";
    case RailwayState::Descending:
        return "descending";
    case RailwayState::Underground:
        return "underground";
    case RailwayState::Transfer:
        return "transfer";
    case RailwayState::TerminalApproach:
        return "terminal_approach";
    case RailwayState::SurfaceAttack:
        return "surface_attack";
    case RailwayState::BlockedLine:
        return "blocked_line";
    case RailwayState::Rerouting:
        return "rerouting";
    case RailwayState::Descendant:
        return "descendant";
    case RailwayState::Outside:
        return "outside";
    }
    return "unknown";
}

/*
{
  "責務": { "route_bonus": "指した後の局面の最良路線と Territory の親和性から、根手の加点（cp）を求める" },
  "処理": [
    "最良の路線の RouteScore を除数で割り、上限で切る。路線が無ければ 0（路線を捨てる）",
    "版が統合なら、Territory の親和性を除数で割り、上限で切って足す"
  ],
  "引数": {
    "child": "根手を指した後の局面",
    "color": "地下鉄飛車を見る側（根の手番側）",
    "options": "探索の設定"
  },
  "戻り値": { "bonus": "加点（cp）。上限を超えない" }
}
*/
int route_bonus(const Position& child, Color color, const SubwayOptions& options) {
    int bonus = 0;
    const std::vector<RookRoute> routes = plan_routes(child, color, options.weights);
    if (!routes.empty()) {
        const int raw = routes.front().route_score / options.route_score_divisor;
        bonus += std::clamp(raw, -options.route_bonus_cap_cp, options.route_bonus_cap_cp);
    }
    if (options.variant == SubwayVariant::Territory) {
        const TerritoryFeatures features = extract_territory(child, color);
        bonus += std::min(features.affinity_cp / options.route_score_divisor, options.affinity_cap_cp);
    }
    return bonus;
}

} // namespace

/*
{
  "責務": { "SubwayEngine": "探索の設定を保持して探索器を作る" },
  "引数": { "options": "探索の設定" },
  "戻り値": { "engine": "作った探索器" },
  "エラー": { "std::invalid_argument": "depth が1未満、default_node_limit が1未満、各上限・除数・margin が範囲外" }
}
*/
SubwayEngine::SubwayEngine(SubwayOptions options) : options_(options) {
    if (options_.depth < 1) {
        throw std::invalid_argument("depth must be at least 1");
    }
    if (options_.default_node_limit < 1) {
        throw std::invalid_argument("default_node_limit must be at least 1");
    }
    if (options_.route_bonus_cap_cp < 0 || options_.affinity_cap_cp < 0 || options_.safety_margin_cp < 0) {
        throw std::invalid_argument("caps and safety margin must be non-negative");
    }
    if (options_.route_score_divisor < 1) {
        throw std::invalid_argument("route_score_divisor must be at least 1");
    }
}

/*
{
  "責務": { "name": "Engine の表示名（Registry ID）を返す" },
  "戻り値": { "name": "版に対応する ID" }
}
*/
std::string SubwayEngine::name() const {
    return std::string(options_.variant == SubwayVariant::Territory ? kSubwayTerritoryId : kSubwayRoutePlannerId);
}

/*
{
  "責務": { "search": "局面の根手を地下鉄言霊線の評価で選ぶ" },
  "処理": [
    "局面の Railway State を説明に入れる",
    "select_with_safety_floor で、安全床の内側の根手に路線の加点を足して最良を選ぶ"
  ],
  "引数": {
    "position": "探索する局面（変更しない）",
    "limits": "探索の制限"
  },
  "戻り値": { "result": "合法手・評価値・ノード数・深さ・説明" }
}
*/
shogi::SearchResult SubwayEngine::search(const Position& position, const SearchLimits& limits) {
    const Color side = position.side_to_move();
    const RailwayState state = classify_railway_state(extract_territory(position, side), RouteProgress::None, false);
    const std::string label = name() + " state=" + state_name(state);
    return select_with_safety_floor(
        position, limits, options_.depth, options_.default_node_limit, options_.safety_margin_cp, label,
        [&](const Position& child, const Move&) { return route_bonus(child, side, options_); });
}

/*
{
  "責務": { "make_subway_participant": "設定から Registry に登録する地下鉄言霊線の競技個体を作る" },
  "処理": [
    "family と model_id に版の ID を入れ、種別 classical・層 raw にする",
    "版・depth・上限・重みを search_config_hash に入れる",
    "orchestrator と時間設定の hash を作り、個体 ID を生成する"
  ],
  "引数": { "options": "探索の設定" },
  "戻り値": { "participant": "config hash と ID を設定した個体" }
}
*/
kadoka::best::Participant make_subway_participant(const SubwayOptions& options) {
    const std::string id = SubwayEngine(options).name();
    kadoka::best::Participant participant;
    participant.kind = kadoka::best::ParticipantKind::classical;
    participant.family = id;
    participant.layer = kadoka::best::LayerType::raw;
    participant.model_id = id;
    participant.model_version = "v1";
    participant.search_config_hash = kadoka::best::compute_config_hash({
        {"variant", id},
        {"depth", std::to_string(options.depth)},
        {"default_node_limit", std::to_string(options.default_node_limit)},
        {"route_bonus_cap_cp", std::to_string(options.route_bonus_cap_cp)},
        {"route_score_divisor", std::to_string(options.route_score_divisor)},
        {"affinity_cap_cp", std::to_string(options.affinity_cap_cp)},
        {"safety_margin_cp", std::to_string(options.safety_margin_cp)},
        {"weight_weakness", std::to_string(options.weights.weakness)},
        {"weight_flexibility", std::to_string(options.weights.flexibility)},
        {"weight_surprise", std::to_string(options.weights.surprise)},
        {"weight_tempo", std::to_string(options.weights.tempo)},
        {"weight_blockage", std::to_string(options.weights.blockage)},
        {"evaluator", "material"},
    });
    participant.orchestrator_config_hash = kadoka::best::compute_config_hash({{"mode", "none"}});
    participant.time_control_config_hash = kadoka::best::compute_config_hash({{"limit", "node_or_time_limit"}});
    participant.id = kadoka::best::participant_id(participant);
    return participant;
}

} // namespace kadoka::shogi::subway
