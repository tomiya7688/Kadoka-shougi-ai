#include "kadoka/league/league_config.hpp"

#include "kadoka/json/json_document.hpp"
#include "kadoka/usi.hpp"

#include <charconv>
#include <chrono>
#include <fstream>
#include <iterator>
#include <limits>
#include <stdexcept>
#include <utility>

namespace kadoka::league {
namespace {

namespace json = kadoka::shogi::json;
using kadoka::shogi::MutualImpassePolicy;
using kadoka::shogi::runtime::PlayerTimeControl;

// {
//   責務: [kPolicies: 合意持将棋の点数方針と設定ファイル上の名前の対応]
// }
constexpr std::pair<MutualImpassePolicy, std::string_view> kPolicies[] = {
    {MutualImpassePolicy::Jsa24Point, "jsa_24_point"},
    {MutualImpassePolicy::Tournament27PointReplayTie, "tournament_27_point_replay_tie"},
    {MutualImpassePolicy::Tournament27PointWhiteWinsTie, "tournament_27_point_white_wins_tie"},
};

// {
//   責務: [require: 条件が偽なら設定の誤りとして通知する]
//   引数: [condition: 満たすべき条件] [message: 誤りの内容]
//   戻り値: []
// }
void require(bool condition, std::string_view message) {
    if (!condition)
        throw std::invalid_argument("league config: " + std::string(message));
}

// {
//   責務: [read_unsigned: 非負整数を上限付きで読む]
//   引数: [node: 値] [maximum: 許す最大値] [key: 誤り表示の項目名]
//   戻り値: [読んだ値]
// }
std::uint64_t read_unsigned(const json::Node& node, std::uint64_t maximum, std::string_view key) {
    std::uint64_t value = 0;
    const char* const end = node.text.data() + node.text.size();
    const auto parsed = std::from_chars(node.text.data(), end, value);
    require(node.kind == json::Kind::Number && parsed.ec == std::errc{} && parsed.ptr == end && value <= maximum,
            std::string(key) + " must be a non-negative integer in range");
    return value;
}

// {
//   責務: [read_limit: "unlimited" または非負整数の上限を読む]
//   引数: [node: 値] [maximum: 許す最大値] [key: 誤り表示の項目名]
//   戻り値: [無制限は空。0は0のまま]
// }
std::optional<std::uint64_t> read_limit(const json::Node& node, std::uint64_t maximum, std::string_view key) {
    if (node.kind == json::Kind::String && node.text == "unlimited")
        return std::nullopt;
    return read_unsigned(node, maximum, key);
}

// {
//   責務: [read_time_control: "none" または持ち時間と秒読みの組を読む]
//   引数: [node: time_control の値]
//   戻り値: [公式時計なしは空]
// }
std::optional<PlayerTimeControl> read_time_control(const json::Node& node) {
    if (node.kind == json::Kind::String && node.text == "none")
        return std::nullopt;
    require(node.kind == json::Kind::Object && node.keys.size() == 2, "time_control must be none or two times");
    const json::Node* main_time = node.find("main_time_ms");
    const json::Node* byoyomi = node.find("byoyomi_ms");
    require(main_time != nullptr && byoyomi != nullptr, "time_control needs main_time_ms and byoyomi_ms");
    // 時計はナノ秒で数えるため、桁あふれしない範囲に限る。
    constexpr std::uint64_t maximum = std::numeric_limits<std::int64_t>::max() / 1000000;
    return PlayerTimeControl{
        std::chrono::milliseconds(static_cast<std::int64_t>(read_unsigned(*main_time, maximum, "main_time_ms"))),
        std::chrono::milliseconds(static_cast<std::int64_t>(read_unsigned(*byoyomi, maximum, "byoyomi_ms")))};
}

// {
//   責務: [apply_member: 設定の1項目を LeagueConfig に反映する]
//   引数: [config: 反映先] [key: 項目名] [node: 値]
//   戻り値: []
// }
void apply_member(LeagueConfig& config, std::string_view key, const json::Node& node) {
    constexpr std::uint64_t max32 = std::numeric_limits<std::uint32_t>::max();
    const auto narrow = [](const std::optional<std::uint64_t>& value) -> std::optional<std::uint32_t> {
        if (!value)
            return std::nullopt;
        return static_cast<std::uint32_t>(*value);
    };
    if (key == "max_plies") {
        config.limits.max_plies = narrow(read_limit(node, max32, key));
    } else if (key == "max_engine_attempts_per_turn") {
        config.limits.max_engine_attempts_per_turn = narrow(read_limit(node, max32, key));
    } else if (key == "admin_time_limit_ms") {
        config.limits.admin_time_limit_ms = read_limit(node, std::numeric_limits<std::int64_t>::max() / 1000000, key);
    } else if (key == "jsa500_moves_rule") {
        require(node.kind == json::Kind::Boolean, "jsa500_moves_rule must be a boolean");
        config.limits.jsa500_moves_rule = node.boolean;
    } else if (key == "mutual_impasse_enabled") {
        require(node.kind == json::Kind::Boolean, "mutual_impasse_enabled must be a boolean");
        config.mutual_impasse_enabled = node.boolean;
    } else if (key == "mutual_impasse_policy") {
        bool found = false;
        for (const auto& [policy, name] : kPolicies) {
            if (node.kind == json::Kind::String && node.text == name) {
                config.mutual_impasse_policy = policy;
                found = true;
            }
        }
        require(found, "unknown mutual_impasse_policy");
    } else if (key == "time_control") {
        config.time_control = read_time_control(node);
    } else if (key == "schedule") {
        require(node.kind == json::Kind::Object, "schedule must be an object");
        for (std::size_t index = 0; index < node.keys.size(); ++index) {
            const json::Node& value = node.values[index];
            if (node.keys[index] == "mode") {
                require(value.kind == json::Kind::String && (value.text == "round_robin" || value.text == "random"),
                        "schedule.mode must be round_robin or random");
                config.schedule_mode = value.text == "random" ? ScheduleMode::random : ScheduleMode::round_robin;
            } else {
                require(node.keys[index] == "seed", "unknown schedule key");
                config.seed = read_unsigned(value, std::numeric_limits<std::uint64_t>::max(), "schedule.seed");
            }
        }
    } else {
        require(key == "schema" || key == "profile", "unknown key " + std::string(key));
    }
}

// {
//   責務: [limit_json: 上限を "unlimited" か十進数の JSON 値にする]
//   引数: [value: 上限]
//   戻り値: [JSON の値の文字列]
// }
template <typename T> std::string limit_json(const std::optional<T>& value) {
    return value ? std::to_string(*value) : std::string("\"unlimited\"");
}

// {
//   責務: [fnv1a64: 文字列の FNV-1a 64bit 識別子を作る]
//   引数: [text: 対象]
//   戻り値: [fnv1a64:<16桁の16進数>]
// }
std::string fnv1a64(std::string_view text) {
    std::uint64_t hash = 14695981039346656037ULL;
    for (const unsigned char byte : text) {
        hash ^= byte;
        hash *= 1099511628211ULL;
    }
    constexpr char digits[] = "0123456789abcdef";
    std::string output = "fnv1a64:";
    for (int shift = 60; shift >= 0; shift -= 4)
        output.push_back(digits[(hash >> shift) & 0xF]);
    return output;
}

// {
//   責務: [json_string: 文字列を JSON の引用符付き文字列にする]
//   引数: [text: 対象（制御文字を含まない識別子や JSON）]
//   戻り値: [引用符と逆斜線を退避した文字列]
// }
std::string json_string(std::string_view text) {
    std::string output = "\"";
    for (const char character : text) {
        if (character == '"' || character == '\\')
            output.push_back('\\');
        output.push_back(character);
    }
    output.push_back('"');
    return output;
}

// {
//   責務: [reason_name: 終局理由を記録用の英字名にする]
//   引数: [reason: 終局理由]
//   戻り値: [固定の英字名]
// }
std::string_view reason_name(shogi::runtime::GameEndReason reason) {
    using Reason = shogi::runtime::GameEndReason;
    switch (reason) {
    case Reason::Checkmate:
        return "checkmate";
    case Reason::Repetition:
        return "repetition";
    case Reason::PerpetualCheckViolation:
        return "perpetual_check_violation";
    case Reason::Resignation:
        return "resignation";
    case Reason::TimeForfeit:
        return "time_forfeit";
    case Reason::Impasse:
        return "impasse";
    case Reason::NoLegalMoves:
        return "no_legal_moves";
    case Reason::EngineAttemptLimit:
        return "engine_attempt_limit";
    case Reason::PlyLimit:
        return "ply_limit";
    case Reason::Cancelled:
        return "cancelled";
    }
    throw std::invalid_argument("unknown GameEndReason");
}

// {
//   責務: [result_name: 対局結果を記録用の英字名にする]
//   引数: [result: 対局結果]
//   戻り値: [固定の英字名]
// }
std::string_view result_name(shogi::runtime::GameResult result) {
    using Result = shogi::runtime::GameResult;
    switch (result) {
    case Result::BlackWin:
        return "black_win";
    case Result::WhiteWin:
        return "white_win";
    case Result::Draw:
        return "draw";
    case Result::ReplayRequired:
        return "replay_required";
    case Result::Unresolved:
        return "unresolved";
    }
    throw std::invalid_argument("unknown GameResult");
}

} // namespace

LeagueConfig official_league_config() {
    LeagueConfig config;
    config.limits = official_match_limit_policy();
    config.time_control = PlayerTimeControl{std::chrono::minutes(5), std::chrono::seconds(10)}; // 仮の値（#548、D-52）
    return config;
}

LeagueConfig benchmark_league_config() {
    LeagueConfig config;
    config.limits = benchmark_match_limit_policy();
    return config;
}

LeagueConfig parse_league_config(std::string_view text) {
    json::Node root;
    try {
        root = json::parse(text);
    } catch (const json::ParseError& error) {
        throw std::invalid_argument(std::string("league config: ") + error.what());
    }
    require(root.kind == json::Kind::Object, "root must be an object");
    const json::Node* schema = root.find("schema");
    require(schema != nullptr && schema->kind == json::Kind::String && schema->text == "league_config.v1",
            "schema must be league_config.v1");
    LeagueConfig config = official_league_config();
    if (const json::Node* profile = root.find("profile")) {
        require(profile->kind == json::Kind::String && (profile->text == "official" || profile->text == "benchmark"),
                "profile must be official or benchmark");
        if (profile->text == "benchmark")
            config = benchmark_league_config();
    }
    for (std::size_t index = 0; index < root.keys.size(); ++index)
        apply_member(config, root.keys[index], root.values[index]);
    return config;
}

LeagueConfig load_league_config(const std::string& path) {
    std::ifstream input(path, std::ios::binary);
    require(input.good(), "cannot open " + path);
    const std::string text{std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};
    return parse_league_config(text);
}

std::string describe_league_config(const LeagueConfig& config) {
    std::string_view policy_name;
    for (const auto& [policy, name] : kPolicies) {
        if (policy == config.mutual_impasse_policy)
            policy_name = name;
    }
    require(!policy_name.empty(), "unknown mutual_impasse_policy");
    std::string text = "{\"schema\":\"league_config.v1\"";
    text += ",\"max_plies\":" + limit_json(config.limits.max_plies);
    text += ",\"max_engine_attempts_per_turn\":" + limit_json(config.limits.max_engine_attempts_per_turn);
    text += ",\"admin_time_limit_ms\":" + limit_json(config.limits.admin_time_limit_ms);
    text += std::string(",\"jsa500_moves_rule\":") + (config.limits.jsa500_moves_rule ? "true" : "false");
    text += std::string(",\"mutual_impasse_enabled\":") + (config.mutual_impasse_enabled ? "true" : "false");
    text += ",\"mutual_impasse_policy\":" + json_string(policy_name);
    text += ",\"time_control\":";
    if (config.time_control) {
        text += "{\"main_time_ms\":" + std::to_string(config.time_control->main_time.count()) +
                ",\"byoyomi_ms\":" + std::to_string(config.time_control->byoyomi.count()) + "}";
    } else {
        text += "\"none\"";
    }
    return text + "}";
}

std::string league_config_hash(const LeagueConfig& config) {
    return fnv1a64(describe_league_config(config));
}

shogi::runtime::MatchLimits to_match_limits(const LeagueConfig& config, std::function<bool()> cancel_requested) {
    shogi::runtime::MatchLimits limits;
    limits.max_plies = config.limits.max_plies;
    limits.max_engine_attempts_per_turn = config.limits.max_engine_attempts_per_turn;
    limits.admin_time_limit.reset();
    if (config.limits.admin_time_limit_ms) {
        require(*config.limits.admin_time_limit_ms <= std::numeric_limits<std::int64_t>::max() / 1000000,
                "admin_time_limit_ms is out of range");
        limits.admin_time_limit =
            std::chrono::milliseconds(static_cast<std::int64_t>(*config.limits.admin_time_limit_ms));
    }
    limits.automatic_impasse_rule = config.limits.jsa500_moves_rule ? shogi::runtime::AutomaticImpasseRule::Jsa500Moves
                                                                    : shogi::runtime::AutomaticImpasseRule::Disabled;
    limits.mutual_impasse_enabled = config.mutual_impasse_enabled;
    limits.mutual_impasse_policy = config.mutual_impasse_policy;
    limits.black_time_control = config.time_control;
    limits.white_time_control = config.time_control;
    limits.cancel_requested = std::move(cancel_requested);
    return limits;
}

MatchLimitPolicy match_limit_policy_from(const shogi::runtime::MatchLimits& limits) {
    MatchLimitPolicy policy;
    policy.max_plies = limits.max_plies;
    policy.max_engine_attempts_per_turn = limits.max_engine_attempts_per_turn;
    if (limits.admin_time_limit)
        policy.admin_time_limit_ms = static_cast<std::uint64_t>(limits.admin_time_limit->count());
    policy.jsa500_moves_rule = limits.automatic_impasse_rule == shogi::runtime::AutomaticImpasseRule::Jsa500Moves;
    return policy;
}

SchedulerOptions scheduler_options(const LeagueConfig& config) {
    return SchedulerOptions{config.schedule_mode, config.seed, config.limits};
}

LeagueMatchRecord run_league_match(const LeagueConfig& config, const MatchConfig& match, shogi::Engine& black,
                                   shogi::Engine& white, const shogi::Position& opening,
                                   std::function<bool()> cancel_requested, const shogi::SearchLimits& black_search,
                                   const shogi::SearchLimits& white_search) {
    require(match.limit_policy_hash == match_limit_policy_hash(config.limits),
            "schedule was created with different limits");
    shogi::runtime::MatchLimits limits = to_match_limits(config, std::move(cancel_requested));
    limits.black_search = black_search;
    limits.white_search = white_search;
    LeagueMatchRecord record{match, {}, describe_league_config(config), league_config_hash(config)};
    record.result = shogi::runtime::run_headless_match(black, white, opening, limits);
    return record;
}

std::string serialize_league_match_record(const LeagueMatchRecord& record) {
    std::string line = "{\"schema\":\"league_game.v1\",\"match_id\":" + json_string(record.match.match_id);
    line += ",\"black\":" + json_string(record.match.black.value);
    line += ",\"white\":" + json_string(record.match.white.value);
    line += ",\"seed\":" + std::to_string(record.match.seed);
    line += ",\"result\":" + json_string(result_name(record.result.outcome.result));
    line += ",\"reason\":" + json_string(reason_name(record.result.outcome.reason));
    line += ",\"plies\":" + std::to_string(record.result.accepted_moves.size());
    line += ",\"moves\":[";
    for (std::size_t index = 0; index < record.result.accepted_moves.size(); ++index) {
        if (index != 0)
            line.push_back(',');
        line += json_string(shogi::move_to_usi(record.result.accepted_moves[index]));
    }
    line += "],\"black_illegal_outputs\":" + std::to_string(record.result.black_illegal_outputs);
    line += ",\"white_illegal_outputs\":" + std::to_string(record.result.white_illegal_outputs);
    line += ",\"league_config_hash\":" + json_string(record.config_hash);
    line += ",\"league_config\":" + json_string(record.config_text);
    return line + "}";
}

bool record_league_result(RatingStore& store, const LeagueMatchRecord& record) {
    store.bind_league_config(record.config_hash, record.config_text);
    GameResult result{};
    switch (record.result.outcome.result) {
    case shogi::runtime::GameResult::BlackWin:
        result = GameResult::black_win;
        break;
    case shogi::runtime::GameResult::WhiteWin:
        result = GameResult::white_win;
        break;
    case shogi::runtime::GameResult::Draw:
        result = GameResult::draw;
        break;
    default:
        return false;
    }
    store.record_result(record.match.black, record.match.white, result);
    return true;
}

} // namespace kadoka::league
