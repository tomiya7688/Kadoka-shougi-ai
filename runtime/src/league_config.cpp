#include "kadoka/runtime/league_config.hpp"

#include <charconv>
#include <chrono>
#include <fstream>
#include <map>
#include <sstream>
#include <stdexcept>
#include <utility>

namespace kadoka::shogi::runtime {
namespace {

constexpr std::string_view kSchema = "kadoka.league_config.v1";
constexpr std::string_view kUnlimited = "unlimited";

/* {
  "責務": {"parse_number": "非負の十進整数を全体一致で読む"},
  "処理": ["1: 符号や余分な文字があれば失敗にする"],
  "引数": {"value": "読む文字列"},
  "戻り値": {"number": "読んだ値"},
  "副作用": [],
  "エラー": {"std::invalid_argument": "整数でない、または範囲外の時"},
  "補足": []
} */
template <typename T> T parse_number(std::string_view value) {
    T number{};
    const auto [end, error] = std::from_chars(value.data(), value.data() + value.size(), number);
    if (value.empty() || value.front() == '-' || error != std::errc{} || end != value.data() + value.size()) {
        throw std::invalid_argument("league config: invalid number");
    }
    return number;
}

/* {
  "責務": {"parse_limit": "unlimited または整数の上限を読む"},
  "処理": ["1: unlimited は空にする", "2: それ以外は整数として読む"],
  "引数": {"value": "読む文字列"},
  "戻り値": {"limit": "任意の上限"},
  "副作用": [],
  "エラー": {"std::invalid_argument": "不正な値の時"},
  "補足": ["0 は無制限にしない"]
} */
std::optional<std::uint32_t> parse_limit(std::string_view value) {
    if (value == kUnlimited) {
        return std::nullopt;
    }
    return parse_number<std::uint32_t>(value);
}

/* {
  "責務": {"parse_time_control": "none または main_ms:byoyomi_ms を読む"},
  "処理": ["1: none は時計なし", "2: コロンで分けて2つの整数を読む"],
  "引数": {"value": "読む文字列"},
  "戻り値": {"control": "任意の持ち時間"},
  "副作用": [],
  "エラー": {"std::invalid_argument": "不正な値の時"},
  "補足": []
} */
std::optional<PlayerTimeControl> parse_time_control(std::string_view value) {
    if (value == "none") {
        return std::nullopt;
    }
    const std::size_t colon = value.find(':');
    if (colon == std::string_view::npos) {
        throw std::invalid_argument("league config: invalid time control");
    }
    return PlayerTimeControl{std::chrono::milliseconds(parse_number<std::int64_t>(value.substr(0, colon))),
                             std::chrono::milliseconds(parse_number<std::int64_t>(value.substr(colon + 1)))};
}

/* {
  "責務": {"limit_value": "任意の上限を設定ファイルの値にする"},
  "処理": ["1: 空なら unlimited、値があれば整数にする"],
  "引数": {"value": "任意の上限"},
  "戻り値": {"text": "値の文字列"},
  "副作用": [],
  "エラー": {},
  "補足": []
} */
std::string limit_value(const std::optional<std::uint32_t>& value) {
    return value.has_value() ? std::to_string(*value) : std::string(kUnlimited);
}

/* {
  "責務": {"time_value": "任意の持ち時間を設定ファイルの値にする"},
  "処理": ["1: 空なら none、値があれば main_ms:byoyomi_ms にする"],
  "引数": {"control": "任意の持ち時間"},
  "戻り値": {"text": "値の文字列"},
  "副作用": [],
  "エラー": {},
  "補足": []
} */
std::string time_value(const std::optional<PlayerTimeControl>& control) {
    if (!control.has_value()) {
        return "none";
    }
    return std::to_string(control->main_time.count()) + ":" + std::to_string(control->byoyomi.count());
}

constexpr std::pair<LeagueProfile, std::string_view> kProfiles[] = {{LeagueProfile::Official, "official"},
                                                                    {LeagueProfile::DataGeneration, "data_generation"},
                                                                    {LeagueProfile::Benchmark, "benchmark"}};
constexpr std::pair<AutomaticImpasseRule, std::string_view> kRules[] = {
    {AutomaticImpasseRule::Disabled, "disabled"}, {AutomaticImpasseRule::Jsa500Moves, "jsa_500_moves"}};
constexpr std::pair<MutualImpassePolicy, std::string_view> kPolicies[] = {
    {MutualImpassePolicy::Jsa24Point, "jsa_24_point"},
    {MutualImpassePolicy::Tournament27PointReplayTie, "tournament_27_point_replay_tie"},
    {MutualImpassePolicy::Tournament27PointWhiteWinsTie, "tournament_27_point_white_wins_tie"}};
constexpr std::pair<bool, std::string_view> kSwitches[] = {{true, "enabled"}, {false, "disabled"}};

/* {
  "責務": {"name_of": "列挙値を対応表の名前にする"},
  "処理": ["1: 対応表を順に探す"],
  "引数": {"table": "値と名前の対応表", "value": "探す値"},
  "戻り値": {"name": "名前"},
  "副作用": [],
  "エラー": {"std::invalid_argument": "表に無い値の時"},
  "補足": []
} */
template <typename T, std::size_t N> std::string name_of(const std::pair<T, std::string_view> (&table)[N], T value) {
    for (const auto& [candidate, name] : table) {
        if (candidate == value) {
            return std::string(name);
        }
    }
    throw std::invalid_argument("league config: unknown enum value");
}

/* {
  "責務": {"value_of": "名前を対応表の列挙値にする"},
  "処理": ["1: 対応表を順に探す"],
  "引数": {"table": "値と名前の対応表", "text": "探す名前"},
  "戻り値": {"value": "列挙値"},
  "副作用": [],
  "エラー": {"std::invalid_argument": "表に無い名前の時"},
  "補足": []
} */
template <typename T, std::size_t N>
T value_of(const std::pair<T, std::string_view> (&table)[N], std::string_view text) {
    for (const auto& [value, name] : table) {
        if (name == text) {
            return value;
        }
    }
    throw std::invalid_argument("league config: unknown name");
}

} // namespace

MatchLimits LeagueConfig::to_match_limits(const SearchLimits& black_search, const SearchLimits& white_search,
                                          std::function<bool()> cancel) const {
    MatchLimits limits = rules;
    limits.black_search = black_search;
    limits.white_search = white_search;
    limits.cancel_requested = std::move(cancel);
    return limits;
}

LeagueConfig make_league_config(LeagueProfile profile) {
    LeagueConfig config;
    config.profile = profile;
    if (profile == LeagueProfile::Official) {
        config.rules.max_plies = std::nullopt;
        config.rules.max_engine_attempts_per_turn = std::nullopt;
    }
    return config;
}

std::string serialize_league_config(const LeagueConfig& config) {
    const MatchLimits& rules = config.rules;
    std::string text = "schema=" + std::string(kSchema) + "\n";
    text += "profile=" + name_of(kProfiles, config.profile) + "\n";
    text += "max_plies=" + limit_value(rules.max_plies) + "\n";
    text += "max_engine_attempts_per_turn=" + limit_value(rules.max_engine_attempts_per_turn) + "\n";
    text += "automatic_impasse_rule=" + name_of(kRules, rules.automatic_impasse_rule) + "\n";
    text += "mutual_impasse_agreement=" + name_of(kSwitches, rules.mutual_impasse_agreement_enabled) + "\n";
    text += "mutual_impasse_policy=" + name_of(kPolicies, rules.mutual_impasse_policy) + "\n";
    text += "black_time_control=" + time_value(rules.black_time_control) + "\n";
    text += "white_time_control=" + time_value(rules.white_time_control) + "\n";
    text += "max_match_duration_ms=";
    text += rules.max_match_duration.has_value() ? std::to_string(rules.max_match_duration->count())
                                                 : std::string(kUnlimited);
    text += "\n";
    return text;
}

LeagueConfig parse_league_config(std::string_view text) {
    std::map<std::string, std::string, std::less<>> fields;
    std::istringstream input{std::string(text)};
    for (std::string line; std::getline(input, line);) {
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }
        if (line.empty() || line.front() == '#') {
            continue;
        }
        const std::size_t separator = line.find('=');
        if (separator == std::string::npos ||
            !fields.emplace(line.substr(0, separator), line.substr(separator + 1)).second) {
            throw std::invalid_argument("league config: malformed or duplicate line");
        }
    }
    const auto take = [&fields](std::string_view key) {
        const auto found = fields.find(key);
        if (found == fields.end()) {
            throw std::invalid_argument("league config: missing key " + std::string(key));
        }
        std::string value = found->second;
        fields.erase(found);
        return value;
    };

    if (take("schema") != kSchema) {
        throw std::invalid_argument("league config: unsupported schema");
    }
    LeagueConfig config;
    config.profile = value_of(kProfiles, take("profile"));
    MatchLimits& rules = config.rules;
    rules.max_plies = parse_limit(take("max_plies"));
    rules.max_engine_attempts_per_turn = parse_limit(take("max_engine_attempts_per_turn"));
    rules.automatic_impasse_rule = value_of(kRules, take("automatic_impasse_rule"));
    rules.mutual_impasse_agreement_enabled = value_of(kSwitches, take("mutual_impasse_agreement"));
    rules.mutual_impasse_policy = value_of(kPolicies, take("mutual_impasse_policy"));
    rules.black_time_control = parse_time_control(take("black_time_control"));
    rules.white_time_control = parse_time_control(take("white_time_control"));
    const std::string duration = take("max_match_duration_ms");
    if (duration != kUnlimited) {
        rules.max_match_duration = std::chrono::milliseconds(parse_number<std::int64_t>(duration));
    }
    if (!fields.empty()) {
        throw std::invalid_argument("league config: unknown key " + fields.begin()->first);
    }
    return config;
}

LeagueConfig load_league_config(const std::string& path) {
    std::ifstream file(path, std::ios::binary);
    if (!file) {
        throw std::runtime_error("cannot open league config: " + path);
    }
    std::ostringstream content;
    content << file.rdbuf();
    return parse_league_config(content.str());
}

} // namespace kadoka::shogi::runtime
