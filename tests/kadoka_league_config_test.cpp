#undef NDEBUG
#include "kadoka/league/league_config.hpp"
#include "kadoka/movegen.hpp"

#include <cassert>
#include <limits>
#include <map>
#include <stdexcept>
#include <string>

using namespace kadoka;
using namespace kadoka::league;

namespace {

// {
//   責務: [FreshEngine: 指定回数の不正な手の後、両者が作った回数の最も少ない局面への手を返すテスト用Engine]
// }
class FreshEngine final : public shogi::Engine {
  public:
    // {
    //   責務: [FreshEngine: 両者で共有する出現局面と、手番ごとの不正な手の回数を受け取る]
    //   引数: [seen: 出現局面] [illegal_per_turn: 合法手の前に返す不正な手の数]
    // }
    FreshEngine(std::map<std::string, unsigned>& seen, unsigned illegal_per_turn)
        : seen_(seen), illegal_(illegal_per_turn) {}

    // {
    //   責務: [name: Engine名を返す]
    //   戻り値: [固定の名前]
    // }
    [[nodiscard]] std::string name() const override {
        return "fresh";
    }

    // {
    //   責務: [search: 不正な手を指定回数返してから、出現回数の最も少ない局面になる手を返す]
    //   引数: [position: 現局面] [limits: 使わない]
    //   戻り値: [選んだ手]
    // }
    [[nodiscard]] shogi::SearchResult search(const shogi::Position& position, const shogi::SearchLimits&) override {
        shogi::SearchResult result;
        if (failed_ < illegal_) {
            ++failed_;
            result.best_move = shogi::Move{shogi::Square{5, 5}, shogi::Square{5, 5}, shogi::PieceType::None, false};
            return result;
        }
        failed_ = 0;
        const auto moves = shogi::generate_legal_moves(position);
        unsigned fewest = std::numeric_limits<unsigned>::max();
        std::string chosen;
        for (const auto& move : moves) {
            const std::string sfen = position.after_move(move).to_sfen();
            const std::string key = sfen.substr(0, sfen.rfind(' '));
            const auto found = seen_.find(key);
            const unsigned visits = found == seen_.end() ? 0 : found->second;
            if (visits < fewest) {
                fewest = visits;
                chosen = key;
                result.best_move = move;
            }
        }
        ++seen_[chosen];
        return result;
    }

  private:
    std::map<std::string, unsigned>& seen_;
    unsigned illegal_;
    unsigned failed_{0};
};

// {
//   責務: [rejected: 設定の本文が拒否されるかを返す]
//   引数: [text: 設定の本文]
//   戻り値: [std::invalid_argumentなら true]
// }
bool rejected(const std::string& text) {
    try {
        (void)parse_league_config(text);
    } catch (const std::invalid_argument&) {
        return true;
    }
    return false;
}

// {
//   責務: [one_match: configの上限を持つ1件の対局表を作る]
//   引数: [config: リーグの規則]
//   戻り値: [参加者IDを固定した対局表の1件]
// }
MatchConfig one_match(const LeagueConfig& config) {
    MatchConfig match;
    match.match_id = "match-00000001";
    match.black = {"sha256:" + std::string(64, 'a')};
    match.white = {"sha256:" + std::string(64, 'b')};
    match.limit_policy_hash = match_limit_policy_hash(config.limits);
    return match;
}

} // namespace

// {
//   責務: [main: 規則の読込・保存・再現、512手超、3回超の再試行、伝搬、rating poolを検証する]
//   引数: [argc: 引数の数] [argv: 設定例のディレクトリ]
//   戻り値: [0。失敗はassertで停止]
// }
int main(int argc, char** argv) {
    assert(argc == 2);
    const std::string directory = argv[1];
    const LeagueConfig official = load_league_config(directory + "/official.json");
    assert(!official.limits.max_plies && !official.limits.max_engine_attempts_per_turn);
    assert(official.limits.jsa500_moves_rule && official.time_control.has_value());
    const LeagueConfig generation = load_league_config(directory + "/data_generation.json");
    assert(!generation.limits.max_plies && !generation.time_control);
    const LeagueConfig benchmark = load_league_config(directory + "/benchmark.json");
    assert(benchmark.limits.max_plies == 512U && benchmark.limits.max_engine_attempts_per_turn == 3U);

    // 保存した実効値を読み直すと、同じ文字列と識別子になる。
    for (const LeagueConfig& config : {official, generation, benchmark}) {
        const LeagueConfig restored = parse_league_config(describe_league_config(config));
        assert(describe_league_config(restored) == describe_league_config(config));
        assert(league_config_hash(restored) == league_config_hash(config));
    }
    assert(league_config_hash(official) != league_config_hash(benchmark));

    // 0 と 1 と境界値はそのまま、null・負数・未知のキーは拒否する。
    const std::string head = "{\"schema\":\"league_config.v1\",";
    assert(parse_league_config(head + "\"max_plies\":0}").limits.max_plies == 0U);
    assert(parse_league_config(head + "\"max_engine_attempts_per_turn\":1}").limits.max_engine_attempts_per_turn == 1U);
    assert(parse_league_config(head + "\"max_plies\":4294967295}").limits.max_plies == 4294967295U);
    assert(rejected(head + "\"max_plies\":4294967296}"));
    assert(rejected(head + "\"max_plies\":-1}"));
    assert(rejected(head + "\"max_plies\":null}"));
    assert(rejected(head + "\"per_engine_max_plies\":1}"));
    assert(rejected("{\"max_plies\":1}"));
    const LeagueConfig off =
        parse_league_config(head + "\"jsa500_moves_rule\":false,\"mutual_impasse_enabled\":false}");
    const auto limits = to_match_limits(off);
    assert(limits.automatic_impasse_rule == shogi::runtime::AutomaticImpasseRule::Disabled);
    assert(!limits.mutual_impasse_enabled && !limits.max_plies);
    assert(limits.black_time_control.has_value() && limits.white_time_control.has_value());

    // 対局表には config の上限が入り、違う上限の対局表は実行できない。
    assert(scheduler_options(benchmark).limits.max_plies == 512U);
    const shogi::Position kings = shogi::Position::from_sfen("4k4/9/9/9/9/9/9/9/4K4 b - 1");

    // 512手超と3回超の再試行。手数上限だけを有限にして打ち切る。
    LeagueConfig long_game = official;
    long_game.time_control.reset();
    long_game.limits.max_plies = 600;
    long_game.limits.jsa500_moves_rule = false;
    std::map<std::string, unsigned> seen;
    FreshEngine black(seen, 5);
    FreshEngine white(seen, 0);
    const LeagueMatchRecord record = run_league_match(long_game, one_match(long_game), black, white, kings);
    assert(record.result.accepted_moves.size() == 600);
    assert(record.result.outcome.reason == shogi::runtime::GameEndReason::PlyLimit);
    assert(record.result.black_illegal_outputs == 1500);
    bool mismatch = false;
    try {
        (void)run_league_match(long_game, one_match(benchmark), black, white, kings);
    } catch (const std::invalid_argument&) {
        mismatch = true;
    }
    assert(mismatch);

    // 対局ログに規則の識別子と実効値が残る。
    const std::string line = serialize_league_match_record(record);
    assert(line.find("\"league_config_hash\":\"" + league_config_hash(long_game) + "\"") != std::string::npos);
    assert(line.find("\"plies\":600") != std::string::npos);

    // rating pool は1つの規則に結び付き、保存して復元できる。未解決は勝敗に数えない。
    const MatchConfig match = one_match(long_game);
    RatingStore store(std::vector<best::ParticipantId>{match.black, match.white});
    assert(!record_league_result(store, record));
    LeagueMatchRecord won = record;
    won.result.outcome =
        shogi::runtime::make_win_outcome(shogi::Color::Black, shogi::runtime::GameEndReason::Checkmate);
    assert(record_league_result(store, won));
    const RatingStore restored = deserialize_rating_store(serialize_rating_store(store));
    assert(restored.league_config_hash() == record.config_hash);
    assert(restored.league_config_text() == record.config_text);
    assert(restored.history().size() == 1);
    LeagueMatchRecord other = won;
    other.config_hash = league_config_hash(benchmark);
    other.config_text = describe_league_config(benchmark);
    bool refused = false;
    try {
        (void)record_league_result(store, other);
    } catch (const std::invalid_argument&) {
        refused = true;
    }
    assert(refused);
    return 0;
}
