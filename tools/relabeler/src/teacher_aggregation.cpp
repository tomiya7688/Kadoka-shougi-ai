#include "kadoka/relabel/teacher_aggregation.hpp"

#include "kadoka/usi.hpp"

#include <algorithm>
#include <cmath>
#include <map>
#include <set>
#include <stdexcept>
#include <string>
#include <tuple>
#include <utility>

namespace kadoka::relabel {
namespace {

// {
//   責務: [kMateKeyBase: 詰みの順位キーを評価値の範囲の外に置く（仮の値（#563））],
//   補足: [勝つ詰みは (base - 手数)、負ける詰みは (-base + 手数) になる]
// }
constexpr double kMateKeyBase = 1000000.0;

// {
//   責務: [kWdlSumTolerance: WDLの和が1であることを確かめる許容誤差を与える],
//   補足: [浮動小数点の丸め誤差だけを許す]
// }
constexpr double kWdlSumTolerance = 1e-9;

// {
//   責務: [score_key: 尺度内で高いほど良い順位キーを求める],
//   処理: [
//     1: cpは評価値をそのまま使う,
//     2: mateは勝つ詰みを短い順、負ける詰みを長い順になるキーへ変換する,
//     3: wdlは勝ち確率から負け確率を引いた値を使う
//   ],
//   引数: [value: 検証済みの評価値],
//   戻り値: [同一尺度内で比較できる順位キー],
//   副作用: [なし],
//   エラー: [なし（検証済みの値のみ渡すこと）]
// }
double score_key(const TeacherScoreValue& value) {
    if (const auto* centipawn = std::get_if<CentipawnValue>(&value))
        return static_cast<double>(centipawn->value);
    if (const auto* mate = std::get_if<MateValue>(&value)) {
        if (mate->plies > 0)
            return kMateKeyBase - static_cast<double>(mate->plies);
        return -kMateKeyBase - static_cast<double>(mate->plies);
    }
    const auto& wdl = std::get<WdlValue>(value);
    return wdl.win - wdl.loss;
}

// {
//   責務: [validate_value: 評価値が教師の尺度と一致し、値の範囲が正しいか確かめる],
//   処理: [1: 尺度と variant の型が一致するか確かめる] [2: 尺度ごとの値域を確かめる],
//   引数: [scale: 教師の尺度] [value: 検査する評価値],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [契約違反は std::invalid_argument で通知する]
// }
void validate_value(const TeacherScale scale, const TeacherScoreValue& value) {
    switch (scale) {
    case TeacherScale::centipawn: {
        if (!std::holds_alternative<CentipawnValue>(value))
            throw std::invalid_argument("centipawn teacher requires a centipawn value");
        return;
    }
    case TeacherScale::mate: {
        const auto* mate = std::get_if<MateValue>(&value);
        if (mate == nullptr)
            throw std::invalid_argument("mate teacher requires a mate value");
        if (mate->plies == 0 || mate->plies >= kMaxMatePlies || mate->plies <= -kMaxMatePlies)
            throw std::invalid_argument("mate plies must be nonzero and within the supported range");
        return;
    }
    case TeacherScale::wdl: {
        const auto* wdl = std::get_if<WdlValue>(&value);
        if (wdl == nullptr)
            throw std::invalid_argument("wdl teacher requires a wdl value");
        const bool in_range = std::isfinite(wdl->win) && std::isfinite(wdl->draw) && std::isfinite(wdl->loss) &&
                              wdl->win >= 0.0 && wdl->draw >= 0.0 && wdl->loss >= 0.0 && wdl->win <= 1.0 &&
                              wdl->draw <= 1.0 && wdl->loss <= 1.0;
        if (!in_range || std::abs(wdl->win + wdl->draw + wdl->loss - 1.0) > kWdlSumTolerance)
            throw std::invalid_argument("wdl probabilities must be finite, within [0,1], and sum to 1");
        return;
    }
    }
    throw std::invalid_argument("unknown teacher scale");
}

// {
//   責務: [validate_teachers: 教師と候補の契約違反を評価開始前に検出する],
//   処理: [
//     1: 教師IDの空と重複を確かめる,
//     2: 候補手の空と重複を確かめる,
//     3: completedだけが評価値を持ち、その値が尺度と一致することを確かめる,
//     4: 教師全体の失敗は評価済み候補を持たないことを確かめる
//   ],
//   引数: [teachers: 検査する教師判定一覧],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [契約違反は std::invalid_argument で通知する]
// }
void validate_teachers(const std::vector<TeacherJudgement>& teachers) {
    std::set<std::string> teacher_ids;
    for (const TeacherJudgement& teacher : teachers) {
        if (teacher.teacher_id.empty())
            throw std::invalid_argument("teacher ID is required");
        if (!teacher_ids.insert(teacher.teacher_id).second)
            throw std::invalid_argument("teacher IDs must be unique");

        std::set<std::string> move_ids;
        for (const TeacherCandidate& candidate : teacher.candidates) {
            if (candidate.move_usi.empty())
                throw std::invalid_argument("candidate move is required");
            if (!move_ids.insert(candidate.move_usi).second)
                throw std::invalid_argument("candidate moves must be unique within a teacher");
            if (candidate.state == CandidateState::completed) {
                if (!candidate.value.has_value())
                    throw std::invalid_argument("completed candidate requires a score value");
                validate_value(teacher.scale, *candidate.value);
                if (teacher.teacher_failed)
                    throw std::invalid_argument("failed teacher cannot have completed candidates");
            } else if (candidate.value.has_value()) {
                throw std::invalid_argument("only completed candidates may carry a score value");
            }
        }
    }
}

// {
//   責務: [TeacherRanking: 教師1人分の順位とregretを保持する],
//   フィールド: [
//     teacher: 元の教師判定（教師ID順に並べたもの）,
//     keys: 評価済み候補のキー（候補の添字順）,
//     best: 評価済み候補の最大キー（評価済みが無ければ未定義）,
//     usable: 教師全体が失敗せず評価済み候補を1つ以上持つか
//   ]
// }
struct TeacherRanking {
    const TeacherJudgement* teacher = nullptr;
    std::vector<std::optional<double>> keys;
    double best = 0.0;
    bool usable = false;
};

// {
//   責務: [rank_teacher: 1教師の候補を尺度内のキーで順位付けする],
//   処理: [1: 評価済み候補のキーを求める] [2: 最大キーを求める] [3: 評価済みの組ごとにキーを比べる],
//   引数: [teacher: 検証済みの教師判定],
//   戻り値: [教師内の順位付けの結果],
//   副作用: [なし],
//   エラー: [なし（検証済みの入力のみ渡すこと）]
// }
TeacherRanking rank_teacher(const TeacherJudgement& teacher) {
    TeacherRanking ranking;
    ranking.teacher = &teacher;
    ranking.keys.reserve(teacher.candidates.size());
    bool has_completed = false;
    for (const TeacherCandidate& candidate : teacher.candidates) {
        if (candidate.state == CandidateState::completed) {
            const double key = score_key(*candidate.value);
            ranking.keys.emplace_back(key);
            if (!has_completed || key > ranking.best)
                ranking.best = key;
            has_completed = true;
        } else {
            ranking.keys.emplace_back(std::nullopt);
        }
    }
    ranking.usable = !teacher.teacher_failed && has_completed;
    return ranking;
}

} // namespace

// {
//   責務: [aggregate_teacher_candidates: 尺度を混ぜずに教師内順位・regret・合意度を集約する],
//   処理: [
//     1: 教師と候補の入力を検証する,
//     2: 教師ID順に並べ替えて入力順に依存しないようにする,
//     3: 教師ごとに尺度内のキーで順位と regret を求める,
//     4: 尺度と候補手ごとに評価済み・欠損・失敗を数えて集約する,
//     5: 評価済みtop候補の一致を組ごとに数える
//   ],
//   引数: [teachers: 教師ごとの候補集合（尺度は教師ごとに1つ）],
//   戻り値: [集約結果（入力の順番を変えても同じ内容）],
//   副作用: [なし],
//   エラー: [入力の契約違反は std::invalid_argument で失敗する]
// }
TeacherAggregation aggregate_teacher_candidates(const std::vector<TeacherJudgement>& teachers) {
    validate_teachers(teachers);

    std::vector<const TeacherJudgement*> sorted_teachers;
    sorted_teachers.reserve(teachers.size());
    for (const TeacherJudgement& teacher : teachers)
        sorted_teachers.push_back(&teacher);
    std::sort(
        sorted_teachers.begin(), sorted_teachers.end(),
        [](const TeacherJudgement* lhs, const TeacherJudgement* rhs) { return lhs->teacher_id < rhs->teacher_id; });

    TeacherAggregation aggregation;
    std::vector<TeacherRanking> rankings;
    rankings.reserve(sorted_teachers.size());

    for (const TeacherJudgement* teacher : sorted_teachers) {
        TeacherRanking ranking = rank_teacher(*teacher);
        // 候補の順序は move_usi 順に揃え、入力順への依存をなくす。
        std::vector<std::size_t> order(teacher->candidates.size());
        for (std::size_t i = 0; i < order.size(); ++i)
            order[i] = i;
        std::sort(order.begin(), order.end(), [teacher](std::size_t lhs, std::size_t rhs) {
            return teacher->candidates[lhs].move_usi < teacher->candidates[rhs].move_usi;
        });

        for (const std::size_t index : order) {
            const TeacherCandidate& candidate = teacher->candidates[index];
            TeacherCandidateReport report;
            report.teacher_id = teacher->teacher_id;
            report.move_usi = candidate.move_usi;
            report.scale = teacher->scale;
            report.state = candidate.state;
            if (candidate.state == CandidateState::completed) {
                const double key = *ranking.keys[index];
                std::uint32_t rank = 1;
                for (const auto& other : ranking.keys) {
                    if (other.has_value() && *other > key)
                        ++rank;
                }
                report.rank = rank;
                report.regret = ranking.best - key;
            }
            aggregation.candidates.push_back(std::move(report));
        }
        rankings.push_back(std::move(ranking));
    }

    // 尺度と候補手ごとに、評価済み・欠損・失敗を分けて数える。
    std::map<std::pair<std::uint8_t, std::string>, ScaleRegretSummary> summaries;
    for (const TeacherJudgement* teacher : sorted_teachers) {
        for (const TeacherCandidate& candidate : teacher->candidates) {
            const auto key = std::make_pair(static_cast<std::uint8_t>(teacher->scale), candidate.move_usi);
            ScaleRegretSummary& summary = summaries[key];
            summary.scale = teacher->scale;
            summary.move_usi = candidate.move_usi;
        }
    }
    for (auto& entry : summaries) {
        ScaleRegretSummary& summary = entry.second;
        std::vector<double> regrets;
        for (std::size_t t = 0; t < sorted_teachers.size(); ++t) {
            const TeacherJudgement& teacher = *sorted_teachers[t];
            if (teacher.scale != summary.scale)
                continue;
            if (teacher.teacher_failed) {
                ++summary.failed_teachers;
                continue;
            }
            const auto found = std::find_if(
                teacher.candidates.begin(), teacher.candidates.end(),
                [&summary](const TeacherCandidate& candidate) { return candidate.move_usi == summary.move_usi; });
            if (found == teacher.candidates.end() || found->state == CandidateState::missing) {
                ++summary.missing_teachers;
            } else if (found->state == CandidateState::failed) {
                ++summary.failed_teachers;
            } else {
                ++summary.completed_teachers;
                const auto index = static_cast<std::size_t>(found - teacher.candidates.begin());
                regrets.push_back(rankings[t].best - *rankings[t].keys[index]);
            }
        }
        if (!regrets.empty()) {
            double total = 0.0;
            for (const double regret : regrets) {
                total += regret;
                summary.max_regret = summary.max_regret.has_value() ? std::max(*summary.max_regret, regret) : regret;
            }
            summary.mean_regret = total / static_cast<double>(regrets.size());
        }
        aggregation.scale_summaries.push_back(summary);
    }

    // 合意度: 両方が評価済みで top 候補を持つ組だけを比べる。
    std::vector<std::set<std::string>> tops(rankings.size());
    for (std::size_t t = 0; t < rankings.size(); ++t) {
        if (!rankings[t].usable)
            continue;
        const TeacherJudgement& teacher = *rankings[t].teacher;
        for (std::size_t i = 0; i < teacher.candidates.size(); ++i) {
            if (rankings[t].keys[i].has_value() && *rankings[t].keys[i] == rankings[t].best)
                tops[t].insert(teacher.candidates[i].move_usi);
        }
    }
    TeacherAgreement& agreement = aggregation.agreement;
    const std::size_t count = rankings.size();
    agreement.total_pairs = count * (count > 0 ? count - 1 : 0) / 2;
    for (std::size_t a = 0; a < count; ++a) {
        for (std::size_t b = a + 1; b < count; ++b) {
            if (!rankings[a].usable || !rankings[b].usable) {
                ++agreement.excluded_pairs;
                continue;
            }
            ++agreement.comparable_pairs;
            const bool intersects = std::any_of(tops[a].begin(), tops[a].end(), [&tops, b](const std::string& move) {
                return tops[b].count(move) > 0;
            });
            if (intersects)
                ++agreement.agreeing_pairs;
        }
    }
    if (agreement.comparable_pairs > 0) {
        agreement.rate =
            static_cast<double>(agreement.agreeing_pairs) / static_cast<double>(agreement.comparable_pairs);
    }

    return aggregation;
}

// {
//   責務: [make_judgement_from_relabel: 既存RelabelEvaluationを1候補のcp教師判定に変換する],
//   処理: [
//     1: completedなら best_move をUSIにし、評価値を centipawn として候補にする,
//     2: failedなら教師全体を失敗として扱う（候補は作らない）
//   ],
//   引数: [evaluation: 既存の再評価結果],
//   戻り値: [teacher: 変換した教師判定],
//   副作用: [なし],
//   エラー: [completedでsearch_resultが無い場合は std::invalid_argument]
// }
TeacherJudgement make_judgement_from_relabel(const RelabelEvaluation& evaluation) {
    TeacherJudgement teacher;
    teacher.teacher_id = evaluation.participant.value;
    teacher.scale = TeacherScale::centipawn;
    if (evaluation.status == RelabelEvaluationStatus::failed) {
        teacher.teacher_failed = true;
        return teacher;
    }
    if (!evaluation.search_result.has_value())
        throw std::invalid_argument("completed relabel evaluation requires a search result");

    TeacherCandidate candidate;
    candidate.move_usi = shogi::move_to_usi(evaluation.search_result->best_move);
    candidate.state = CandidateState::completed;
    candidate.value = CentipawnValue{evaluation.search_result->score_cp};
    teacher.candidates.push_back(std::move(candidate));
    return teacher;
}

} // namespace kadoka::relabel
