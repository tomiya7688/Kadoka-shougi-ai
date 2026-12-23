#include "kadoka/league/league_roles.hpp"

#include <algorithm>
#include <cmath>
#include <iterator>
#include <random>
#include <set>
#include <stdexcept>
#include <utility>

namespace kadoka::league {
namespace {

/*
{
  "責務": "is_valid_probability: 得点率として扱える値か判定する",
  "引数": "value: 判定する値",
  "戻り値": "0以上1以下の有限値ならtrue"
}
*/
bool is_valid_probability(double value) {
    return std::isfinite(value) && value >= 0.0 && value <= 1.0;
}

/*
{
  "責務": "is_valid_non_negative: 指数や仮想対局数として使える値か判定する",
  "引数": "value: 判定する値",
  "戻り値": "0以上の有限値ならtrue"
}
*/
bool is_valid_non_negative(double value) {
    return std::isfinite(value) && value >= 0.0;
}

/*
{
  "責務": "next_unit_interval: seedから決定論的に [0, 1) の値を取り出す",
  "引数": "generator: 乱数生成器",
  "戻り値": "64-bit出力を2^64で割った値。処理系依存の分布関数を使わない"
}
*/
double next_unit_interval(std::mt19937_64& generator) {
    constexpr double two_to_the_64 = 18446744073709551616.0;
    return static_cast<double>(generator()) / two_to_the_64;
}

} // namespace

/*
{
  "責務": "MatchupRecord::games: 対局数の合計を返す",
  "戻り値": "wins + draws + losses"
}
*/
std::uint64_t MatchupRecord::games() const noexcept {
    return wins + draws + losses;
}

/*
{
  "責務": "MatchupMatrix::record: 1局の結果を対象個体と相手の双方の成績へ反映する",
  "引数": {
    "subject": "結果の対象となる個体",
    "opponent": "対局相手",
    "outcome": "subject視点の結果"
  },
  "例外": "同一個体の対局は std::invalid_argument を送出する"
}
*/
void MatchupMatrix::record(const best::ParticipantId& subject, const best::ParticipantId& opponent, Outcome outcome) {
    if (subject == opponent)
        throw std::invalid_argument("self matchup is not recorded");

    MatchupRecord& subject_record = records_[{subject.value, opponent.value}];
    MatchupRecord& opponent_record = records_[{opponent.value, subject.value}];
    switch (outcome) {
    case Outcome::win:
        ++subject_record.wins;
        ++opponent_record.losses;
        break;
    case Outcome::draw:
        ++subject_record.draws;
        ++opponent_record.draws;
        break;
    case Outcome::loss:
        ++subject_record.losses;
        ++opponent_record.wins;
        break;
    }
}

/*
{
  "責務": "MatchupMatrix::record_of: 組の成績を返す",
  "引数": {
    "subject": "成績を調べる個体",
    "opponent": "相手の個体"
  },
  "戻り値": "対局が無ければ全て0のMatchupRecord"
}
*/
MatchupRecord MatchupMatrix::record_of(const best::ParticipantId& subject, const best::ParticipantId& opponent) const {
    const auto found = records_.find({subject.value, opponent.value});
    return found == records_.end() ? MatchupRecord{} : found->second;
}

/*
{
  "責務": "MatchupMatrix::expected_score: 事前値で平滑化した得点率を返す",
  "引数": {
    "subject": "得点率を求める個体",
    "opponent": "相手の個体",
    "prior_games": "事前に加える仮想対局数"
  },
  "処理": "引き分けを0.5点とし (points + 0.5 * prior_games) / (games + prior_games) を計算する",
  "戻り値": "得点率。対局が無く prior_games が0なら0.5",
  "例外": "prior_games が負または非有限なら std::invalid_argument を送出する"
}
*/
double MatchupMatrix::expected_score(const best::ParticipantId& subject, const best::ParticipantId& opponent,
                                     double prior_games) const {
    if (!is_valid_non_negative(prior_games))
        throw std::invalid_argument("prior_games must be a finite non-negative value");

    const MatchupRecord record = record_of(subject, opponent);
    const double games = static_cast<double>(record.games());
    const double points = static_cast<double>(record.wins) + 0.5 * static_cast<double>(record.draws);
    const double denominator = games + prior_games;
    if (denominator == 0.0)
        return 0.5;
    return (points + 0.5 * prior_games) / denominator;
}

/*
{
  "責務": "to_string: 役割を安定したID文字列へ変換する",
  "引数": "role: 変換する役割",
  "戻り値": "main、main_exploiter、league_exploiter のいずれか",
  "例外": "未定義の値は std::invalid_argument を送出する"
}
*/
std::string_view to_string(LeagueRole role) {
    switch (role) {
    case LeagueRole::main:
        return "main";
    case LeagueRole::main_exploiter:
        return "main_exploiter";
    case LeagueRole::league_exploiter:
        return "league_exploiter";
    }
    throw std::invalid_argument("unknown league role");
}

/*
{
  "責務": "pfsp_weight: PFSP の抽選重み (1 - 得点率)^p を求める",
  "引数": {
    "expected_score": "自分の相手に対する得点率",
    "exponent": "重みの指数p"
  },
  "戻り値": "(1 - expected_score) の exponent 乗。exponent が0なら1",
  "例外": "得点率が0から1の範囲外、または指数が負・非有限なら std::invalid_argument を送出する"
}
*/
double pfsp_weight(double expected_score, double exponent) {
    if (!is_valid_probability(expected_score))
        throw std::invalid_argument("expected_score must be within [0, 1]");
    if (!is_valid_non_negative(exponent))
        throw std::invalid_argument("exponent must be a finite non-negative value");
    if (exponent == 0.0)
        return 1.0;
    return std::pow(1.0 - expected_score, exponent);
}

/*
{
  "責務": "select_pfsp_opponent: PFSP の重みで候補から対戦相手を1つ選ぶ",
  "引数": {
    "self": "対戦相手を選ぶ個体",
    "candidates": "候補の個体一覧（self を含んではならず、重複も不可）",
    "matrix": "対局成績",
    "options": "指数とseed"
  },
  "処理": "候補ごとに重み (1 - 得点率)^p の累積和を作り、乱数の位置で選ぶ。全重みが0なら一様に選ぶ",
  "戻り値": "選んだ個体",
  "例外": "候補が空、重複を含む、または self を含む場合は std::invalid_argument を送出する"
}
*/
best::ParticipantId select_pfsp_opponent(const best::ParticipantId& self,
                                         const std::vector<best::ParticipantId>& candidates,
                                         const MatchupMatrix& matrix, const PfspOptions& options) {
    if (candidates.empty())
        throw std::invalid_argument("candidates must not be empty");

    std::set<std::string> seen;
    std::vector<double> weights;
    std::vector<double> cumulative;
    weights.reserve(candidates.size());
    cumulative.reserve(candidates.size());
    double total = 0.0;
    for (const best::ParticipantId& candidate : candidates) {
        if (candidate == self)
            throw std::invalid_argument("candidates must not include self");
        if (!seen.insert(candidate.value).second)
            throw std::invalid_argument("candidates must be unique");
        const double weight = pfsp_weight(matrix.expected_score(self, candidate, 0.0), options.exponent);
        weights.push_back(weight);
        total += weight;
        cumulative.push_back(total);
    }

    std::mt19937_64 generator(options.seed);
    const double draw = next_unit_interval(generator);
    if (total == 0.0) {
        const auto index = static_cast<std::size_t>(draw * static_cast<double>(candidates.size()));
        return candidates[std::min(index, candidates.size() - 1)];
    }

    const double target = draw * total;
    const auto found = std::upper_bound(cumulative.begin(), cumulative.end(), target);
    if (found != cumulative.end())
        return candidates[static_cast<std::size_t>(std::distance(cumulative.begin(), found))];

    // 丸め誤差で target が total に達した場合は、正の重みを持つ最後の候補を返す。
    for (std::size_t index = weights.size(); index-- > 0;) {
        if (weights[index] > 0.0)
            return candidates[index];
    }
    return candidates.back();
}

/*
{
  "責務": "select_opponent_for_role: 役割ごとの相手選択規則を適用する",
  "引数": {
    "role": "対戦相手を選ぶ個体の役割",
    "self": "対戦相手を選ぶ個体",
    "main": "現在のMainの個体",
    "pool": "リーグの全個体（selfを含んでよい）",
    "matrix": "対局成績",
    "options": "PFSPの指数とseed"
  },
  "処理": "main_exploiter は main を返す。それ以外は self を除いた pool から PFSP で選ぶ",
  "戻り値": "選んだ相手",
  "例外": "main_exploiter で self が main と同一、main が pool に無い場合、または候補が空の場合は std::invalid_argument を送出する"
}
*/
best::ParticipantId select_opponent_for_role(LeagueRole role, const best::ParticipantId& self,
                                             const best::ParticipantId& main,
                                             const std::vector<best::ParticipantId>& pool, const MatchupMatrix& matrix,
                                             const PfspOptions& options) {
    if (role == LeagueRole::main_exploiter) {
        if (self == main)
            throw std::invalid_argument("main exploiter must not target itself");
        if (std::find(pool.begin(), pool.end(), main) == pool.end())
            throw std::invalid_argument("main must be included in pool");
        return main;
    }

    std::vector<best::ParticipantId> candidates;
    candidates.reserve(pool.size());
    for (const best::ParticipantId& participant : pool) {
        if (!(participant == self))
            candidates.push_back(participant);
    }
    return select_pfsp_opponent(self, candidates, matrix, options);
}

/*
{
  "責務": "assign_roles: rating の高い順に役割の人数上限まで個体へ割り当てる",
  "引数": {
    "candidates": "割り当て対象の個体と rating",
    "quota": "役割ごとの人数"
  },
  "処理": "rating 降順、同点はID昇順で並べ、先頭から Main、Main Exploiter、League Exploiter の順に割り当てる",
  "戻り値": "割り当て結果。上限を超えた個体は含めない",
  "例外": "候補数が quota の合計より少ない場合、またはIDが重複する場合は std::invalid_argument を送出する"
}
*/
std::vector<RoleAssignment> assign_roles(const std::vector<RatedParticipant>& candidates, const RoleQuota& quota) {
    const std::size_t required = quota.main + quota.main_exploiter + quota.league_exploiter;
    if (candidates.size() < required)
        throw std::invalid_argument("candidates are fewer than the role quota");

    std::set<std::string> seen;
    for (const RatedParticipant& candidate : candidates) {
        if (!seen.insert(candidate.id.value).second)
            throw std::invalid_argument("candidate IDs must be unique");
    }

    std::vector<RatedParticipant> ranked = candidates;
    std::stable_sort(ranked.begin(), ranked.end(), [](const RatedParticipant& left, const RatedParticipant& right) {
        if (left.rating != right.rating)
            return left.rating > right.rating;
        return left.id.value < right.id.value;
    });

    std::vector<RoleAssignment> assignments;
    assignments.reserve(required);
    std::size_t cursor = 0;
    const auto take = [&](std::size_t count, LeagueRole role) {
        for (std::size_t index = 0; index < count; ++index, ++cursor)
            assignments.push_back({ranked[cursor].id, role});
    };
    take(quota.main, LeagueRole::main);
    take(quota.main_exploiter, LeagueRole::main_exploiter);
    take(quota.league_exploiter, LeagueRole::league_exploiter);
    return assignments;
}

/*
{
  "責務": "should_reset_exploiter: 現在のMainに対する成績から Exploiter の作り直しを判定する",
  "引数": {
    "record_vs_target": "Exploiterが現在のMainに対して得た成績",
    "policy": "判定条件"
  },
  "処理": "対局数が min_games 以上で、引き分けを0.5点とした得点率が reset_threshold 未満なら作り直す",
  "戻り値": "作り直すならtrue",
  "例外": "reset_threshold が0から1の範囲外なら std::invalid_argument を送出する"
}
*/
bool should_reset_exploiter(const MatchupRecord& record_vs_target, const ExploiterResetPolicy& policy) {
    if (!is_valid_probability(policy.reset_threshold))
        throw std::invalid_argument("reset_threshold must be within [0, 1]");
    if (record_vs_target.games() < policy.min_games)
        return false;
    const double points =
        static_cast<double>(record_vs_target.wins) + 0.5 * static_cast<double>(record_vs_target.draws);
    const double score = points / static_cast<double>(record_vs_target.games());
    return score < policy.reset_threshold;
}

} // namespace kadoka::league
