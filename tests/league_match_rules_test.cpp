#undef NDEBUG
#include "kadoka/league/match_scheduler.hpp"
#include "kadoka/league/rating_store.hpp"
#include "kadoka/match_result_store/match_result_store.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/runtime/game_history.hpp"

#include <algorithm>
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <random>
#include <stdexcept>
#include <string>
#include <vector>

using namespace kadoka;
using namespace kadoka::league;
using namespace kadoka::shogi;
using namespace kadoka::shogi::runtime;

namespace {

/* {
  "責務": {"RandomEngine": "seed 固定で合法手を一様に選ぶ試験用 Engine"},
  "フィールド": {"generator_": "乱数生成器"},
  "補足": ["合法手が無い時は既定の手を返し、runtime の終局判定に任せる"]
} */
class RandomEngine final : public Engine {
  public:
    /* {"責務": {"RandomEngine": "seed を受け取る"}, "引数": {"seed": "乱数の種"}} */
    explicit RandomEngine(std::uint64_t seed) : generator_(seed) {}
    /* {"責務": {"name": "名前を返す"}, "戻り値": {"name": "random"}} */
    std::string name() const override {
        return "random";
    }
    /* {"責務": {"search": "合法手を1つ選ぶ"}, "引数": {"position": "局面"}, "戻り値": {"result": "選んだ手"}} */
    SearchResult search(const Position& position, const SearchLimits&) override {
        const auto moves = generate_legal_moves(position);
        SearchResult result;
        if (!moves.empty()) {
            result.best_move = moves[generator_() % moves.size()];
        }
        return result;
    }

  private:
    std::mt19937_64 generator_;
};

/* {
  "責務": {"rejects": "呼び出しが例外を送出するかを返す"},
  "引数": {"call": "確かめる処理"},
  "戻り値": {"rejected": "std::exception が出れば true"}
} */
template <class Call> bool rejects(Call call) {
    try {
        call();
    } catch (const std::exception&) {
        return true;
    }
    return false;
}

/* {
  "責務": {"check_config": "設定ファイルの往復と不正入力の拒否を確かめる"},
  "処理": ["1: 公式の既定値を確かめる", "2: 有限値と 0 を往復する", "3: 不正な本文を拒否する"]
} */
void check_config() {
    const LeagueConfig official;
    const MatchLimits limits = make_match_limits(official);
    assert(!limits.max_plies && !limits.max_engine_attempts_per_turn && !limits.max_match_duration);
    assert(limits.automatic_impasse_rule == AutomaticImpasseRule::Jsa500Moves);

    LeagueConfig custom;
    custom.profile = LeagueProfile::DataGeneration;
    custom.max_plies = 0;
    custom.max_engine_attempts_per_turn = 1;
    custom.max_match_duration = std::chrono::milliseconds{5000};
    custom.automatic_impasse_rule = AutomaticImpasseRule::Disabled;
    custom.mutual_impasse_enabled = false;
    custom.time_control = PlayerTimeControl{std::chrono::milliseconds{60000}, std::chrono::milliseconds{1000}};
    const std::string text = serialize_league_config(custom);
    const LeagueConfig loaded = parse_league_config(text);
    assert(serialize_league_config(loaded) == text);
    assert(match_limits_hash(make_match_limits(loaded)) == match_limits_hash(make_match_limits(custom)));
    assert(match_limits_hash(make_match_limits(loaded)) != match_limits_hash(limits));
    assert(loaded.max_plies == std::optional<std::uint32_t>{0});

    assert(rejects([&] { (void)parse_league_config(text + "max_plies=1\n"); }));
    assert(rejects([&] { (void)parse_league_config(text + "unknown=1\n"); }));
    assert(rejects([] { (void)parse_league_config("schema=kadoka.league_config.v1\n"); }));
    assert(rejects([] { (void)parse_league_config("schema=other\n"); }));
}

/* {
  "責務": {"check_propagation": "scheduler から runner、対局ログ、rating pool へ規則が伝わることを確かめる"},
  "処理": ["1: 全カードに同じ規則が入る", "2: 対局の記録と hash を保存して読み戻す", "3: 異なる規則の混在を拒否する"]
} */
void check_propagation() {
    best::ParticipantRegistry registry;
    std::vector<std::string> ids;
    for (const char* family : {"first", "second"}) {
        best::Participant participant;
        participant.family = family;
        participant.model_id = std::string(family) + ".model";
        participant.model_version = "1.0.0";
        participant.search_config_hash = best::compute_config_hash({{"depth", "1"}});
        participant.orchestrator_config_hash = best::compute_config_hash({{"mode", "test"}});
        participant.time_control_config_hash = best::compute_config_hash({{"limit", "test"}});
        participant.id = best::participant_id(participant);
        ids.push_back(participant.id.value);
        registry.register_participant(participant);
    }
    SchedulerOptions options;
    LeagueConfig config;
    config.max_plies = 4;
    options.league = config;
    const auto matches = create_schedule(registry, options);
    assert(matches.size() == 2);
    assert(matches[0].league && matches[1].league && matches[1].league->max_plies == config.max_plies);

    RandomEngine black(1);
    RandomEngine white(2);
    const LeagueMatchLog log = run_league_match(matches[0], black, white, Position::startpos());
    assert(log.result.outcome.reason == GameEndReason::PlyLimit);
    assert(log.result.accepted_moves.size() == 4);
    assert(log.match_rules_hash == match_limits_hash(make_match_limits(config)));
    assert(rejects([&] { (void)run_league_match(MatchConfig{}, black, white, Position::startpos()); }));

    match_result_store::MatchRecord record;
    record.match_id = matches[0].match_id;
    record.sente = ids[0];
    record.gote = ids[1];
    record.time_config.byoyomi_ms = 0;
    record.record_reference = shogi::runtime::generate_ulid();
    record.match_rules = log.match_rules;
    record.match_rules_hash = log.match_rules_hash;
    const std::string line = match_result_store::serialize_match_record(record);
    const auto loaded = match_result_store::parse_match_record(line);
    assert(loaded.match_rules == log.match_rules && loaded.match_rules_hash == log.match_rules_hash);
    record.match_rules_hash = "fnv1a64:0000000000000000";
    assert(rejects([&] { (void)match_result_store::serialize_match_record(record); }));

    RatingStore pool(registry);
    pool.set_match_rules(log.match_rules, log.match_rules_hash);
    pool.record_result({ids[0]}, {ids[1]}, league::GameResult::draw);
    const RatingStore restored = deserialize_rating_store(serialize_rating_store(pool));
    assert(restored.match_rules() == log.match_rules);
    LeagueConfig other = config;
    other.max_plies = 5;
    const MatchLimits other_limits = make_match_limits(other);
    assert(
        rejects([&] { pool.set_match_rules(describe_match_limits(other_limits), match_limits_hash(other_limits)); }));
}

/* {
  "責務": {"check_stops": "実行時間の上限と合意持将棋の無効化を確かめる"},
  "処理": ["1: 0 ミリ秒は最初の出力の後に MatchDurationLimit で止まる", "2: 十分長い上限は手数上限まで進む"]
} */
void check_stops() {
    RandomEngine black(3);
    RandomEngine white(4);
    MatchLimits limits;
    limits.max_plies = 2;
    limits.max_match_duration = std::chrono::milliseconds{0};
    const MatchResult stopped = run_headless_match(black, white, Position::startpos(), limits);
    assert(stopped.outcome.reason == GameEndReason::MatchDurationLimit && stopped.accepted_moves.empty());
    limits.max_match_duration = std::chrono::hours{1};
    assert(run_headless_match(black, white, Position::startpos(), limits).outcome.reason == GameEndReason::PlyLimit);
    assert(describe_match_limits(limits).find("\"max_match_duration_ms\":3600000") != std::string::npos);
}

/* {
  "責務": {"OfferingEngine": "合意持将棋を申し出て、申し出は受理する試験用 Engine"}
} */
class OfferingEngine final : public Engine {
  public:
    /* {"責務": {"name": "名前を返す"}, "戻り値": {"name": "offering"}} */
    std::string name() const override {
        return "offering";
    }
    /* {"責務": {"search": "合意持将棋を申し出る"}, "戻り値": {"result": "申し出の行動"}} */
    SearchResult search(const Position&, const SearchLimits&) override {
        SearchResult result;
        result.action = EngineAction::OfferMutualImpasse;
        return result;
    }
    /* {"責務": {"respond_to_mutual_impasse_offer": "受理する"}, "戻り値": {"response": "Accept"}} */
    MutualImpasseResponse respond_to_mutual_impasse_offer(const Position&) override {
        return MutualImpasseResponse::Accept;
    }
};

/* {
  "責務": {"check_mutual_toggle": "合意持将棋の無効化が裁定に反映されることを確かめる"},
  "処理": ["1: 有効なら持将棋で終わる", "2: 無効なら申し出は受理されず再試行上限で止まる"]
} */
void check_mutual_toggle() {
    const Position position = Position::from_sfen("4K4/9/9/9/9/9/9/9/4k4 b - 1");
    OfferingEngine black;
    OfferingEngine white;
    MatchLimits limits;
    limits.max_engine_attempts_per_turn = 1;
    assert(run_headless_match(black, white, position, limits).outcome.reason == GameEndReason::Impasse);
    limits.mutual_impasse_enabled = false;
    assert(run_headless_match(black, white, position, limits).outcome.reason == GameEndReason::EngineAttemptLimit);
}

/* {
  "責務": {"measure_random": "ランダムAIの打切り率と手数分布を、512手上限と無制限で比べる"},
  "処理": ["1: 同じ seed の40局を2条件で実行する", "2: 打切り数と手数の分位点を出力する", "3: 512手以下の局が一致することを確かめる"],
  "引数": {"rule": "500手規則の有無"}
} */
void measure_random(AutomaticImpasseRule rule) {
    constexpr int kGames = 20;
    std::vector<std::size_t> limited;
    std::vector<std::size_t> unlimited;
    int truncated = 0;
    for (int game = 0; game < kGames; ++game) {
        for (const bool bounded : {true, false}) {
            RandomEngine black(1000 + game * 2);
            RandomEngine white(1001 + game * 2);
            MatchLimits limits;
            limits.automatic_impasse_rule = rule;
            if (!bounded) {
                limits.max_plies = std::nullopt;
            }
            const MatchResult result = run_headless_match(black, white, Position::startpos(), limits);
            (bounded ? limited : unlimited).push_back(result.accepted_moves.size());
            if (bounded && result.outcome.reason == GameEndReason::PlyLimit) {
                ++truncated;
            } else if (!bounded) {
                assert(result.outcome.reason != GameEndReason::PlyLimit);
                assert(result.accepted_moves.size() >= limited.back());
            }
        }
    }
    std::sort(limited.begin(), limited.end());
    std::sort(unlimited.begin(), unlimited.end());
    if (rule == AutomaticImpasseRule::Disabled) {
        // 無制限では 512 手を超える局があることを確かめる
        assert(unlimited.back() > 512);
    }
    std::printf("rule500=%d games=%d truncated512=%d plies512(median,p90,max)=%zu,%zu,%zu "
                "unlimited(median,p90,max)=%zu,%zu,%zu\n",
                rule == AutomaticImpasseRule::Jsa500Moves ? 1 : 0, kGames, truncated, limited[kGames / 2],
                limited[kGames * 9 / 10], limited.back(), unlimited[kGames / 2], unlimited[kGames * 9 / 10],
                unlimited.back());
}

} // namespace

/* {"責務": {"main": "全検査を順に実行する"}, "戻り値": {"code": "成功は 0"}} */
int main() {
    check_config();
    check_propagation();
    check_stops();
    check_mutual_toggle();
    measure_random(AutomaticImpasseRule::Jsa500Moves);
    measure_random(AutomaticImpasseRule::Disabled);
    return 0;
}
