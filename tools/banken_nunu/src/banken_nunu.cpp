#include "kadoka/banken_nunu/banken_nunu.hpp"

// {
//   責務: [番犬ヌーヌーの縄張り・状態遷移・熟知度・手の決定・学習補助・来歴・比較検査の実装を提供する],
//   依存: [標準ライブラリのみ]
// }

#include <algorithm>
#include <cstdint>
#include <set>
#include <stdexcept>
#include <string>
#include <unordered_set>
#include <utility>
#include <vector>

namespace kadoka::banken_nunu {

namespace {

// {
//   責務: [is_prefix: 手の並び a が手の並び b の接頭辞かを判定する],
//   処理: [1: a が b より長ければ false] [2: 先頭から順に一致を確かめる]
//   引数: [a: 接頭辞の候補] [b: 基準の並び]
//   戻り値: [接頭辞なら true]
// }
bool is_prefix(const std::vector<std::string>& a, const std::vector<std::string>& b) {
    if (a.size() > b.size()) {
        return false;
    }
    return std::equal(a.begin(), a.end(), b.begin());
}

// {
//   責務: [splitmix64: seed から決定的な64ビットの値を作る],
//   処理: [1: 標準的な splitmix64 の混合を行う]
//   引数: [x: 入力]
//   戻り値: [混合した値]
// }
std::uint64_t splitmix64(std::uint64_t x) {
    x += 0x9E3779B97F4A7C15ULL;
    x = (x ^ (x >> 30)) * 0xBF58476D1CE4E5B9ULL;
    x = (x ^ (x >> 27)) * 0x94D049BB133111EBULL;
    return x ^ (x >> 31);
}

// {
//   責務: [fnv1a64: 文字列から決定的な64ビットの hash を作る],
//   処理: [1: FNV-1a の定数で1バイトずつ混ぜる]
//   引数: [text: 入力の文字列]
//   戻り値: [hash 値]
// }
std::uint64_t fnv1a64(const std::string& text) {
    std::uint64_t hash = 1469598103934665603ULL;
    for (const unsigned char c : text) {
        hash ^= c;
        hash *= 1099511628211ULL;
    }
    return hash;
}

// {
//   責務: [target_of: 熟知度の段階から目標の状態を決める],
//   処理: [1: high は IN_TERRITORY] [2: medium は NEAR_TERRITORY] [3: low は OUT_OF_TERRITORY]
//   引数: [fam: 熟知度の段階]
//   戻り値: [目標の状態]
// }
TerritoryState target_of(Familiarity fam) {
    switch (fam) {
    case Familiarity::high:
        return TerritoryState::in_territory;
    case Familiarity::medium:
        return TerritoryState::near_territory;
    case Familiarity::low:
        break;
    }
    return TerritoryState::out_of_territory;
}

// {
//   責務: [check_percent: 割合が 0 以上 100 以下かを確かめる],
//   処理: [1: 範囲外なら invalid_argument を送出する]
//   引数: [value: 割合] [name: 項目名]
//   戻り値: [なし]
//   エラー: [std::invalid_argument（範囲外のとき）]
// }
void check_percent(int value, const char* name) {
    if (value < 0 || value > 100) {
        throw std::invalid_argument(std::string(name) + " は 0 以上 100 以下にしてください");
    }
}

} // namespace

void validate_territory(const OpeningTerritory& territory) {
    if (territory.territory_id.empty()) {
        throw std::invalid_argument("territory_id は空にできません");
    }
    if (territory.max_opening_ply < 0) {
        throw std::invalid_argument("max_opening_ply は 0 以上にしてください");
    }
    if (territory.canonical_routes.empty()) {
        throw std::invalid_argument("canonical_routes は1つ以上必要です");
    }
    for (const CanonicalRoute& route : territory.canonical_routes) {
        if (route.route_id.empty()) {
            throw std::invalid_argument("route_id は空にできません");
        }
        if (route.moves.empty()) {
            throw std::invalid_argument("canonical route の手順は空にできません");
        }
    }
    for (const Anchor& anchor : territory.anchor_positions) {
        if (anchor.anchor_id.empty() || anchor.position_key.empty()) {
            throw std::invalid_argument("anchor_id と position_key は空にできません");
        }
        if (anchor.ply < 0) {
            throw std::invalid_argument("anchor の ply は 0 以上にしてください");
        }
        const bool found = std::any_of(territory.canonical_routes.begin(), territory.canonical_routes.end(),
                                       [&anchor](const CanonicalRoute& r) { return r.route_id == anchor.route_id; });
        if (!found) {
            throw std::invalid_argument("anchor の route_id が canonical_routes にありません: " + anchor.anchor_id);
        }
    }
}

DistanceCoverageScorer::DistanceCoverageScorer(int min_visits) : min_visits_(min_visits) {
    if (min_visits < 1) {
        throw std::invalid_argument("min_visits は 1 以上にしてください");
    }
}

double DistanceCoverageScorer::score(const PositionView& view) const {
    if (view.distance_to_anchor < 0) {
        return 0.0;
    }
    const double distance_factor = 1.0 / (1.0 + static_cast<double>(view.distance_to_anchor));
    const int visits = std::max(0, view.visits);
    const double coverage = std::min(1.0, static_cast<double>(visits) / static_cast<double>(min_visits_));
    return std::clamp(distance_factor * coverage, 0.0, 1.0);
}

MatchKind classify_match(const OpeningTerritory& territory, const PositionView& view, const TerritoryConfig& config) {
    // 手順が基準手順の接頭辞かを先に求める。
    bool on_route = false;
    for (const CanonicalRoute& route : territory.canonical_routes) {
        if (is_prefix(view.moves, route.moves)) {
            on_route = true;
            break;
        }
    }
    for (const Anchor& anchor : territory.anchor_positions) {
        if (anchor.position_key != view.position_key) {
            continue;
        }
        // anchor と同じ局面へ、その anchor の手順どおりに到達したときだけ exact_position とする。
        const auto route = std::find_if(territory.canonical_routes.begin(), territory.canonical_routes.end(),
                                        [&anchor](const CanonicalRoute& r) { return r.route_id == anchor.route_id; });
        if (route != territory.canonical_routes.end() && is_prefix(view.moves, route->moves)) {
            return MatchKind::exact_position;
        }
        return MatchKind::transposition;
    }
    if (on_route) {
        return MatchKind::exact_route;
    }
    if (view.distance_to_anchor >= 0 && view.distance_to_anchor <= config.near_distance) {
        return MatchKind::near;
    }
    return MatchKind::none;
}

Familiarity band_of(double score, const TerritoryConfig& config) {
    if (score >= config.high_threshold) {
        return Familiarity::high;
    }
    if (score >= config.medium_threshold) {
        return Familiarity::medium;
    }
    return Familiarity::low;
}

TerritoryTracker::TerritoryTracker(OpeningTerritory territory, TerritoryConfig config,
                                   std::shared_ptr<const FamiliarityScorer> scorer)
    : territory_(std::move(territory)), config_(config), scorer_(std::move(scorer)) {
    validate_territory(territory_);
    if (!scorer_) {
        throw std::invalid_argument("scorer は null にできません");
    }
    if (config_.hold_plies < 1 || config_.near_distance < 0 || config_.min_visits < 1) {
        throw std::invalid_argument("TerritoryConfig の値が範囲外です");
    }
    if (config_.medium_threshold < 0.0 || config_.medium_threshold > config_.high_threshold ||
        config_.high_threshold > 1.0) {
        throw std::invalid_argument("熟知度の閾値は 0 <= medium <= high <= 1 にしてください");
    }
}

TrackerStep TerritoryTracker::step(const PositionView& view) {
    const MatchKind match = classify_match(territory_, view, config_);
    const double score = scorer_->score(view);
    const Familiarity fam = band_of(score, config_);
    const bool anchor_reached = match == MatchKind::exact_position || match == MatchKind::transposition;

    if (state_ == TerritoryState::route) {
        if (match == MatchKind::exact_route && view.ply <= territory_.max_opening_ply) {
            return TrackerStep{state_, match, fam, score};
        }
        // ROUTE は基準手順から外れた時点で終わり、ROUTE へは戻らない。
        pending_state_.reset();
        pending_count_ = 0;
        if (anchor_reached) {
            state_ = TerritoryState::in_territory;
        } else {
            state_ = target_of(fam);
        }
        return TrackerStep{state_, match, fam, score};
    }

    // ROUTE を離れた後は、熟知度の段階を hold_plies 回連続で確かめてから切り替える（振動の防止）。
    const TerritoryState target = target_of(fam);
    if (target == state_) {
        pending_state_.reset();
        pending_count_ = 0;
    } else {
        if (pending_state_ && *pending_state_ == target) {
            ++pending_count_;
        } else {
            pending_state_ = target;
            pending_count_ = 1;
        }
        if (pending_count_ >= config_.hold_plies) {
            state_ = target;
            pending_state_.reset();
            pending_count_ = 0;
        }
    }
    return TrackerStep{state_, match, fam, score};
}

TerritoryDecision TerritoryTracker::decide(const PositionView& view, const RouteBook* route_book,
                                           const SpecialistModel* specialist, const FallbackStrategy* fallback) {
    const TrackerStep st = step(view);
    TerritoryDecision decision;
    decision.state = st.state;
    decision.familiarity = st.familiarity;

    const auto from_specialist = [&]() -> std::optional<std::string> {
        return specialist ? specialist->choose(view) : std::nullopt;
    };
    const auto from_fallback = [&]() -> std::optional<std::string> {
        return fallback ? fallback->choose(view) : std::nullopt;
    };

    switch (st.state) {
    case TerritoryState::route: {
        std::optional<std::string> book = route_book ? route_book->choose(view) : std::nullopt;
        if (book) {
            decision.move = book;
            decision.source = MoveSource::route_book;
            break;
        }
        decision.move = from_specialist();
        decision.source = MoveSource::specialist;
        if (!decision.move) {
            decision.move = from_fallback();
            decision.source = MoveSource::fallback;
        }
        break;
    }
    case TerritoryState::in_territory: {
        decision.move = from_specialist();
        decision.source = MoveSource::specialist;
        if (!decision.move) {
            decision.move = from_fallback();
            decision.source = MoveSource::fallback;
        }
        break;
    }
    case TerritoryState::near_territory: {
        // 専門モデルを採用し、fallback 候補は比較のため記録する（採用の規則は設計書 U-3）。
        decision.move = from_specialist();
        decision.source = MoveSource::specialist;
        decision.fallback_candidate = from_fallback();
        if (!decision.move) {
            decision.move = decision.fallback_candidate;
            decision.source = MoveSource::fallback;
        }
        break;
    }
    case TerritoryState::out_of_territory: {
        decision.move = from_fallback();
        decision.source = MoveSource::fallback;
        break;
    }
    }
    decision.fallback_used = decision.move.has_value() && decision.source == MoveSource::fallback;
    return decision;
}

TerritoryState TerritoryTracker::state() const {
    return state_;
}

StartKind choose_start(const AnchorStartConfig& config, std::uint64_t episode_index) {
    check_percent(config.full_game_percent, "full_game_percent");
    const std::uint64_t r = splitmix64(config.seed ^ splitmix64(episode_index)) % 100;
    return r < static_cast<std::uint64_t>(config.full_game_percent) ? StartKind::full_game : StartKind::anchor;
}

std::size_t choose_anchor_index(std::size_t anchor_count, std::uint64_t episode_index) {
    if (anchor_count == 0) {
        throw std::invalid_argument("anchor_count は 1 以上にしてください");
    }
    return static_cast<std::size_t>(episode_index % anchor_count);
}

std::optional<std::string> sample_training_move(const std::vector<ScoredMove>& candidates,
                                                const AnchorStartConfig& config, std::uint64_t episode_seed,
                                                int ply_from_anchor, bool deterministic) {
    if (config.top_k < 1) {
        throw std::invalid_argument("top_k は 1 以上にしてください");
    }
    if (candidates.empty()) {
        return std::nullopt;
    }
    std::vector<ScoredMove> sorted = candidates;
    std::stable_sort(sorted.begin(), sorted.end(), [](const ScoredMove& a, const ScoredMove& b) {
        if (a.score != b.score) {
            return a.score > b.score;
        }
        return a.move < b.move;
    });
    if (deterministic || ply_from_anchor >= config.branch_depth) {
        return sorted.front().move;
    }
    const std::size_t k = std::min(static_cast<std::size_t>(config.top_k), sorted.size());
    const std::uint64_t x =
        splitmix64(config.seed ^ splitmix64(episode_seed + static_cast<std::uint64_t>(ply_from_anchor)));
    return sorted[static_cast<std::size_t>(x % k)].move;
}

DeviationBucket classify_deviation(bool on_canonical_route, double responder_gain, double counter_threshold) {
    if (on_canonical_route) {
        return DeviationBucket::canonical;
    }
    if (responder_gain >= counter_threshold) {
        return DeviationBucket::counter;
    }
    return DeviationBucket::weird;
}

std::vector<std::string> validate_provenance(const Provenance& provenance) {
    std::vector<std::string> errors;
    if (provenance.territory_id.empty()) {
        errors.emplace_back("territory_id が空です");
    }
    if (provenance.game_id.empty()) {
        errors.emplace_back("game_id が空です");
    }
    if (provenance.opponent.empty()) {
        errors.emplace_back("opponent が空です");
    }
    if (provenance.config_hash.empty()) {
        errors.emplace_back("config_hash が空です");
    }
    if (provenance.generation < 0) {
        errors.emplace_back("generation は 0 以上にしてください");
    }
    if (provenance.deviation_ply < -1) {
        errors.emplace_back("deviation_ply は -1 以上にしてください（-1 は逸脱なし）");
    }
    return errors;
}

DataSplit split_of(const Provenance& provenance, int train_percent, int valid_percent) {
    check_percent(train_percent, "train_percent");
    check_percent(valid_percent, "valid_percent");
    if (train_percent + valid_percent > 100) {
        throw std::invalid_argument("train_percent と valid_percent の合計は 100 以下にしてください");
    }
    // 局面ではなく、対局・分岐・相手・世代の単位で分ける（同じ対局の局面が複数の区分に入らないため）。
    const std::string group = provenance.game_id + "|" + provenance.branch_family + "|" + provenance.opponent + "|" +
                              std::to_string(provenance.generation);
    const std::uint64_t r = fnv1a64(group) % 100;
    if (r < static_cast<std::uint64_t>(train_percent)) {
        return DataSplit::train;
    }
    if (r < static_cast<std::uint64_t>(train_percent + valid_percent)) {
        return DataSplit::valid;
    }
    return DataSplit::test;
}

std::vector<std::string> validate_learning_settings(const LearningSettings& settings) {
    std::vector<std::string> errors;
    if (settings.every_n_games < 1) {
        errors.emplace_back("every_n_games は 1 以上にしてください");
    }
    const int parts[] = {settings.self_percent, settings.league_percent, settings.external_percent};
    for (const int p : parts) {
        if (p < 0 || p > 100) {
            errors.emplace_back("割合は 0 以上 100 以下にしてください");
            break;
        }
    }
    if (settings.self_percent + settings.league_percent + settings.external_percent != 100) {
        errors.emplace_back("割合の合計は 100 にしてください");
    }
    return errors;
}

bool is_training_turn(const LearningSettings& settings, int finished_games) {
    const auto errors = validate_learning_settings(settings);
    if (!errors.empty()) {
        throw std::invalid_argument(errors.front());
    }
    return finished_games >= 1 && finished_games % settings.every_n_games == 0;
}

DataSource source_for_sample(const LearningSettings& settings, std::uint64_t seed, std::uint64_t sample_index) {
    const auto errors = validate_learning_settings(settings);
    if (!errors.empty()) {
        throw std::invalid_argument(errors.front());
    }
    const std::uint64_t r = splitmix64(seed ^ splitmix64(sample_index)) % 100;
    if (r < static_cast<std::uint64_t>(settings.self_percent)) {
        return DataSource::self;
    }
    if (r < static_cast<std::uint64_t>(settings.self_percent + settings.league_percent)) {
        return DataSource::league;
    }
    return DataSource::external;
}

std::vector<std::string> find_leaked_positions(const std::vector<std::string>& train_positions,
                                               const std::vector<std::string>& eval_positions) {
    const std::unordered_set<std::string> train(train_positions.begin(), train_positions.end());
    std::set<std::string> seen;
    std::vector<std::string> leaked;
    for (const std::string& position : eval_positions) {
        if (train.count(position) != 0 && seen.insert(position).second) {
            leaked.push_back(position);
        }
    }
    return leaked;
}

std::vector<std::string> comparison_errors(const std::vector<ComparisonRun>& runs) {
    std::vector<std::string> errors;
    if (runs.empty()) {
        errors.emplace_back("比較する実行がありません");
        return errors;
    }
    const auto has_kind = [&runs](BaselineKind kind) {
        return std::any_of(runs.begin(), runs.end(), [kind](const ComparisonRun& r) { return r.kind == kind; });
    };
    for (const BaselineKind kind :
         {BaselineKind::full_general, BaselineKind::opening_only, BaselineKind::banken_nunu}) {
        if (!has_kind(kind)) {
            errors.emplace_back("必要な比較対象が不足しています（full_general / opening_only / banken_nunu）");
            break;
        }
    }
    const ComparisonRun& first = runs.front();
    for (const ComparisonRun& run : runs) {
        if (run.evaluation_seeds != first.evaluation_seeds) {
            errors.emplace_back("評価 seed が実行ごとに違います");
            break;
        }
    }
    for (const ComparisonRun& run : runs) {
        if (run.opponent_set_hash != first.opponent_set_hash) {
            errors.emplace_back("相手の集合が実行ごとに違います");
            break;
        }
    }
    const auto banken = std::find_if(runs.begin(), runs.end(),
                                     [](const ComparisonRun& r) { return r.kind == BaselineKind::banken_nunu; });
    if (banken != runs.end()) {
        for (const ComparisonRun& run : runs) {
            if (run.kind == BaselineKind::other_territory && run.territory_id == banken->territory_id) {
                errors.emplace_back("other_territory の縄張りが banken_nunu と同じです");
                break;
            }
        }
    }
    return errors;
}

bool specialist_supremacy_passes(const ZoneEloDelta& delta, double core_margin) {
    // OUT_OF_TERRITORY では専門モデルを使わないため判定しない。
    return delta.fringe > 0.0 && delta.core > core_margin;
}

void MetricsAccumulator::add(const EpisodeRecord& episode) {
    if (episode.win < 0.0 || episode.win > 1.0) {
        throw std::invalid_argument("win は 0 以上 1 以下にしてください");
    }
    if (episode.fallback_decisions < 0 || episode.total_decisions < 0 ||
        episode.fallback_decisions > episode.total_decisions) {
        throw std::invalid_argument("fallback_decisions は 0 以上で total_decisions 以下にしてください");
    }
    episodes_.push_back(episode);
}

std::optional<double> MetricsAccumulator::state_win_rate(TerritoryState state) const {
    double sum = 0.0;
    int count = 0;
    for (const EpisodeRecord& episode : episodes_) {
        if (std::find(episode.visited.begin(), episode.visited.end(), state) != episode.visited.end()) {
            sum += episode.win;
            ++count;
        }
    }
    if (count == 0) {
        return std::nullopt;
    }
    return sum / static_cast<double>(count);
}

std::optional<double> MetricsAccumulator::fallback_usage_rate() const {
    long long fallback = 0;
    long long total = 0;
    for (const EpisodeRecord& episode : episodes_) {
        fallback += episode.fallback_decisions;
        total += episode.total_decisions;
    }
    if (total == 0) {
        return std::nullopt;
    }
    return static_cast<double>(fallback) / static_cast<double>(total);
}

std::optional<double> MetricsAccumulator::route_completion_rate() const {
    if (episodes_.empty()) {
        return std::nullopt;
    }
    const auto completed =
        std::count_if(episodes_.begin(), episodes_.end(), [](const EpisodeRecord& e) { return e.route_completed; });
    return static_cast<double>(completed) / static_cast<double>(episodes_.size());
}

} // namespace kadoka::banken_nunu
