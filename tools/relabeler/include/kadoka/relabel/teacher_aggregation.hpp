#pragma once

#include "kadoka/relabel/relabeler.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <variant>
#include <vector>

namespace kadoka::relabel {

// {
//   責務: [TeacherScale: 教師評価の尺度（cp・mate・WDL）を区別する],
//   値: [centipawn: 評価値（cp）, mate: 詰み手数, wdl: 勝敗確率]
// }
enum class TeacherScale : std::uint8_t { centipawn, mate, wdl };

// {
//   責務: [CentipawnValue: 手番側から見た評価値（cp）を保持する],
//   フィールド: [value: 高いほど手番側に有利な評価値]
// }
struct CentipawnValue {
    std::int32_t value = 0;
};

// {
//   責務: [MateValue: 詰み手数を保持する],
//   フィールド: [plies: 正は手番側が詰ませる手数、負は手番側が詰まされる手数、0は不可],
//   補足: [|plies| は kMaxMatePlies 未満。順位は「勝つ詰みは短い順、負ける詰みは長い順」]
// }
struct MateValue {
    std::int32_t plies = 0;
};

// {
//   責務: [WdlValue: 手番側から見た勝・分・負の確率を保持する],
//   フィールド: [win: 勝ち確率, draw: 引き分け確率, loss: 負け確率（各0以上1以下、和は1）],
//   補足: [尺度内の順位は win - loss で決める]
// }
struct WdlValue {
    double win = 0.0;
    double draw = 0.0;
    double loss = 0.0;
};

// {
//   責務: [TeacherScoreValue: 尺度ごとの評価値を1つの型で運ぶ],
//   補足: [尺度の異なる値どうしは比較・平均しない]
// }
using TeacherScoreValue = std::variant<CentipawnValue, MateValue, WdlValue>;

// {
//   責務: [CandidateState: 候補手の評価状態を区別する],
//   値: [completed: 評価済み, missing: 教師の候補集合に無い（未評価）, failed: 評価を試みて失敗した]
// }
enum class CandidateState : std::uint8_t { completed, missing, failed };

// {
//   責務: [TeacherCandidate: 1教師が1候補手に与えた評価状態を保持する],
//   フィールド: [
//     move_usi: 候補手のUSI文字列,
//     state: 評価状態,
//     value: completedの時だけ持つ評価値（尺度は教師の尺度と一致すること）
//   ]
// }
struct TeacherCandidate {
    std::string move_usi;
    CandidateState state = CandidateState::completed;
    std::optional<TeacherScoreValue> value;
};

// {
//   責務: [TeacherJudgement: 1教師の候補集合と尺度を保持する],
//   フィールド: [
//     teacher_id: 教師の安定ID（重複不可）,
//     scale: この教師の全候補が使う尺度,
//     teacher_failed: 教師の評価全体が失敗したか（trueなら候補は全てfailed扱い）,
//     candidates: 候補手の評価一覧（同一move_usiの重複不可）
//   ]
// }
struct TeacherJudgement {
    std::string teacher_id;
    TeacherScale scale = TeacherScale::centipawn;
    bool teacher_failed = false;
    std::vector<TeacherCandidate> candidates;
};

// {
//   責務: [TeacherCandidateReport: 教師ごとの候補手の順位と尺度内regretを保持する],
//   フィールド: [
//     teacher_id: 教師ID,
//     move_usi: 候補手,
//     scale: 尺度,
//     state: 評価状態（completed以外は rank と regret を持たない）,
//     rank: 教師内の順位（1始まり、同点は同順位の競争順位）,
//     regret: 教師内の最善との差（尺度内のキー差。mateは順位キー差）
//   ]
// }
struct TeacherCandidateReport {
    std::string teacher_id;
    std::string move_usi;
    TeacherScale scale = TeacherScale::centipawn;
    CandidateState state = CandidateState::completed;
    std::optional<std::uint32_t> rank;
    std::optional<double> regret;
};

// {
//   責務: [ScaleRegretSummary: 同一尺度内で候補手ごとのregretを集約する],
//   フィールド: [
//     scale: 尺度,
//     move_usi: 候補手,
//     completed_teachers: この尺度でこの候補を評価済みの教師数,
//     missing_teachers: 候補集合に無い、または候補を欠損した教師数,
//     failed_teachers: 教師全体または候補の評価が失敗した教師数,
//     mean_regret: 評価済み教師のregretの平均（評価済みが0ならnullopt）,
//     max_regret: 評価済み教師のregretの最大（評価済みが0ならnullopt）
//   ]
// }
struct ScaleRegretSummary {
    TeacherScale scale = TeacherScale::centipawn;
    std::string move_usi;
    std::size_t completed_teachers = 0;
    std::size_t missing_teachers = 0;
    std::size_t failed_teachers = 0;
    std::optional<double> mean_regret;
    std::optional<double> max_regret;
};

// {
//   責務: [TeacherAgreement: 教師のtop候補の一致度を、比較できた組だけで数える],
//   フィールド: [
//     total_pairs: 教師の組の総数,
//     comparable_pairs: 両方が評価済みtopを持つ組の数,
//     agreeing_pairs: 比較できた組のうちtop候補集合が交わる組の数,
//     excluded_pairs: 失敗または欠損で比較できない組の数,
//     rate: agreeing_pairs / comparable_pairs（比較できた組が0ならnullopt）
//   ]
// }
struct TeacherAgreement {
    std::size_t total_pairs = 0;
    std::size_t comparable_pairs = 0;
    std::size_t agreeing_pairs = 0;
    std::size_t excluded_pairs = 0;
    std::optional<double> rate;
};

// {
//   責務: [TeacherAggregation: 教師候補集合の集約結果を保持する],
//   フィールド: [
//     candidates: 教師ID・候補手順に並んだ教師ごとの報告,
//     scale_summaries: 尺度・候補手順に並んだ尺度別の集約,
//     agreement: 教師間のtop候補の合意度
//   ]
// }
struct TeacherAggregation {
    std::vector<TeacherCandidateReport> candidates;
    std::vector<ScaleRegretSummary> scale_summaries;
    TeacherAgreement agreement;
};

// {
//   責務: [kMaxMatePlies: 詰み手数の絶対値の上限（順位キーの範囲を保つ）（仮の値（#563））],
//   補足: [MateValue の plies は |plies| < kMaxMatePlies でなければならない]
// }
inline constexpr std::int32_t kMaxMatePlies = 1000000;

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
[[nodiscard]] TeacherAggregation aggregate_teacher_candidates(const std::vector<TeacherJudgement>& teachers);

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
[[nodiscard]] TeacherJudgement make_judgement_from_relabel(const RelabelEvaluation& evaluation);

} // namespace kadoka::relabel
