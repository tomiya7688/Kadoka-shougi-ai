#include "kadoka/league/match_scheduler.hpp"

#include <algorithm>
#include <cstdint>
#include <iomanip>
#include <iterator>
#include <limits>
#include <locale>
#include <random>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace kadoka::league {
namespace {

// {
//   責務: [random_below: 一様な64-bit乱数から偏りのない範囲内indexを選ぶ]
//   引数: [generator: seed付き乱数生成器] [upper_bound: 選択範囲の上限]
//   戻り値: [0以上upper_bound未満のindex]
// }
std::uint64_t random_below(std::mt19937_64& generator, std::uint64_t upper_bound) {
    if (upper_bound == 0)
        throw std::invalid_argument("random range must not be empty");
    const std::uint64_t threshold = (std::uint64_t{0} - upper_bound) % upper_bound;
    while (true) {
        const std::uint64_t value = generator();
        if (value >= threshold)
            return value % upper_bound;
    }
}

// {
//   責務: [shuffle_matches: mt19937_64と固定Fisher-Yates手順で対局順を再現可能に並べ替える]
//   引数: [matches: 並べ替える対局一覧] [generator: seed付き乱数生成器]
// }
void shuffle_matches(std::vector<MatchConfig>& matches, std::mt19937_64& generator) {
    for (std::size_t remaining = matches.size(); remaining > 1; --remaining) {
        const std::size_t selected = static_cast<std::size_t>(random_below(generator, remaining));
        std::swap(matches[remaining - 1], matches[selected]);
    }
}

// {
//   責務: [format_match_id: schedule内の連番から8桁以上のゼロ埋めmatch IDを作る]
//   引数: [index: 1始まりのmatch番号]
//   戻り値: [match-と8桁以上のゼロ埋め番号からなるID]
// }
std::string format_match_id(std::size_t index) {
    std::ostringstream output;
    output.imbue(std::locale::classic());
    output << "match-";
    output.width(8);
    output.fill('0');
    output << index;
    return output.str();
}

// {
//   責務: [make_match: IDとseed付与前の参加者・時間設定付き対局設定を作る]
//   引数: [black: 先手参加者] [white: 後手参加者]
//   戻り値: [呼び出し元が連番IDとseedを後付けする対局設定]
// }
MatchConfig make_match(const best::Participant& black, const best::Participant& white) {
    return {"", black.id, white.id, black.time_control_config_hash, white.time_control_config_hash};
}

} // namespace

// {
//   責務: [create_schedule: Registryから先後バランス済みの総当たり対局カードを生成する]
//   引数: [registry: 対局候補の参加者Registry] [options: 方式とseed]
//   戻り値: [各組合せを先後入替えで含む決定論的な対局設定一覧]
// }
std::vector<MatchConfig> create_schedule(const best::ParticipantRegistry& registry, const SchedulerOptions& options) {
    if (options.mode != ScheduleMode::round_robin && options.mode != ScheduleMode::random)
        throw std::invalid_argument("unsupported schedule mode");
    const auto& participants = registry.participants();
    if (participants.size() < 2)
        throw std::invalid_argument("at least two participants are required");

    const std::string limit_policy_text = describe_match_limit_policy(options.limits);
    const std::string limit_policy_hash = match_limit_policy_hash(options.limits);
    std::vector<MatchConfig> matches;
    const std::size_t participant_count = participants.size();
    if (participant_count > std::numeric_limits<std::size_t>::max() / (participant_count - 1))
        throw std::length_error("participant count is too large for a complete schedule");
    matches.reserve(participant_count * (participant_count - 1));
    for (auto first = participants.begin(); first != participants.end(); ++first) {
        for (auto second = std::next(first); second != participants.end(); ++second) {
            matches.push_back(make_match(first->second, second->second));
            matches.push_back(make_match(second->second, first->second));
        }
    }

    std::mt19937_64 generator(options.seed);
    if (options.mode == ScheduleMode::random)
        shuffle_matches(matches, generator);
    for (std::size_t index = 0; index < matches.size(); ++index) {
        matches[index].match_id = format_match_id(index + 1);
        matches[index].seed = generator();
        matches[index].limit_policy_text = limit_policy_text;
        matches[index].limit_policy_hash = limit_policy_hash;
    }
    return matches;
}

// {
//   責務: [official_match_limit_policy: 公式リーグの管理上の上限を返す（手数・再試行・実行時間は無制限、500手規則は有効）]
//   戻り値: [公式リーグ既定のMatchLimitPolicy（#548）]
//   補足: [無制限を既定にするのは、長期戦のAIを管理上の上限で打ち切って評価を歪めないため（#548）]
// }
MatchLimitPolicy official_match_limit_policy() {
    return MatchLimitPolicy{};
}

// {
//   責務: [benchmark_match_limit_policy: 従来の安全上限を明示したbenchmark用の方針を返す]
//   戻り値: [手数512、1手番3回、実行時間無制限、500手規則有効のMatchLimitPolicy（#548）]
//   補足: [runtime の従来の既定値と同じ有限値を明示し、既存の benchmark 安全設定との互換を保つ（#548）]
// }
MatchLimitPolicy benchmark_match_limit_policy() {
    MatchLimitPolicy policy;
    policy.max_plies = 512;
    policy.max_engine_attempts_per_turn = 3;
    return policy;
}

// {
//   責務: [describe_match_limit_policy: 管理上の上限を保存できる正規化文字列にする]
//   処理: [1: 空の上限は unlimited、有限値は整数で書く（実行時間はミリ秒）] [2: 500手規則は enabled または disabled で書く]
//   引数: [policy: 記録する管理上の上限]
//   戻り値: [schema league_match_limit_policy.v1 を含む JSON 風の正規化文字列]
//   補足: [同じ実効値からは常に同じ文字列になる。0 は unlimited と区別して書く（#548）]
// }
std::string describe_match_limit_policy(const MatchLimitPolicy& policy) {
    const auto text = [](const auto& value) -> std::string {
        if (!value)
            return "unlimited";
        return std::to_string(*value);
    };
    std::ostringstream output;
    output.imbue(std::locale::classic());
    output << "{\"schema\":\"league_match_limit_policy.v1\""
           << ",\"max_plies\":\"" << text(policy.max_plies) << "\""
           << ",\"max_engine_attempts_per_turn\":\"" << text(policy.max_engine_attempts_per_turn) << "\""
           << ",\"admin_time_limit_ms\":\"" << text(policy.admin_time_limit_ms) << "\""
           << ",\"jsa500_moves_rule\":\"" << (policy.jsa500_moves_rule ? "enabled" : "disabled") << "\"}";
    return output.str();
}

// {
//   責務: [match_limit_policy_hash: 正規化文字列から管理上の上限の識別子を作る]
//   処理: [1: describe_match_limit_policy の結果をFNV-1a 64bitで畳み込む] [2: fnv1a64:と16桁の16進数で返す]
//   引数: [policy: 識別子を作る管理上の上限]
//   戻り値: [fnv1a64:<16桁の16進数>]
//   補足: [識別のための値であり、暗号学的な改ざん検出ではない（#548）]
// }
std::string match_limit_policy_hash(const MatchLimitPolicy& policy) {
    constexpr std::uint64_t offset_basis = 14695981039346656037ULL;
    constexpr std::uint64_t prime = 1099511628211ULL;
    std::uint64_t hash = offset_basis;
    for (const unsigned char byte : describe_match_limit_policy(policy)) {
        hash ^= byte;
        hash *= prime;
    }
    std::ostringstream output;
    output.imbue(std::locale::classic());
    output << "fnv1a64:" << std::hex << std::setfill('0') << std::setw(16) << hash;
    return output.str();
}

} // namespace kadoka::league
