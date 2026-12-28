#include "kadoka/league/league_config.hpp"

#include <charconv>
#include <map>
#include <stdexcept>
#include <system_error>

namespace kadoka::league {
namespace {

using shogi::MutualImpassePolicy;
using shogi::runtime::AutomaticImpasseRule;

constexpr std::string_view kSchema = "schema=kadoka.league_config.v1";

// {
//   "責務": {"parse_number": "0以上の十進整数を読む"},
//   "処理": ["1: 全文字を数値に変換できるか確かめる"],
//   "引数": {"text": "値の文字列"},
//   "戻り値": {"value": "読んだ整数"},
//   "エラー": {"std::invalid_argument": "整数でない、または範囲外の時"}
// }
std::uint32_t parse_number(std::string_view text) {
    std::uint32_t value = 0;
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value);
    if (text.empty() || error != std::errc{} || end != text.data() + text.size())
        throw std::invalid_argument("invalid number in league config");
    return value;
}

// {
//   "責務": {"parse_limit": "unlimited か整数の上限を読む"},
//   "処理": ["1: unlimited なら空を返す", "2: それ以外は整数として読む"],
//   "引数": {"text": "値の文字列"},
//   "戻り値": {"limit": "上限。無制限は std::nullopt"},
//   "エラー": {"std::invalid_argument": "どちらでもない時"}
// }
std::optional<std::uint32_t> parse_limit(std::string_view text) {
    if (text == "unlimited")
        return std::nullopt;
    return parse_number(text);
}

// {
//   "責務": {"profile_name": "区分を固定の英字名にする"},
//   "処理": ["1: 区分ごとの名前を返す"],
//   "引数": {"profile": "区分"},
//   "戻り値": {"name": "英字名"},
//   "エラー": {"std::invalid_argument": "未知の値の時"}
// }
std::string profile_name(LeagueProfile profile) {
    switch (profile) {
    case LeagueProfile::Official:
        return "official";
    case LeagueProfile::DataGeneration:
        return "data_generation";
    case LeagueProfile::Benchmark:
        return "benchmark";
    }
    throw std::invalid_argument("unknown LeagueProfile");
}

// {
//   "責務": {"impasse_policy_name": "合意持将棋の点数方針を固定の英字名にする"},
//   "処理": ["1: 方針ごとの名前を返す"],
//   "引数": {"policy": "点数方針"},
//   "戻り値": {"name": "英字名"},
//   "エラー": {"std::invalid_argument": "未知の値の時"}
// }
std::string impasse_policy_name(MutualImpassePolicy policy) {
    switch (policy) {
    case MutualImpassePolicy::Jsa24Point:
        return "jsa_24_point";
    case MutualImpassePolicy::Tournament27PointReplayTie:
        return "tournament_27_point_replay_tie";
    case MutualImpassePolicy::Tournament27PointWhiteWinsTie:
        return "tournament_27_point_white_wins_tie";
    }
    throw std::invalid_argument("unknown MutualImpassePolicy");
}

} // namespace

shogi::runtime::MatchLimits make_match_limits(const LeagueConfig& config) {
    shogi::runtime::MatchLimits limits;
    limits.max_engine_attempts_per_turn = config.max_engine_attempts_per_turn;
    limits.max_plies = config.max_plies;
    limits.max_match_duration = config.max_match_duration;
    limits.automatic_impasse_rule = config.automatic_impasse_rule;
    limits.mutual_impasse_enabled = config.mutual_impasse_enabled;
    limits.mutual_impasse_policy = config.mutual_impasse_policy;
    limits.black_time_control = config.time_control;
    limits.white_time_control = config.time_control;
    return limits;
}

std::string serialize_league_config(const LeagueConfig& config) {
    const auto limit = [](const std::optional<std::uint32_t>& value) {
        return value ? std::to_string(*value) : std::string("unlimited");
    };
    std::string text(kSchema);
    text += "\nprofile=" + profile_name(config.profile);
    text += "\nmax_engine_attempts_per_turn=" + limit(config.max_engine_attempts_per_turn);
    text += "\nmax_plies=" + limit(config.max_plies);
    text += "\nmax_match_duration_ms=";
    text += config.max_match_duration ? std::to_string(config.max_match_duration->count()) : "unlimited";
    text += "\nautomatic_impasse_rule=";
    text += config.automatic_impasse_rule == AutomaticImpasseRule::Disabled ? "disabled" : "jsa_500_moves";
    text += "\nmutual_impasse=";
    text += config.mutual_impasse_enabled ? "enabled" : "disabled";
    text += "\nmutual_impasse_policy=" + impasse_policy_name(config.mutual_impasse_policy);
    text += "\ntime_control=";
    text += config.time_control ? std::to_string(config.time_control->main_time.count()) + "+" +
                                      std::to_string(config.time_control->byoyomi.count())
                                : "none";
    text += "\n";
    return text;
}

LeagueConfig parse_league_config(std::string_view text) {
    std::map<std::string, std::string, std::less<>> values;
    bool first = true;
    while (!text.empty()) {
        const std::size_t newline = text.find('\n');
        std::string_view line = text.substr(0, newline);
        text.remove_prefix(newline == std::string_view::npos ? text.size() : newline + 1);
        if (!line.empty() && line.back() == '\r')
            line.remove_suffix(1);
        if (first) {
            if (line != kSchema)
                throw std::invalid_argument("unsupported league config schema");
            first = false;
            continue;
        }
        if (line.empty() || line.front() == '#')
            continue;
        const std::size_t equal = line.find('=');
        if (equal == std::string_view::npos || !values.emplace(line.substr(0, equal), line.substr(equal + 1)).second)
            throw std::invalid_argument("invalid or duplicate league config line");
    }

    // 取り出した項目は消し、最後に残った項目を未知として拒否する
    const auto take = [&values](std::string_view key) {
        const auto found = values.find(key);
        if (found == values.end())
            throw std::invalid_argument("missing league config key: " + std::string(key));
        std::string value = found->second;
        values.erase(found);
        return value;
    };

    LeagueConfig config;
    const std::string profile = take("profile");
    if (profile == "data_generation")
        config.profile = LeagueProfile::DataGeneration;
    else if (profile == "benchmark")
        config.profile = LeagueProfile::Benchmark;
    else if (profile != "official")
        throw std::invalid_argument("unknown league profile");
    config.max_engine_attempts_per_turn = parse_limit(take("max_engine_attempts_per_turn"));
    config.max_plies = parse_limit(take("max_plies"));
    if (const auto duration = parse_limit(take("max_match_duration_ms")))
        config.max_match_duration = std::chrono::milliseconds{*duration};

    const std::string rule = take("automatic_impasse_rule");
    if (rule == "disabled")
        config.automatic_impasse_rule = AutomaticImpasseRule::Disabled;
    else if (rule != "jsa_500_moves")
        throw std::invalid_argument("unknown automatic_impasse_rule");

    const std::string mutual = take("mutual_impasse");
    if (mutual != "enabled" && mutual != "disabled")
        throw std::invalid_argument("mutual_impasse must be enabled or disabled");
    config.mutual_impasse_enabled = mutual == "enabled";

    const std::string policy = take("mutual_impasse_policy");
    if (policy == "tournament_27_point_replay_tie")
        config.mutual_impasse_policy = MutualImpassePolicy::Tournament27PointReplayTie;
    else if (policy == "tournament_27_point_white_wins_tie")
        config.mutual_impasse_policy = MutualImpassePolicy::Tournament27PointWhiteWinsTie;
    else if (policy != "jsa_24_point")
        throw std::invalid_argument("unknown mutual_impasse_policy");

    const std::string time = take("time_control");
    if (time != "none") {
        const std::size_t plus = time.find('+');
        if (plus == std::string::npos)
            throw std::invalid_argument("time_control must be none or <main_ms>+<byoyomi_ms>");
        const std::string_view view = time;
        config.time_control =
            shogi::runtime::PlayerTimeControl{std::chrono::milliseconds{parse_number(view.substr(0, plus))},
                                              std::chrono::milliseconds{parse_number(view.substr(plus + 1))}};
    }
    if (!values.empty())
        throw std::invalid_argument("unknown league config key: " + values.begin()->first);
    return config;
}

} // namespace kadoka::league
