#undef NDEBUG
#include "kadoka/dataset/dataset_registry.hpp"
#include "kadoka/league/match_scheduler.hpp"
#include "kadoka/obake_kadoka/kadoka_engine.hpp"
#include "kadoka/obake_kadoka/kadoka_league_link.hpp"
#include "kadoka/obake_kadoka/kadoka_random_baseline.hpp"
#include "kadoka/obake_kadoka/kadoka_telemetry.hpp"
#include "kadoka/runtime/headless_match.hpp"

#include <algorithm>
#include <cassert>
#include <filesystem>
#include <map>
#include <string>
#include <vector>

using namespace kadoka::shogi;
using namespace kadoka::shogi::obake_kadoka;
using namespace kadoka::shogi::runtime;
namespace best = kadoka::best;

int main() {
    // --- 参加者（League 機構へ載せる入口）---
    const KadokaConfig config{};
    const best::Participant kadoka_participant = make_kadoka_participant(config);
    const best::Participant random_participant = make_random_baseline_participant();
    assert(kadoka_participant.id.value.rfind("sha256:", 0) == 0);
    assert(kadoka_participant.id.value != random_participant.id.value);
    // 同じ設定なら同じ ID、設定が変われば別の ID（再現の識別）
    assert(make_kadoka_participant(config).id == kadoka_participant.id);
    KadokaConfig other = config;
    other.seed = 99;
    assert(!(make_kadoka_participant(other).id == kadoka_participant.id));
    assert(best::validate_participant(kadoka_participant).empty());
    assert(best::validate_participant(random_participant).empty());

    best::ParticipantRegistry registry;
    registry.register_participant(kadoka_participant);
    registry.register_participant(random_participant);

    // --- 対局計画に載り、headless で対局できる ---
    const std::vector<kadoka::league::MatchConfig> schedule =
        kadoka::league::create_schedule(registry, kadoka::league::SchedulerOptions{});
    assert(!schedule.empty());

    std::map<std::string, bool> seen;
    std::vector<Move> accepted_first_game;
    std::uint64_t legal_games = 0;
    for (const kadoka::league::MatchConfig& match : schedule) {
        // 先後の割り当てを ID から engine へ対応づける
        KadokaEngine kadoka_engine(config);
        RandomBaselineEngine random_engine(match.seed);
        const bool kadoka_black = match.black == kadoka_participant.id;
        const bool random_black = match.black == random_participant.id;
        assert(kadoka_black != random_black);
        Engine& black = kadoka_black ? static_cast<Engine&>(kadoka_engine) : static_cast<Engine&>(random_engine);
        Engine& white = kadoka_black ? static_cast<Engine&>(random_engine) : static_cast<Engine&>(kadoka_engine);

        MatchLimits limits{};
        limits.max_plies = 40;
        const MatchResult result = run_headless_match(black, white, Position::startpos(), limits);
        // 受理された手だけが棋譜へ入る（拒否は入らない）
        assert(result.accepted_moves.size() <= 40U);
        const std::string legal = serialize_legal_game_jsonl(result.accepted_moves, legal_games);
        const std::string rejected = serialize_rejected_jsonl(kadoka_engine.rejected_log());
        // 棋譜と拒否の telemetry は別の schema で、互いに混ざらない
        assert(legal.find("kadoka.obake_rejected") == std::string::npos);
        assert(rejected.find("kadoka.obake_legal_move") == std::string::npos);
        assert(static_cast<std::size_t>(std::count(legal.begin(), legal.end(), '\n')) == result.accepted_moves.size());
        assert(static_cast<std::size_t>(std::count(rejected.begin(), rejected.end(), '\n')) ==
               kadoka_engine.rejected_log().size());
        if (legal_games == 0U) {
            accepted_first_game = result.accepted_moves;
        }
        seen[kadoka_black ? "kadoka_black" : "kadoka_white"] = true;
        ++legal_games;
        if (legal_games >= 4U) {
            break;
        }
    }
    assert(seen.count("kadoka_black") == 1U || seen.count("kadoka_white") == 1U);
    assert(!accepted_first_game.empty());

    // --- Dataset Registry への出自の接続 ---
    namespace fs = std::filesystem;
    const fs::path directory = fs::temp_directory_path() / "obake_kadoka_registry_test";
    fs::remove_all(directory);
    {
        kadoka::dataset::DatasetRegistry registry_store(directory);
        const kadoka::dataset::DatasetMetadata metadata =
            make_kadoka_dataset_metadata(config, "obake-kadoka-test-1", "2026-12-18T00:00:00Z");
        assert(registry_store.add(metadata));
        // 同じ ID は重複として拒否される
        assert(!registry_store.add(metadata));
    }
    fs::remove_all(directory);
    return 0;
}
