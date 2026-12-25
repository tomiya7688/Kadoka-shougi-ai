#include "kadoka/subway/subway_engine.hpp"

#include "kadoka/alpha_beta/alpha_beta_search.hpp"
#include "kadoka/movegen.hpp"

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace kadoka::shogi::subway {

namespace {

// 時間上限を確認する間隔（ノード数）
constexpr std::uint64_t kClockCheckInterval = 256;

/*
{
  "責務": { "SearchBudget": "1回の探索で使うノード数と時間の上限を保持する" },
  "フィールド": {
    "node_limit": "ノード数の上限",
    "nodes": "使ったノード数",
    "deadline": "時間上限の時刻（空なら時間制限なし）",
    "exhausted": "上限に達したか"
  }
}
*/
struct SearchBudget {
    std::uint64_t node_limit = 0;
    std::uint64_t nodes = 0;
    std::optional<std::chrono::steady_clock::time_point> deadline{};
    bool exhausted = false;
};

/*
{
  "責務": { "RootCandidate": "根手1つの評価を保持する" },
  "フィールド": {
    "move": "根手",
    "material": "固定深さ minimax による材料評価（手番側の視点）",
    "total": "路線の加点を足した評価（安全床の内側でだけ比べる）"
  }
}
*/
struct RootCandidate {
    Move move{};
    int material = 0;
    int total = 0;
};

/*
{
  "責務": { "negamax": "固定深さの minimax で局面の手番側の評価を求める（αβ剪定なし）" },
  "処理": [
    "予算を確かめ、ノードを数える",
    "合法手が無ければ詰み点、深さ0なら評価関数の値",
    "子の値の最大を返す。予算切れなら値は無意味なので budget.exhausted を見る"
  ],
  "引数": {
    "position": "局面",
    "depth": "残りの深さ",
    "ply": "根からの手数",
    "evaluator": "評価関数",
    "budget": "探索の予算"
  },
  "戻り値": { "score": "手番側の視点の評価値" }
}
*/
int negamax(const Position& position, int depth, int ply, const alpha_beta::Evaluator& evaluator,
            SearchBudget& budget) {
    if (budget.exhausted) {
        return 0;
    }
    if (budget.nodes >= budget.node_limit) {
        budget.exhausted = true;
        return 0;
    }
    ++budget.nodes;
    if (budget.deadline && budget.nodes % kClockCheckInterval == 0 &&
        std::chrono::steady_clock::now() >= *budget.deadline) {
        budget.exhausted = true;
        return 0;
    }
    const auto moves = generate_legal_moves(position);
    if (moves.empty()) {
        return -alpha_beta::kMateScore + ply;
    }
    if (depth <= 0) {
        return evaluator.evaluate(position);
    }
    int best = -alpha_beta::kMateScore - 1;
    for (const Move& move : moves) {
        const Position child = position.after_move(move);
        const int score = -negamax(child, depth - 1, ply + 1, evaluator, budget);
        if (budget.exhausted) {
            return 0;
        }
        best = std::max(best, score);
    }
    return best;
}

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
    "合法手を生成し、無ければ詰みを返す",
    "各根手を minimax で評価する。予算切れの根手は捨てて止める",
    "安全床（最善の材料評価 - safety_margin_cp 未満は除外）の内側で、路線の加点を足して最良を選ぶ",
    "評価が1つも終わらなければ合法手の先頭を返す"
  ],
  "引数": {
    "position": "探索する局面（変更しない）",
    "limits": "探索の制限"
  },
  "戻り値": { "result": "合法手・評価値・ノード数・深さ・説明" }
}
*/
shogi::SearchResult SubwayEngine::search(const Position& position, const SearchLimits& limits) {
    SearchResult out;
    const Color side = position.side_to_move();
    const std::vector<Move> root_moves = generate_legal_moves(position);
    if (root_moves.empty()) {
        out.score_cp = -alpha_beta::kMateScore;
        out.info = name() + " no_legal_moves";
        return out;
    }

    const int depth = limits.depth_limit ? static_cast<int>(*limits.depth_limit) : options_.depth;
    SearchBudget budget;
    budget.node_limit =
        limits.node_limit ? *limits.node_limit : static_cast<std::uint64_t>(options_.default_node_limit);
    if (limits.time_limit) {
        budget.deadline = std::chrono::steady_clock::now() + *limits.time_limit;
    }
    const alpha_beta::MaterialEvaluator evaluator;

    std::vector<RootCandidate> candidates;
    for (const Move& move : root_moves) {
        if (budget.exhausted) {
            break;
        }
        const Position child = position.after_move(move);
        const int material = -negamax(child, depth - 1, 1, evaluator, budget);
        if (budget.exhausted) {
            break;
        }
        candidates.push_back(RootCandidate{move, material, material});
    }
    out.nodes = budget.nodes;
    out.depth = static_cast<unsigned>(depth);

    if (candidates.empty()) {
        // 時間切れ・予算切れで1つも評価できない時は、合法手の先頭を返す（合法 fallback）
        out.best_move = root_moves.front();
        out.score_cp = 0;
        out.info = name() + " depth=" + std::to_string(depth) + " stop=fallback";
        return out;
    }

    const int best_material =
        std::max_element(candidates.begin(), candidates.end(), [](const RootCandidate& lhs, const RootCandidate& rhs) {
            return lhs.material < rhs.material;
        })->material;

    // 安全床の内側の根手だけに路線の加点を足し、最良を選ぶ（同点は先に評価した手）
    std::optional<std::size_t> chosen;
    int chosen_bonus = 0;
    for (std::size_t index = 0; index < candidates.size(); ++index) {
        RootCandidate& candidate = candidates[index];
        if (candidate.material < best_material - options_.safety_margin_cp) {
            continue;
        }
        const int bonus = route_bonus(position.after_move(candidate.move), side, options_);
        candidate.total = candidate.material + bonus;
        if (!chosen || candidate.total > candidates[*chosen].total) {
            chosen = index;
            chosen_bonus = bonus;
        }
    }

    const RootCandidate& picked = candidates[chosen.value_or(0)];
    const TerritoryFeatures features = extract_territory(position, side);
    const RailwayState state = classify_railway_state(features, RouteProgress::None, false);
    out.best_move = picked.move;
    out.score_cp = picked.total;
    out.info = name() + " depth=" + std::to_string(depth) + " state=" + state_name(state) +
               " best_material=" + std::to_string(best_material) + " candidates=" + std::to_string(candidates.size()) +
               " bonus=" + std::to_string(chosen_bonus) +
               " stop=" + (budget.exhausted ? std::string("budget_exhausted") : std::string("complete"));
    return out;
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
