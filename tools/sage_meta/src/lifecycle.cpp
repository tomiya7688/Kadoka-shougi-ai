#include "kadoka/sage_meta/lifecycle.hpp"

#include "kadoka/movegen.hpp"
#include "kadoka/repetition.hpp"
#include "kadoka/terminal.hpp"
#include "kadoka/usi.hpp"

#include <algorithm>
#include <fstream>
#include <set>
#include <stdexcept>

namespace kadoka::sage_meta {

std::vector<RegistryEntry> parse_adoption_registry(std::string_view text) {
    std::vector<RegistryEntry> entries;
    std::set<std::string> seen;
    while (!text.empty()) {
        const auto end = text.find('\n');
        std::string_view line = text.substr(0, end);
        text.remove_prefix(end == std::string_view::npos ? text.size() : end + 1);
        if (line.empty() || (line.front() == '#' && line.find('\t') == std::string_view::npos))
            continue;
        std::vector<std::string> fields;
        while (true) {
            const auto tab = line.find('\t');
            fields.emplace_back(line.substr(0, tab));
            if (tab == std::string_view::npos)
                break;
            line.remove_prefix(tab + 1);
        }
        if (fields.size() != 5 || fields[0].empty() || fields[3].empty())
            throw std::invalid_argument("registry: invalid row");
        Adoption decision;
        if (fields[2] == "adopted")
            decision = Adoption::adopted;
        else if (fields[2] == "hold")
            decision = Adoption::hold;
        else if (fields[2] == "rejected")
            decision = Adoption::rejected;
        else
            throw std::invalid_argument("registry: unknown decision " + fields[2]);
        if (!seen.insert(fields[0]).second)
            throw std::invalid_argument("registry: duplicate id " + fields[0]);
        entries.push_back({fields[0], fields[1], decision, fields[3], fields[4]});
    }
    return entries;
}

void add_preset_candidates(std::vector<RegistryEntry>& entries, const shogi::preset_catalog::PresetCatalog& presets) {
    for (const auto& id : presets.list()) {
        const std::string key = "preset:" + id;
        if (std::none_of(entries.begin(), entries.end(), [&](const auto& e) { return e.id == key; }))
            entries.push_back({key, "B", Adoption::hold, "shadow 評価と ablation が未実施", id});
    }
}

DataUse data_use(const DataRecord& record) {
    if (!record.legal)
        return DataUse::sidecar;
    if (record.label == LabelKind::proof)
        return DataUse::positive;
    if (!record.win_objective)
        return DataUse::relabel;
    if (record.weak)
        return DataUse::hard_negative;
    // 観測着手は正解扱いせず、教師で読み直してから使う
    return record.label == LabelKind::observed_move ? DataUse::relabel : DataUse::positive;
}

bool is_holdout(const DataRecord& record, unsigned percent) {
    // FNV-1a。同じ系列・対局・教師世代は必ず同じ側になる
    std::uint64_t hash = 1469598103934665603ULL;
    for (const char c : record.family + '\n' + record.game_id + '\n' + std::to_string(record.teacher_generation)) {
        hash ^= static_cast<unsigned char>(c);
        hash *= 1099511628211ULL;
    }
    return hash % 100 < percent;
}

training_sample::TrainingSample distill_sample(const shogi::Position& position, const Report& report,
                                               const std::string& bundle_id, const std::string& version) {
    if (!report.move)
        throw std::invalid_argument("distill: report has no move");
    training_sample::TrainingSample sample;
    sample.format_id = "kadoka.sage_distillation";
    sample.position_sfen = position.to_sfen();
    sample.initial_position_sfen = sample.position_sfen;
    sample.side_to_move = position.side_to_move() == shogi::Color::Black ? "b" : "w";
    sample.chosen_move = shogi::move_to_usi(*report.move);
    for (const auto& candidate : report.candidates)
        sample.candidates.push_back({shogi::move_to_usi(candidate.move), candidate.win_probability});
    if (report.candidates.empty())
        sample.candidates.push_back({sample.chosen_move, 0.0});
    sample.model_id = bundle_id;
    sample.model_version = version;
    training_sample::validate(sample);
    return sample;
}

std::string bundle_id(const Bundle& bundle) {
    for (const char* part : {"policy", "value", "nnue", "handcrafted", "calibration", "router", "search", "opening"}) {
        const auto found = bundle.versions.find(part);
        if (found == bundle.versions.end() || found->second.empty())
            throw std::invalid_argument(std::string("bundle: missing version of ") + part);
    }
    return best::compute_config_hash(bundle.versions);
}

BundleStore::BundleStore(std::filesystem::path directory) : directory_(std::move(directory)) {}

std::vector<std::string> BundleStore::history() const {
    std::vector<std::string> ids;
    std::ifstream in(directory_ / "champion_history");
    for (std::string line; std::getline(in, line);)
        if (!line.empty())
            ids.push_back(line);
    return ids;
}

void BundleStore::write(const std::vector<std::string>& ids) const {
    std::filesystem::create_directories(directory_);
    const auto temporary = directory_ / "champion_history.tmp";
    {
        std::ofstream out(temporary, std::ios::trunc);
        for (const auto& id : ids)
            out << id << '\n';
        out.flush();
        if (!out)
            throw std::runtime_error("bundle store: write failed");
    }
    std::filesystem::rename(temporary, directory_ / "champion_history");
}

std::string BundleStore::champion() const {
    const auto ids = history();
    return ids.empty() ? std::string{} : ids.back();
}

bool BundleStore::promote(const Bundle& bundle, const best::GateDecision& decision) {
    const auto id = bundle_id(bundle);
    if (decision.decision != best::GateDecisionKind::promote || decision.candidate.model.version != id)
        return false;
    auto ids = history();
    ids.push_back(id);
    write(ids);
    return true;
}

bool BundleStore::rollback() {
    auto ids = history();
    if (ids.size() < 2)
        return false;
    ids.pop_back();
    write(ids);
    return true;
}

std::vector<best::MatchOutcome> play_comparison(shogi::Engine& candidate, shogi::Engine& baseline, unsigned games,
                                                unsigned max_plies, const shogi::SearchLimits& limits,
                                                const std::vector<std::string>& start_sfens) {
    std::vector<best::MatchOutcome> outcomes;
    for (unsigned game = 0; game < games; ++game) {
        const bool candidate_black = game % 2 == 0;
        // 同じ開始局面を先後2局で使う
        std::vector<shogi::Position> history{
            start_sfens.empty() ? shogi::Position::startpos()
                                : shogi::Position::from_sfen(start_sfens[(game / 2) % start_sfens.size()])};
        league::GameResult result = league::GameResult::draw;
        for (unsigned ply = 0; ply < max_plies; ++ply) {
            const shogi::Position position = history.back();
            const bool black = position.side_to_move() == shogi::Color::Black;
            const auto loss = black ? league::GameResult::white_win : league::GameResult::black_win;
            const auto legal = shogi::generate_legal_moves(position);
            if (legal.empty()) {
                result = loss;
                break;
            }
            auto& engine = black == candidate_black ? candidate : baseline;
            const auto found = engine.search(shogi::SearchRequest{position, limits, {history}});
            if (found.action != shogi::EngineAction::Move ||
                std::none_of(legal.begin(), legal.end(),
                             [&](const auto& move) { return same_move(move, found.best_move); })) {
                result = loss;
                break;
            }
            history.push_back(position.after_move(found.best_move));
            const auto repetition = shogi::adjudicate_repetition(history).status;
            if (repetition != shogi::RepetitionStatus::None) {
                if (repetition == shogi::RepetitionStatus::BlackLosesPerpetualCheck)
                    result = league::GameResult::white_win;
                else if (repetition == shogi::RepetitionStatus::WhiteLosesPerpetualCheck)
                    result = league::GameResult::black_win;
                break;
            }
        }
        outcomes.push_back({candidate_black, result});
    }
    return outcomes;
}

best::Participant league_participant(const Bundle& bundle) {
    const auto id = bundle_id(bundle);
    best::Participant participant;
    participant.kind = best::ParticipantKind::experimental;
    participant.family = "merry_slime";
    participant.layer = best::LayerType::raw;
    participant.model_id = "merry_slime_meta";
    participant.model_version = "1";
    participant.search_config_hash = best::compute_config_hash({{"search", bundle.versions.at("search")}});
    participant.orchestrator_config_hash = id;
    participant.time_control_config_hash = best::compute_config_hash({{"time_control", "default"}});
    participant.id = best::participant_id(participant);
    return participant;
}

} // namespace kadoka::sage_meta
