#undef NDEBUG
#include "kadoka/attack.hpp"
#include "kadoka/hyper_fast/hyper_fast.hpp"
#include "kadoka/hyper_fast/hyper_fast_league.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/repetition.hpp"
#include "kadoka/usi.hpp"

#include <cassert>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>

using namespace kadoka::shogi;
using namespace kadoka::shogi::hyper_fast;

namespace {

/*
{
  "責務": { "RandomEngine": "seed 付きの一様ランダムな合法手を指す比較用 Engine" },
  "フィールド": { "state_": "線形合同法の状態" }
}
*/
class RandomEngine final : public Engine {
  public:
    /*
    {
      "責務": { "name": "比較用 Engine の名前を返す" },
      "戻り値": { "name": "baseline_random_legal" }
    }
    */
    [[nodiscard]] std::string name() const override {
        return "baseline_random_legal";
    }

    /*
    {
      "責務": { "search": "合法手から疑似乱数で 1 手を選ぶ" },
      "引数": { "position": "局面", "limits": "上限（使わない）" },
      "戻り値": { "result": "選んだ手" }
    }
    */
    [[nodiscard]] SearchResult search(const Position& position, const SearchLimits&) override {
        const std::vector<Move> legal = generate_legal_moves(position);
        state_ = state_ * 6364136223846793005ULL + 1442695040888963407ULL;
        SearchResult result;
        if (!legal.empty()) {
            result.best_move = legal[static_cast<std::size_t>((state_ >> 33) % legal.size())];
        }
        return result;
    }

  private:
    std::uint64_t state_{99};
};

/*
{
  "責務": { "make_random_participant": "比較用ランダム Engine の Registry 個体を作る" },
  "戻り値": { "participant": "個体" }
}
*/
kadoka::best::Participant make_random_participant() {
    kadoka::best::Participant participant;
    participant.kind = kadoka::best::ParticipantKind::classical;
    participant.family = "baseline_random_legal";
    participant.layer = kadoka::best::LayerType::raw;
    participant.model_id = "baseline_random_legal";
    participant.model_version = "v1";
    participant.search_config_hash = kadoka::best::compute_config_hash({{"policy", "uniform"}});
    participant.orchestrator_config_hash = kadoka::best::compute_config_hash({{"mode", "none"}});
    participant.time_control_config_hash = kadoka::best::compute_config_hash({{"limit", "none"}});
    participant.id = kadoka::best::participant_id(participant);
    return participant;
}

/*
{
  "責務": { "short_limits": "試験用の対局上限（最大手数つき）を作る" },
  "引数": { "plies": "最大手数" },
  "戻り値": { "limits": "上限" }
}
*/
kadoka::shogi::runtime::MatchLimits short_limits(std::uint32_t plies) {
    kadoka::shogi::runtime::MatchLimits limits;
    limits.black_search.node_limit = 150;
    limits.white_search.node_limit = 150;
    limits.max_plies = plies;
    return limits;
}

/*
{
  "責務": { "expect_throws": "処理が例外を投げることを確かめる" },
  "引数": { "action": "試す処理" }
}
*/
template <typename Action> void expect_throws(Action&& action) {
    bool rejected = false;
    try {
        action();
    } catch (const std::exception&) {
        rejected = true;
    }
    assert(rejected);
}

/*
{
  "責務": { "test_search_request_adapter": "履歴つき SearchRequest が合法手を返し、node_limit が work unit に写ることを確かめる" },
  "処理": ["履歴の末尾が局面と一致する要求で合法手", "node_limit=30 で work_units==30", "info に停止理由が入る"]
}
*/
void test_search_request_adapter() {
    HyperFastConfig config;
    config.fixed_work_units = 400;
    HyperFastEngine engine(config);
    const Position start = Position::startpos();
    const Position history[1] = {start};
    SearchLimits limits;
    limits.node_limit = 30;
    const SearchRequest request{start, limits, SearchHistoryView{std::span<const Position>(history, 1)}};
    const SearchResult result = engine.search(request);
    const std::vector<Move> legal = generate_legal_moves(start);
    bool found = false;
    for (const Move& m : legal) {
        found = found || (m.from == result.best_move.from && m.to == result.best_move.to);
    }
    assert(found);
    assert(engine.last_outcome().snapshot.work_units == 30);
    assert(result.info.find("hyper_fast stop=work_limit") == 0);
    assert(result.nodes > 0);
    // 履歴なしの search も同じ結果になる（決定的）
    const SearchResult legacy = engine.search(start, limits);
    assert(legacy.best_move.to == result.best_move.to && legacy.best_move.from == result.best_move.from);
    // 履歴が空なら拒否する
    expect_throws([&] { (void)engine.search(SearchRequest{start, limits, SearchHistoryView{}}); });
}

/*
{
  "責務": { "test_trajectory_and_provenance": "candidate trajectory と provenance の中身を検証する" },
  "処理": [
    "既定では記録しない", "有効なら 1 判断の記録が残る", "選んだ手が 1 つで最終順位 0",
    "初期順位・順位 timeline・work が整合", "provenance の必須項目が入る", "JSON が 1 行で必須キーを持つ"
  ]
}
*/
void test_trajectory_and_provenance() {
    const Position position =
        Position::from_sfen("lns3gnl/rg1k1+B1b1/p3p3p/2pp3p1/1p1P1p3/P1P3P2/1Ps1PPNPP/4G1R1L/LNSK1GS2 b P 49");
    HyperFastConfig plain;
    plain.fixed_work_units = 200;
    HyperFastEngine silent(plain);
    (void)silent.search(position, SearchLimits{});
    assert(silent.take_trajectory_log().empty());

    HyperFastConfig config;
    config.fixed_work_units = 200;
    config.record_trajectory = true;
    config.budget_class = "work200";
    config.hardware_profile = "test-profile";
    HyperFastEngine engine(config);
    (void)engine.search(position, SearchLimits{});
    const std::vector<DecisionTrajectory> log = engine.take_trajectory_log();
    assert(log.size() == 1);
    const DecisionTrajectory& decision = log.front();
    assert(decision.provenance.source_ai == "hyper_fast");
    assert(decision.provenance.c_core_version == hf_core_version());
    assert(decision.provenance.budget_class == "work200");
    assert(decision.provenance.hardware_profile == "test-profile");
    assert(decision.provenance.trajectory_schema_version == kTrajectorySchemaVersion);
    assert(decision.provenance.config_hash.rfind("sha256:", 0) == 0 || decision.provenance.config_hash.size() >= 32);
    assert(decision.provenance.checkpoint == "preset_default_v1");
    assert(decision.position_id == position.to_sfen() && decision.side == "b");
    assert(!decision.candidates.empty());
    int selected = 0;
    for (const CandidateTrajectory& c : decision.candidates) {
        assert(c.initial_rank >= 0 && c.final_rank >= 0);
        assert(!c.rank_timeline.empty() && c.rank_timeline.size() == c.score_timeline.size());
        for (std::size_t i = 1; i < c.rank_timeline.size(); ++i) {
            assert(c.rank_timeline[i - 1].first <= c.rank_timeline[i].first);
        }
        assert(c.work_units == engine.last_outcome().snapshot.work_units);
        if (c.selected) {
            ++selected;
            assert(c.final_rank == 0 && c.move_usi == decision.selected_move);
            assert(c.first_seen_best_at >= 0);
        }
    }
    assert(selected == 1);
    const std::string json = trajectory_to_json(decision);
    assert(json.find('\n') == std::string::npos);
    for (const char* key :
         {"\"schema_version\":1", "\"source_ai\":\"hyper_fast\"", "\"c_core_version\"", "\"budget_class\"",
          "\"rank_timeline\"", "\"score_timeline\"", "\"first_seen_best_at\"", "\"dropped_at\"", "\"revived_at\"",
          "\"selected\":true", "\"teacher_value\":null", "\"hardware_profile\""}) {
        assert(json.find(key) != std::string::npos);
    }
    HyperFastConfig other = config;
    other.fixed_work_units = 201;
    assert(make_provenance(config).config_hash != make_provenance(other).config_hash);
    assert(make_provenance(config).config_hash == make_provenance(plain).config_hash);
}

/*
{
  "責務": { "test_registry": "Registry 登録（ai_id・属性・ID の安定と変化）を確かめる" },
  "処理": ["family と model_id が hyper_fast", "同じ設定の ID は一致", "予算・preset・hardware で ID が変わる", "重複登録は拒否"]
}
*/
void test_registry() {
    kadoka::best::ParticipantRegistry registry;
    const kadoka::best::Participant registered = register_hyper_fast_participant(registry);
    assert(registered.family == "hyper_fast" && registered.model_id == "hyper_fast");
    assert(registered.id.value.rfind("sha256:", 0) == 0);
    assert(registry.find(registered.id) != nullptr);
    assert(make_hyper_fast_participant().id == registered.id);
    assert(kadoka::best::validate_participant(registered).empty());
    HyperFastConfig fixed;
    fixed.fixed_work_units = 128;
    HyperFastConfig learned;
    learned.preset_id = 1;
    HyperFastConfig hardware;
    hardware.hardware_profile = "profile-a";
    std::set<std::string> ids{registered.id.value};
    for (const HyperFastConfig& config : {fixed, learned, hardware}) {
        assert(ids.insert(make_hyper_fast_participant(config).id.value).second);
    }
    expect_throws([&] { (void)register_hyper_fast_participant(registry); });
}

/*
{
  "責務": { "test_official_league": "公式 League の対局が不正手 0 で進むことを確かめる" },
  "処理": ["preset 違いの 2 個体で往復 2 局", "ログ・不正手 0・Registry の保存形式"]
}
*/
void test_official_league() {
    HyperFastConfig first_config;
    first_config.fixed_work_units = 40;
    HyperFastConfig second_config = first_config;
    second_config.preset_id = 1;
    HyperFastEngine first(first_config);
    HyperFastEngine second(second_config);
    const std::vector<LeagueEntrant> entrants{{make_hyper_fast_participant(first_config), &first},
                                              {make_hyper_fast_participant(second_config), &second}};
    const LeagueRun run =
        run_hyper_fast_league(entrants, kadoka::league::SchedulerOptions{}, short_limits(24), Position::startpos());
    assert(run.games.size() == 2);
    for (const LeagueGameLog& game : run.games) {
        assert(game.black_illegal == 0 && game.white_illegal == 0 && game.plies > 0);
    }
    assert(!run.registry_text.empty() && run.trajectories.empty());
    expect_throws([&] {
        (void)run_hyper_fast_league({entrants.front()}, kadoka::league::SchedulerOptions{}, short_limits(4),
                                    Position::startpos());
    });
}

/*
{
  "責務": { "test_data_generation_league": "data-generation League が候補 trajectory を集め、対局結果を final_result へ書くことを確かめる" },
  "処理": ["Hyper Fast とランダム Engine で対局", "trajectory が集まり、手番と final_result が妥当", "Hyper Fast がランダムに負けない"]
}
*/
void test_data_generation_league() {
    HyperFastConfig config;
    config.fixed_work_units = 150;
    config.record_trajectory = true;
    config.budget_class = "work150";
    HyperFastEngine hyper(config);
    RandomEngine random;
    const std::vector<LeagueEntrant> entrants{{make_hyper_fast_participant(config), &hyper},
                                              {make_random_participant(), &random}};
    const LeagueRun run = run_hyper_fast_data_generation_league(entrants, kadoka::league::SchedulerOptions{},
                                                                short_limits(300), Position::startpos());
    assert(run.games.size() == 2);
    assert(!run.trajectories.empty());
    for (const LeagueGameLog& game : run.games) {
        assert(game.black_illegal == 0 && game.white_illegal == 0);
    }
    std::set<std::string> results;
    for (const DecisionTrajectory& decision : run.trajectories) {
        assert(decision.provenance.source_ai == "hyper_fast");
        assert(decision.side == "b" || decision.side == "w");
        assert(decision.final_result == "win" || decision.final_result == "loss" || decision.final_result == "draw" ||
               decision.final_result == "unresolved");
        results.insert(decision.final_result);
    }
    // Hyper Fast はランダムな相手に負けない（固定 work・固定乱数の決定的な対局）
    assert(results.find("loss") == results.end() && results.find("win") != results.end());
}

/*
{
  "責務": { "test_dataset_registration": "candidate trajectory の出自が dataset registry へ正しく登録され、不正な組み合わせを拒否することを確かめる（#503）" },
  "処理": [
    "同じ provenance の 2 判断から出自を作り、self_play・生成元・config hash を確かめる",
    "空の判断列と provenance の混在を std::invalid_argument で拒否する",
    "registry へ登録し、同じ ID の再登録は false になることを確かめる"
  ],
  "戻り値": { "void": "assert で失敗を報告する" }
}
*/
void test_dataset_registration() {
    namespace fs = std::filesystem;
    const fs::path directory = fs::current_path() / "hyper_fast_dataset_registry_test";
    fs::remove_all(directory);

    DecisionTrajectory decision;
    decision.provenance = make_provenance(HyperFastConfig{});
    decision.position_id =
        Position::from_sfen("lns3gnl/rg1k1+B1b1/p3p3p/2pp3p1/1p1P1p3/P1P3P2/1Ps1PPNPP/4G1R1L/LNSK1GS2 b P 49")
            .to_sfen();
    decision.side = "b";
    decision.selected_move = "7g7f";
    decision.final_result = "win";
    decision.stop_reason = "converged";
    const std::vector<DecisionTrajectory> decisions{decision, decision};
    const auto role = kadoka::dataset::DatasetRole::training;
    const std::string dataset_id = "hyper_fast_trajectory_test";

    const auto metadata =
        make_trajectory_dataset_metadata(decisions, dataset_id, "2026-12-24T00:00:00Z", "internal-test", role);
    assert(metadata.source_type == "self_play");
    assert(metadata.generator_model_id == "hyper_fast");
    assert(metadata.generator_model_version == decision.provenance.c_core_version);
    assert(metadata.search_config_hash.size() == 64);
    assert(decision.provenance.config_hash == "sha256:" + metadata.search_config_hash);
    assert(metadata.opponent_model_id.empty() && metadata.parent_dataset_id.empty() && metadata.generation == 0);

    bool rejected = false;
    try {
        static_cast<void>(
            make_trajectory_dataset_metadata({}, dataset_id, "2026-12-24T00:00:00Z", "internal-test", role));
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    assert(rejected);

    DecisionTrajectory mixed = decision;
    mixed.provenance.config_hash = std::string(64, 'a');
    rejected = false;
    try {
        static_cast<void>(make_trajectory_dataset_metadata({decision, mixed}, dataset_id, "2026-12-24T00:00:00Z",
                                                           "internal-test", role));
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    assert(rejected);

    kadoka::dataset::DatasetRegistry registry(directory);
    assert(register_trajectory_dataset(registry, decisions, dataset_id, "2026-12-24T00:00:00Z", "internal-test", role));
    assert(
        !register_trajectory_dataset(registry, decisions, dataset_id, "2026-12-24T00:00:00Z", "internal-test", role));
    const auto stored = registry.get(dataset_id);
    assert(stored.has_value() && stored->search_config_hash == metadata.search_config_hash);
    assert(registry.list_by_role(role).size() == 1);
    fs::remove_all(directory);
}

} // namespace

/*
{
  "責務": { "test_perpetual_check_avoidance": "履歴上で連続王手の千日手負けになる手を、順位が高くても選ばないことを検査する（#503）" },
  "処理": [
    "履歴なしで選ぶ手が可逆な王手になる局面を使う",
    "その手が 4 回目の同一局面になる履歴を、飛車の王手の往復で作る",
    "Core の裁定で負けになることを確かめ、Engine が別の合法手を返すことを確かめる"
  ],
  "引数": {},
  "戻り値": {}
}
*/
void test_perpetual_check_avoidance() {
    const Position s0 = Position::from_sfen("5k3/9/9/9/9/9/9/9/K3+R4 b - 1");
    HyperFastConfig config;
    config.fixed_work_units = 400;
    HyperFastEngine engine(config);
    const std::string preferred = move_to_usi(engine.search(s0, SearchLimits{}).best_move);
    // 手数を除いた局面の文字列（同一局面の比較に使う）
    const auto key = [](const Position& position) {
        const std::string sfen = position.to_sfen();
        return sfen.substr(0, sfen.rfind(' '));
    };
    // 王手 -> 玉の移動 -> 逆向きの王手 -> 玉の戻り、で s0 に戻る往復を探す
    const std::string reverse = preferred.substr(2, 2) + preferred.substr(0, 2);
    std::vector<Position> cycle;
    for (const Move& first : generate_legal_moves(s0)) {
        if (move_to_usi(first) != preferred) {
            continue;
        }
        const Position s1 = s0.after_move(first);
        for (const Move& escape : generate_legal_moves(s1)) {
            const Position s2 = s1.after_move(escape);
            for (const Move& back : generate_legal_moves(s2)) {
                if (!cycle.empty() || move_to_usi(back) != reverse) {
                    continue;
                }
                const Position s3 = s2.after_move(back);
                if (!is_in_check(s1, Color::White) || !is_in_check(s3, Color::White)) {
                    continue;
                }
                for (const Move& restore : generate_legal_moves(s3)) {
                    if (cycle.empty() && key(s3.after_move(restore)) == key(s0)) {
                        cycle = {s0, s1, s2, s3};
                    }
                }
            }
        }
    }
    assert(cycle.size() == 4);
    std::vector<Position> history;
    for (int i = 0; i < 3; ++i) {
        history.insert(history.end(), cycle.begin(), cycle.end());
    }
    history.push_back(s0);
    std::vector<Position> repeated = history;
    repeated.push_back(cycle[1]);
    assert(adjudicate_repetition(repeated).status == RepetitionStatus::BlackLosesPerpetualCheck);

    const SearchRequest request{s0, SearchLimits{}, SearchHistoryView{std::span<const Position>(history)}};
    const SearchResult result = engine.search(request);
    assert(move_to_usi(result.best_move) != preferred);
    bool legal = false;
    for (const Move& move : generate_legal_moves(s0)) {
        legal = legal || move_to_usi(move) == move_to_usi(result.best_move);
    }
    assert(legal);
}

/*
{
  "責務": { "test_trajectory_file_and_opponents": "trajectory 本体の書き出しと、data-generation League の標準の相手を検査する（#503）" },
  "処理": [
    "2 件の判断を書き出して 2 行になり、各行が trajectory_to_json と一致することを確かめる",
    "空の入力を拒否する",
    "標準の相手の ID が重複せず、学習中の Hyper Fast と対局して不正手が無く記録が集まることを確かめる"
  ],
  "引数": {},
  "戻り値": {}
}
*/
void test_trajectory_file_and_opponents() {
    namespace fs = std::filesystem;
    const fs::path directory = fs::current_path() / "hyper_fast_trajectory_file_test";
    fs::remove_all(directory);
    DecisionTrajectory decision;
    decision.provenance = make_provenance(HyperFastConfig{});
    decision.side = "b";
    const fs::path path = directory / "trajectory.jsonl";
    write_trajectory_jsonl(path, {decision, decision});
    {
        std::ifstream in(path);
        std::string line;
        int lines = 0;
        while (std::getline(in, line)) {
            assert(line == trajectory_to_json(decision));
            ++lines;
        }
        assert(lines == 2);
    }
    expect_throws([&] { write_trajectory_jsonl(path, {}); });
    fs::remove_all(directory);

    DataGenerationOpponents opponents = make_data_generation_opponents(32);
    assert(opponents.entrants.size() == 4 && opponents.engines.size() == 4);
    expect_throws([&] { (void)make_data_generation_opponents(0); });
    HyperFastConfig config;
    config.fixed_work_units = 64;
    config.record_trajectory = true;
    HyperFastEngine hyper(config);
    std::vector<LeagueEntrant> entrants = opponents.entrants;
    entrants.push_back({make_hyper_fast_participant(config), &hyper});
    std::set<std::string> ids;
    for (const LeagueEntrant& entrant : entrants) {
        assert(ids.insert(entrant.participant.id.value).second);
    }
    const LeagueRun run = run_hyper_fast_data_generation_league(entrants, kadoka::league::SchedulerOptions{},
                                                                short_limits(8), Position::startpos());
    assert(!run.games.empty() && !run.trajectories.empty());
    for (const LeagueGameLog& game : run.games) {
        assert(game.black_illegal == 0 && game.white_illegal == 0);
    }
}

/*
{
  "責務": { "main": "Hyper Fast の Engine・Registry・League・dataset 登録の試験を順に実行する" },
  "戻り値": { "exit_code": "失敗すれば assert で異常終了、成功なら 0" }
}
*/
int main() {
    test_search_request_adapter();
    test_trajectory_and_provenance();
    test_registry();
    test_official_league();
    test_data_generation_league();
    test_dataset_registration();
    test_perpetual_check_avoidance();
    test_trajectory_file_and_opponents();
    return 0;
}
