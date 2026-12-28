#include "kadoka/relabel/candidate_bundle.hpp"

#include "kadoka/runtime/player_api.hpp"

#include <algorithm>
#include <cstdlib>
#include <map>
#include <set>
#include <stdexcept>

namespace kadoka::relabel {
namespace {

constexpr std::uint32_t max_wdl_count = 1'000'000;

// {
//   "責務": "score_tier: 勝ちの詰み、通常評価、負けの詰みの順の区分を返す",
//   "引数": {"score": "評価値"},
//   "戻り値": "0 が最良の区分"
// }
int score_tier(const TeacherScore& score) {
    if (const auto* mate = std::get_if<MateScore>(&score))
        return mate->plies > 0 ? 0 : 2;
    return 1;
}

// {
//   "責務": "better: 同じ教師の 2 つの評価値で左が厳密に良いかを判定する",
//   "引数": {"left": "左の評価値", "right": "右の評価値"},
//   "戻り値": "左が良ければ true",
//   "補足": "詰みは勝ちなら短いほど、負けなら長いほど良い。WDL は期待得点を整数の交差乗算で比べる"
// }
bool better(const TeacherScore& left, const TeacherScore& right) {
    const int left_tier = score_tier(left);
    const int right_tier = score_tier(right);
    if (left_tier != right_tier)
        return left_tier < right_tier;
    if (const auto* mate = std::get_if<MateScore>(&left)) {
        const std::int32_t other = std::get<MateScore>(right).plies;
        // 勝ちも負けも、符号付き手数が小さいほど良い (負けは -10 が -2 より良い)。
        return mate->plies < other;
    }
    if (const auto* cp = std::get_if<CpScore>(&left))
        return cp->cp > std::get<CpScore>(right).cp;
    const auto& a = std::get<WdlScore>(left);
    const auto& b = std::get<WdlScore>(right);
    const std::uint64_t a_total = std::uint64_t{a.win} + a.draw + a.loss;
    const std::uint64_t b_total = std::uint64_t{b.win} + b.draw + b.loss;
    return (2 * std::uint64_t{a.win} + a.draw) * b_total > (2 * std::uint64_t{b.win} + b.draw) * a_total;
}

// {
//   "責務": "expected_score: WDL の期待得点を 0 から 1 で返す",
//   "引数": {"wdl": "検証済みの度数"},
//   "戻り値": "(勝ち + 引き分けの半分) / 合計"
// }
double expected_score(const WdlScore& wdl) {
    return (wdl.win + 0.5 * wdl.draw) / (static_cast<double>(wdl.win) + wdl.draw + wdl.loss);
}

// {
//   "責務": "validate_observation: 1 教師の入力の契約違反を拒否する",
//   "引数": {"observation": "教師の入力"},
//   "エラー": "違反は std::invalid_argument"
// }
void validate_observation(const TeacherObservation& observation) {
    if (observation.teacher_id.empty())
        throw std::invalid_argument("teacher ID is required");
    if (observation.status != TeacherStatus::completed && !observation.candidates.empty())
        throw std::invalid_argument("missing or failed teacher must not carry candidates");
    std::set<std::string> moves;
    std::size_t wdl_count = 0;
    for (const TeacherCandidate& candidate : observation.candidates) {
        if (candidate.move_usi.empty() || !moves.insert(candidate.move_usi).second)
            throw std::invalid_argument("candidate moves must be non-empty and unique");
        if (const auto* mate = std::get_if<MateScore>(&candidate.score); mate != nullptr && mate->plies == 0)
            throw std::invalid_argument("mate plies must not be zero");
        if (const auto* wdl = std::get_if<WdlScore>(&candidate.score)) {
            ++wdl_count;
            if (wdl->win > max_wdl_count || wdl->draw > max_wdl_count || wdl->loss > max_wdl_count ||
                (wdl->win == 0 && wdl->draw == 0 && wdl->loss == 0))
                throw std::invalid_argument("WDL counts are out of range");
        }
    }
    if (wdl_count != 0 && wdl_count != observation.candidates.size())
        throw std::invalid_argument("WDL cannot be mixed with cp or mate within one teacher");
}

// {
//   "責務": "rank_teacher: 1 教師の候補に順位と尺度別 regret を付ける",
//   "処理": ["良い順、同点は着手順に並べる", "同点に同順位を付ける", "尺度ごとの最善との差を求める"],
//   "引数": {"observation": "検証済みの入力"},
//   "戻り値": "順位付け結果"
// }
TeacherRanking rank_teacher(const TeacherObservation& observation) {
    TeacherRanking ranking{observation.teacher_id, observation.status, {}, observation.error};
    if (ranking.status == TeacherStatus::completed && observation.candidates.empty())
        ranking.status = TeacherStatus::missing;

    for (const TeacherCandidate& candidate : observation.candidates)
        ranking.candidates.push_back({.move_usi = candidate.move_usi, .score = candidate.score});
    std::sort(ranking.candidates.begin(), ranking.candidates.end(), [](const auto& a, const auto& b) {
        if (better(a.score, b.score))
            return true;
        if (better(b.score, a.score))
            return false;
        return a.move_usi < b.move_usi;
    });

    // 並べ替え済みなので、各尺度で最初に現れた候補がその尺度の最善になる。
    std::optional<std::int64_t> best_cp;
    std::optional<std::int64_t> best_win_mate;
    std::optional<std::int64_t> longest_loss_mate;
    std::optional<double> best_wdl;
    for (std::size_t index = 0; index < ranking.candidates.size(); ++index) {
        RankedCandidate& item = ranking.candidates[index];
        const bool tied = index > 0 && !better(ranking.candidates[index - 1].score, item.score);
        item.rank = tied ? ranking.candidates[index - 1].rank : index + 1;
        if (const auto* cp = std::get_if<CpScore>(&item.score)) {
            if (!best_cp)
                best_cp = cp->cp;
            item.cp_regret = *best_cp - cp->cp;
        } else if (const auto* mate = std::get_if<MateScore>(&item.score)) {
            const std::int64_t plies = std::llabs(static_cast<long long>(mate->plies));
            if (mate->plies > 0) {
                if (!best_win_mate)
                    best_win_mate = plies;
                item.mate_ply_regret = plies - *best_win_mate;
            } else {
                if (!longest_loss_mate)
                    longest_loss_mate = plies;
                item.mate_ply_regret = *longest_loss_mate - plies;
            }
        } else {
            const double value = expected_score(std::get<WdlScore>(item.score));
            if (!best_wdl)
                best_wdl = value;
            item.wdl_regret = std::max(0.0, *best_wdl - value);
        }
    }
    return ranking;
}

} // namespace

// {
//   "責務": "build_candidate_bundle: 教師候補手を順位で集約し欠損を監査する",
//   "処理": ["検証と順位付けを行い教師 ID 順に並べる", "着手ごとの内訳を数える", "欠損と合意度をまとめる"],
//   "引数": {"observations": "教師ごとの入力"},
//   "戻り値": "CandidateBundle",
//   "エラー": "契約違反は std::invalid_argument"
// }
CandidateBundle build_candidate_bundle(std::span<const TeacherObservation> observations) {
    if (observations.empty())
        throw std::invalid_argument("at least one teacher observation is required");

    CandidateBundle bundle;
    std::set<std::string> ids;
    for (const TeacherObservation& observation : observations) {
        validate_observation(observation);
        if (!ids.insert(observation.teacher_id).second)
            throw std::invalid_argument("teacher IDs must be unique");
        bundle.teachers.push_back(rank_teacher(observation));
    }
    std::sort(bundle.teachers.begin(), bundle.teachers.end(),
              [](const auto& a, const auto& b) { return a.teacher_id < b.teacher_id; });

    std::map<std::string, MoveSupport> moves;
    BundleAudit& audit = bundle.audit;
    audit.teachers = bundle.teachers.size();
    for (const TeacherRanking& teacher : bundle.teachers) {
        audit.completed_teachers += teacher.status == TeacherStatus::completed;
        audit.missing_teachers += teacher.status == TeacherStatus::missing;
        audit.failed_teachers += teacher.status == TeacherStatus::failed;
        for (const RankedCandidate& candidate : teacher.candidates) {
            MoveSupport& support = moves[candidate.move_usi];
            support.move_usi = candidate.move_usi;
            ++support.rated;
            support.top_support += candidate.rank == 1;
        }
    }

    TopAgreement& agreement = bundle.agreement;
    agreement.ranking_teachers = audit.completed_teachers;
    for (auto& [move, support] : moves) {
        support.unrated = audit.completed_teachers - support.rated;
        support.missing = audit.missing_teachers;
        support.failed = audit.failed_teachers;
        audit.rated_cells += support.rated;
        audit.unrated_cells += support.unrated;
        audit.missing_cells += support.missing;
        audit.failed_cells += support.failed;
        if (support.top_support > agreement.supporters) {
            agreement.supporters = support.top_support;
            agreement.moves.clear();
        }
        if (support.top_support != 0 && support.top_support == agreement.supporters)
            agreement.moves.push_back(move);
        bundle.moves.push_back(support);
    }
    return bundle;
}

// {
//   "責務": "observations_from_record: 再評価記録を集約の入力へ変換する",
//   "処理": ["状態を対応付ける", "着手を返した評価だけを cp の候補にする"],
//   "引数": {"record": "再評価の記録"},
//   "戻り値": "教師ごとの入力"
// }
std::vector<TeacherObservation> observations_from_record(const RelabelRecord& record) {
    using shogi::runtime::TurnStatus;
    std::vector<TeacherObservation> observations;
    observations.reserve(record.evaluations.size());
    for (const RelabelEvaluation& evaluation : record.evaluations) {
        TeacherObservation observation{
            .teacher_id = evaluation.participant.value,
            .status = TeacherStatus::missing,
            .candidates = {},
            .error = evaluation.error,
        };
        if (evaluation.turn_status != TurnStatus::NoLegalMoves) {
            if (evaluation.status == RelabelEvaluationStatus::failed) {
                observation.status = TeacherStatus::failed;
            } else if (evaluation.turn_status == TurnStatus::MoveApplied && evaluation.search_result) {
                observation.status = TeacherStatus::completed;
                observation.candidates.push_back({shogi::runtime::move_to_usi(evaluation.search_result->best_move),
                                                  CpScore{evaluation.search_result->score_cp}});
            }
        }
        observations.push_back(std::move(observation));
    }
    return observations;
}

} // namespace kadoka::relabel
