#undef NDEBUG
#include "kadoka/league/match_scheduler.hpp"
#include "kadoka/league/rating_store.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/runtime/game_history.hpp"
#include "kadoka/runtime/league_config.hpp"

#include <algorithm>
#include <cassert>
#include <chrono>
#include <cstdint>
#include <iostream>
#include <random>
#include <stdexcept>
#include <string>
#include <vector>

using namespace kadoka::shogi;
using namespace kadoka::shogi::runtime;

namespace {

/* {
  "責務": {"RandomEngine": "固定seedで合法手から選ぶテスト用の Engine"},
  "フィールド": {"random_": "乱数生成器", "quiet_": "真なら駒を取らず成らない盤上の手を優先する"},
  "補足": ["quiet は長期戦AIの仮の代役（本物の長期戦特化AIでの比較は未実施 #548）"]
} */
class RandomEngine final : public Engine {
  public:
    RandomEngine(std::uint64_t seed, bool quiet) : random_(seed), quiet_(quiet) {}

    [[nodiscard]] std::string name() const override {
        return "random-league-config-test-engine";
    }

    [[nodiscard]] SearchResult search(const Position& position, const SearchLimits&) override {
        std::vector<Move> moves = generate_legal_moves(position);
        if (quiet_) {
            std::vector<Move> calm;
            for (const Move& move : moves) {
                if (!move.is_drop() && !move.promote && position.at(move.to).empty()) {
                    calm.push_back(move);
                }
            }
            if (!calm.empty()) {
                moves = calm;
            }
        }
        SearchResult result;
        if (!moves.empty()) {
            result.best_move = moves[random_() % moves.size()];
        }
        return result;
    }

  private:
    std::mt19937_64 random_;
    bool quiet_;
};

/* {
  "責務": {"rejects": "関数が指定の例外を送出するかを調べる"},
  "処理": ["1: 呼び出して例外の型を確かめる"],
  "引数": {"action": "呼び出す処理"},
  "戻り値": {"thrown": "std::invalid_argument が出れば true"}
} */
template <typename Action> bool rejects(Action action) {
    try {
        action();
    } catch (const std::invalid_argument&) {
        return true;
    }
    return false;
}

/* {
  "責務": {"report_truncation": "無作為対局の手数分布と512手打切り率を測って表示する"},
  "処理": ["1: 500手規則を切り、固定seedで対局する", "2: 512手を超えた局を数えて表示する"],
  "引数": {"label": "表示名", "quiet": "長期戦の代役を使うか"},
  "戻り値": {"over": "512手を超えた局数"}
} */
int report_truncation(const char* label, bool quiet) {
    constexpr int kGames = 6;
    LeagueConfig config = make_league_config(LeagueProfile::Official);
    config.rules.automatic_impasse_rule = AutomaticImpasseRule::Disabled;
    config.rules.max_plies = 1500; // 試験時間を抑える安全上限（暫定値 #548）
    int over = 0;
    std::vector<std::size_t> plies;
    for (int game = 0; game < kGames; ++game) {
        RandomEngine black(100 + game, quiet);
        RandomEngine white(200 + game, quiet);
        const MatchResult result = run_headless_match(black, white, Position::startpos(), config.to_match_limits());
        assert(result.black_illegal_outputs == 0 && result.white_illegal_outputs == 0);
        plies.push_back(result.accepted_moves.size());
        over += result.accepted_moves.size() > 512 ? 1 : 0;
    }
    std::sort(plies.begin(), plies.end());
    std::cout << label << ": truncated_at_512=" << over << '/' << kGames << " plies=";
    for (const std::size_t value : plies) {
        std::cout << value << ' ';
    }
    std::cout << '\n';
    return over;
}

} // namespace

int main() {
    {
        // 公式は無制限・500手規則有効、他の用途は従来の安全上限を保つ。
        const LeagueConfig official = make_league_config(LeagueProfile::Official);
        assert(!official.rules.max_plies && !official.rules.max_engine_attempts_per_turn);
        assert(official.rules.automatic_impasse_rule == AutomaticImpasseRule::Jsa500Moves);
        const LeagueConfig benchmark = make_league_config(LeagueProfile::Benchmark);
        assert(benchmark.rules.max_plies == 512U && benchmark.rules.max_engine_attempts_per_turn == 3U);
    }
    {
        // 保存して読み戻すと、同じ本文と同じ実効値の識別子になる。
        LeagueConfig config = make_league_config(LeagueProfile::DataGeneration);
        config.rules.max_plies = 0;
        config.rules.max_engine_attempts_per_turn = std::nullopt;
        config.rules.mutual_impasse_agreement_enabled = false;
        config.rules.black_time_control =
            PlayerTimeControl{std::chrono::milliseconds(60000), std::chrono::milliseconds(1000)};
        config.rules.max_match_duration = std::chrono::milliseconds(5000);
        const std::string text = serialize_league_config(config);
        const LeagueConfig loaded = parse_league_config("# comment\n" + text);
        assert(serialize_league_config(loaded) == text);
        assert(match_limits_hash(loaded.to_match_limits()) == match_limits_hash(config.to_match_limits()));
        assert(loaded.rules.max_plies == 0U && !loaded.rules.max_engine_attempts_per_turn);
        assert(rejects([&] { (void)parse_league_config(text + "extra=1\n"); }));
        assert(rejects([&] { (void)parse_league_config(text + "max_plies=1\n"); }));
        assert(rejects([] { (void)parse_league_config("schema=kadoka.league_config.v1\n"); }));
        std::string negative = text;
        negative.replace(negative.find("max_plies=0"), 11, "max_plies=-1");
        assert(rejects([&] { (void)parse_league_config(negative); }));
    }
    {
        // 実行時間の上限 0 は非終局の出力で止まり、正式な詰みは優先される。
        LeagueConfig config = make_league_config(LeagueProfile::Official);
        config.rules.max_match_duration = std::chrono::milliseconds(0);
        RandomEngine black(1, false);
        RandomEngine white(2, false);
        const MatchResult stopped = run_headless_match(black, white, Position::startpos(), config.to_match_limits());
        assert(stopped.outcome.reason == GameEndReason::MatchDurationLimit);
        assert(stopped.outcome.result == GameResult::Unresolved && stopped.accepted_moves.empty());
        assert(stopped.limits_hash == match_limits_hash(config.to_match_limits()));
        assert(stopped.limits_record == describe_match_limits(config.to_match_limits()));
        const MatchResult mated = run_headless_match(
            black, white, Position::from_sfen("4k4/9/9/9/9/9/9/3grg3/4K4 b - 1"), config.to_match_limits());
        assert(mated.outcome.reason == GameEndReason::Checkmate);
    }
    {
        // 棋譜の終局イベントに実効上限を保存し、読み戻せる。
        const std::string record = describe_match_limits(MatchLimits{});
        GameHistoryRecorder recorder{Position::startpos()};
        recorder.record_terminal(make_unresolved_outcome(GameEndReason::MatchDurationLimit), record);
        const std::string line = serialize_game_aux_record(recorder.events().back());
        const GameAuxRecord loaded = deserialize_game_aux_record(line);
        assert(loaded.match_limits == record);
        assert(loaded.terminal->reason == GameEndReason::MatchDurationLimit);
    }
    {
        // rating pool は規則を保存し、異なる規則の混在を拒否する。
        const std::string hash = match_limits_hash(MatchLimits{});
        const kadoka::best::ParticipantId first{"sha256:" + std::string(64, 'a')};
        const kadoka::best::ParticipantId second{"sha256:" + std::string(64, 'b')};
        kadoka::league::RatingStore store(std::vector<kadoka::best::ParticipantId>{first, second});
        store.set_match_rules_hash(hash);
        store.record_result(first, second, kadoka::league::GameResult::draw);
        const auto loaded = kadoka::league::deserialize_rating_store(kadoka::league::serialize_rating_store(store));
        assert(loaded.match_rules_hash() == hash);
        kadoka::league::RatingStore other = loaded;
        assert(rejects([&] { other.set_match_rules_hash("fnv1a64:0000000000000000"); }));
        assert(rejects([&] { other.set_match_rules_hash("broken"); }));
    }
    {
        // 長期戦の代役と無作為AIで、512手打切り率と手数分布を比べる。少なくとも1局は512手を超える。
        const int random_over = report_truncation("random", false);
        const int quiet_over = report_truncation("quiet_proxy", true);
        assert(random_over + quiet_over > 0);
    }
    return 0;
}
