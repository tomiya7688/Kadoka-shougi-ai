#undef NDEBUG
#include "kadoka/hyper_fast/hyper_fast.hpp"
#include "kadoka/hyper_fast/hyper_fast_league.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/opening/opening_provider.hpp"
#include "kadoka/usi.hpp"

#include <cassert>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <optional>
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

/*
{
  "責務": { "play_usi": "局面に USI 文字列の手を合法手から探して指し、次の局面を返す" },
  "処理": ["合法手の USI 文字列と一致する手を探し、無ければ例外にする", "after_move で次の局面を作る"],
  "引数": { "position": "局面", "usi": "USI 形式の手" },
  "戻り値": { "next": "次の局面" },
  "エラー": { "std::runtime_error": "合法手に無い時" }
}
*/
Position play_usi(const Position& position, const std::string& usi) {
    for (const auto& legal : kadoka::shogi::generate_legal_moves(position)) {
        if (kadoka::shogi::move_to_usi(legal) == usi)
            return position.after_move(legal);
    }
    throw std::runtime_error("fixture move is not legal: " + usi);
}

/*
{
  "責務": { "cycle_history": "王手の循環手順を3周させた履歴（4回目の同一局面の直前まで）を作る" },
  "処理": ["初期局面から、4手の循環手順を3周（12手）指して履歴へ積み、最後の1手の局面を除く"],
  "引数": { "sfen": "初期局面", "cycle": "4手の循環手順（USI）" },
  "戻り値": { "history": "初期局面から11手後までの局面列（12個）" }
}
*/
std::vector<Position> cycle_history(const std::string& sfen, const std::vector<std::string>& cycle) {
    std::vector<Position> history{Position::from_sfen(sfen)};
    for (int round = 0; round < 3; ++round) {
        for (const auto& usi : cycle)
            history.push_back(play_usi(history.back(), usi));
    }
    // 最後の1手が4回目の同一局面を作るので、その直前（11手後）までを返す
    history.pop_back();
    return history;
}

/*
{
  "責務": { "test_perpetual_check_move_is_not_returned": "連続王手の反則側の根で、循環を完成させる手を Hyper Fast が返さないことを確かめる（先手・後手の両方）" },
  "処理": [
    "先手の飛車が後手玉へ王手し続ける循環で、先手の根が反則手 2e1e を返さないことを確かめる",
    "後手の飛車が先手玉へ王手し続ける循環で、後手の根が反則手 8e9e を返さないことを確かめる",
    "返した手が合法手であることを確かめる"
  ],
  "引数": {},
  "戻り値": {},
  "副作用": "なし"
}
*/
void test_perpetual_check_move_is_not_returned() {
    struct Case {
        std::string sfen;
        std::vector<std::string> cycle;
        std::string losing_move;
    };
    const std::vector<Case> cases{
        {"8k/9/9/9/8R/9/9/9/K8 w - 1", {"1a2a", "1e2e", "2a1a", "2e1e"}, "2e1e"},
        {"8k/9/9/9/r8/9/9/9/K8 b - 1", {"9i8i", "9e8e", "8i9i", "8e9e"}, "8e9e"},
    };
    for (const Case& test_case : cases) {
        const std::vector<Position> history = cycle_history(test_case.sfen, test_case.cycle);
        const Position& root = history.back();
        HyperFastConfig config;
        config.fixed_work_units = 200;
        HyperFastEngine engine(config);
        const SearchRequest request{root, SearchLimits{}, SearchHistoryView{std::span<const Position>(history)}};
        const SearchResult result = engine.search(request);
        const std::string usi = kadoka::shogi::move_to_usi(result.best_move);
        assert(usi != test_case.losing_move);
        bool legal = false;
        for (const auto& move : kadoka::shogi::generate_legal_moves(root)) {
            legal = legal || kadoka::shogi::move_to_usi(move) == usi;
        }
        assert(legal);
    }
}

/*
{
  "責務": { "test_trajectory_jsonl_file": "candidate trajectory の JSON Lines 書き出しが 1 判断 1 行で追記され、失敗を例外にすることを確かめる" },
  "処理": [
    "記録した判断を 1 件書き、続けて追記して 2 行になることを確かめる",
    "各行が JSON の 1 行（{ で始まり } で終わる）であることを確かめる",
    "空の列は 0 行で、開けないパスは例外になることを確かめる"
  ],
  "引数": {},
  "戻り値": {},
  "副作用": "カレントディレクトリに一時ファイルを作り、終了時に消す"
}
*/
void test_trajectory_jsonl_file() {
    namespace fs = std::filesystem;
    const Position position =
        Position::from_sfen("lns3gnl/rg1k1+B1b1/p3p3p/2pp3p1/1p1P1p3/P1P3P2/1Ps1PPNPP/4G1R1L/LNSK1GS2 b P 49");
    HyperFastConfig config;
    config.fixed_work_units = 200;
    config.record_trajectory = true;
    HyperFastEngine engine(config);
    (void)engine.search(position, SearchLimits{});
    const std::vector<DecisionTrajectory> log = engine.take_trajectory_log();
    assert(log.size() == 1);

    const fs::path path = fs::current_path() / "hyper_fast_trajectory_jsonl_test.jsonl";
    fs::remove(path);
    const std::size_t first = write_trajectory_jsonl(path.string(), log);
    const std::size_t second = write_trajectory_jsonl(path.string(), log);
    assert(first == 1 && second == 1);

    std::ifstream input(path);
    std::string line;
    std::size_t lines = 0;
    while (std::getline(input, line)) {
        assert(!line.empty() && line.front() == '{' && line.back() == '}');
        ++lines;
    }
    assert(lines == 2);
    input.close();

    const std::size_t none = write_trajectory_jsonl(path.string(), std::span<const DecisionTrajectory>{});
    assert(none == 0);
    fs::remove(path);

    bool threw = false;
    try {
        (void)write_trajectory_jsonl((fs::current_path() / "no_such_dir_503" / "x.jsonl").string(), log);
    } catch (const std::runtime_error&) {
        threw = true;
    }
    assert(threw);
}

} // namespace

/*
{
  "責務": { "test_opening_hint": "定跡の hint が、合法手のうち信頼度×重みが最大の候補に限られ、定跡が無い個体・局面では使われないことを確かめる（Issue #503）" },
  "処理": ["定跡の候補を 2 つ登録し、高い方の手が選ばれることを確かめる", "定跡のある局面では hint を使ったと記録されることを確かめる", "定跡を指定しない個体と別の局面の定跡では hint を使わないことを確かめる"]
}
*/
void test_opening_hint() {
    const Position position =
        Position::from_sfen("lns3gnl/rg1k1+B1b1/p3p3p/2pp3p1/1p1P1p3/P1P3P2/1Ps1PPNPP/4G1R1L/LNSK1GS2 b P 49");
    const std::vector<Move> legal = generate_legal_moves(position);
    assert(legal.size() >= 2);

    kadoka::opening::InMemoryOpeningProvider provider;
    provider.add(position.to_sfen(), {kadoka::opening::OpeningCandidate{legal[0], 0.2, 1.0},
                                      kadoka::opening::OpeningCandidate{legal[1], 0.9, 2.0}});
    const std::optional<Move> hint = select_opening_hint(provider, position, legal);
    assert(hint.has_value());
    assert(move_to_usi(*hint) == move_to_usi(legal[1]));

    HyperFastConfig config;
    config.fixed_work_units = 200;
    config.opening_provider = &provider;
    HyperFastEngine engine(config);
    const SearchResult result = engine.search(position, SearchLimits{});
    assert(engine.last_outcome().opening_hint_used);
    bool result_is_legal = false;
    for (const Move& move : legal) {
        result_is_legal = result_is_legal || move_to_usi(move) == move_to_usi(result.best_move);
    }
    assert(result_is_legal);

    HyperFastEngine no_opening(HyperFastConfig{.fixed_work_units = 200});
    (void)no_opening.search(position, SearchLimits{});
    assert(!no_opening.last_outcome().opening_hint_used);

    kadoka::opening::InMemoryOpeningProvider other;
    other.add("lns3gnl/rg1k1+B1b1/p3p3p/2pp3p1/1p1P1p3/P1P3P2/1Ps1PPNPP/4G1R1L/LNSK1GS2 w P 49",
              {kadoka::opening::OpeningCandidate{legal[0], 1.0, 1.0}});
    HyperFastConfig other_config;
    other_config.fixed_work_units = 200;
    other_config.opening_provider = &other;
    HyperFastEngine other_engine(other_config);
    (void)other_engine.search(position, SearchLimits{});
    assert(!other_engine.last_outcome().opening_hint_used);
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
    test_perpetual_check_move_is_not_returned();
    test_trajectory_jsonl_file();
    test_registry();
    test_official_league();
    test_data_generation_league();
    test_dataset_registration();
    test_opening_hint();
    return 0;
}
