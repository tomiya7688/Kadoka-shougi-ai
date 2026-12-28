#include "kadoka/merry_slime/evidence_fusion.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <map>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <vector>

namespace kadoka::merry_slime {
namespace {

// {
//   責務: [NormalizedEvidence: 検査を通った証拠を、手番側の視点へ揃えた形で保持する],
//   フィールド: [index: 入力 evidences 内の位置] [kind: 揃え後の評価種別] [score: 揃え後の評価値]
//              [depth: 完了した探索深さ] [family: 相関する系統] [proof: 検証済み・厳密・証明能力ありの主張（無ければNone）]
// }
struct NormalizedEvidence {
    std::size_t index = 0;
    ScoreKind kind = ScoreKind::Estimate;
    double score = 0.0;
    int depth = 0;
    std::string family;
    ProofClaim proof = ProofClaim::None;
};

// {
//   責務: [validate_experts: 専門AIの宣言を検査し、識別子から宣言への対応表を作る],
//   処理: [1: 識別子・系統・版・出自が空でないか確かめる] [2: 費用が0以上の有限値か確かめる] [3: 取消に応じるか確かめる] [4: 識別子の重複が無いか確かめる] [5: 対応表を作る],
//   引数: [experts: 専門AIの宣言列],
//   戻り値: [table: 識別子から宣言への対応表],
//   副作用: [なし],
//   エラー: [不正な宣言（空の識別子・取消不可を含む）が含まれる場合 invalid_argument]
// }
std::unordered_map<std::string, const ExpertSpec*> validate_experts(std::span<const ExpertSpec> experts) {
    std::unordered_map<std::string, const ExpertSpec*> table;
    for (const ExpertSpec& spec : experts) {
        if (spec.id.empty() || spec.family.empty() || spec.version.empty() || spec.provenance.empty())
            throw std::invalid_argument("expert id, family, version and provenance must not be empty");
        if (!std::isfinite(spec.cost_ms) || spec.cost_ms < 0.0)
            throw std::invalid_argument("expert cost_ms must be finite and non-negative");
        // 外部からの取消に応じない専門AIは、資源上限を守れないため登録させない。
        if (!spec.cancellable)
            throw std::invalid_argument("expert must be cancellable");
        if (!table.emplace(spec.id, &spec).second)
            throw std::invalid_argument("expert id must be unique");
    }
    return table;
}

// {
//   責務: [build_move_index: 合法手から、手の文字列と入力順の位置の対応表を作る],
//   処理: [1: 空の手を拒否する] [2: 重複する手を拒否する] [3: 対応表を作る],
//   引数: [legal_moves: 合法手のUSI列],
//   戻り値: [index: 手の文字列から入力順の位置への対応表],
//   副作用: [なし],
//   エラー: [空の手または重複する手が含まれる場合 invalid_argument]
// }
std::unordered_map<std::string, std::size_t> build_move_index(std::span<const std::string> legal_moves) {
    std::unordered_map<std::string, std::size_t> index;
    for (std::size_t i = 0; i < legal_moves.size(); ++i) {
        if (legal_moves[i].empty())
            throw std::invalid_argument("legal move must not be empty");
        if (!index.emplace(legal_moves[i], i).second)
            throw std::invalid_argument("legal moves must be unique");
    }
    return index;
}

// {
//   責務: [flip_kind: 相手視点の評価種別を手番側の視点へ変換する（下界と上界の向きを入れ替える）],
//   処理: [1: 下界なら上界にする] [2: 上界なら下界にする] [3: 点推定はそのまま返す],
//   引数: [kind: 変換前の評価種別],
//   戻り値: [kind: 変換後の評価種別],
//   副作用: [なし],
//   エラー: [なし]
// }
ScoreKind flip_kind(const ScoreKind kind) {
    if (kind == ScoreKind::LowerBound)
        return ScoreKind::UpperBound;
    if (kind == ScoreKind::UpperBound)
        return ScoreKind::LowerBound;
    return kind;
}

// {
//   責務: [flip_claim: 相手視点の証明主張を手番側の視点へ変換する],
//   処理: [1: 勝ちは負けにする] [2: 負けは勝ちにする] [3: 主張なしはそのまま返す],
//   引数: [claim: 変換前の証明主張],
//   戻り値: [claim: 変換後の証明主張],
//   副作用: [なし],
//   エラー: [なし]
// }
ProofClaim flip_claim(const ProofClaim claim) {
    if (claim == ProofClaim::Win)
        return ProofClaim::Loss;
    if (claim == ProofClaim::Loss)
        return ProofClaim::Win;
    return claim;
}

// {
//   責務: [candidate_rank: 候補手の区分と値を比べ、有利な方が true を返す],
//   処理: [1: 区分が大きい方を優先する] [2: 区分が同じなら値が大きい方を優先する] [3: 同点なら false],
//   引数: [lhs: 比べる候補の評価] [rhs: 比べる候補の評価],
//   戻り値: [better: lhs が rhs より有利ならtrue],
//   副作用: [なし],
//   エラー: [なし]
// }
bool candidate_rank(const MoveAssessment& lhs, const MoveAssessment& rhs) {
    if (lhs.candidate_class != rhs.candidate_class)
        return static_cast<int>(lhs.candidate_class) > static_cast<int>(rhs.candidate_class);
    return lhs.value > rhs.value;
}

// {
//   責務: [assess_move: 1つの合法手について、検査済みの証拠から区分・値・証明矛盾を決める],
//   処理: [1: 検証済みの勝ちと負けを集計し、両方あれば矛盾として証明を無効にする]
//         [2: 同系統の点推定は深さが最大の1票にまとめ、点推定の平均を求める]
//         [3: 点推定が無ければ下界の最大、上界の最小を使う] [4: 区分を決める],
//   引数: [move: 評価する合法手] [evidences: この手に対する検査済みの証拠]
//   戻り値: [assessment: 候補手の統合結果],
//   副作用: [なし],
//   エラー: [なし]
// }
MoveAssessment assess_move(const std::string& move, const std::vector<NormalizedEvidence>& evidences) {
    MoveAssessment assessment;
    assessment.move_usi = move;
    assessment.used_evidence_count = evidences.size();

    bool proven_win = false;
    bool proven_loss = false;
    double win_value = -std::numeric_limits<double>::infinity();
    for (const NormalizedEvidence& e : evidences) {
        if (e.proof == ProofClaim::Win) {
            proven_win = true;
            win_value = std::max(win_value, e.score);
        } else if (e.proof == ProofClaim::Loss) {
            proven_loss = true;
        }
    }
    // 検証済みの勝ちと負けが同じ手にある時は、どちらの証明も信用しない（矛盾）。
    if (proven_win && proven_loss) {
        assessment.proof_conflict = true;
        proven_win = false;
        proven_loss = false;
    }

    // 同じ系統の点推定は深さが最大の1票にまとめる（相関した教師の重複投票を避ける）。
    std::map<std::string, const NormalizedEvidence*> best_by_family;
    double lower_max = -std::numeric_limits<double>::infinity();
    double upper_min = std::numeric_limits<double>::infinity();
    bool has_lower = false;
    bool has_upper = false;
    for (const NormalizedEvidence& e : evidences) {
        if (e.kind == ScoreKind::Exact || e.kind == ScoreKind::Estimate) {
            const auto found = best_by_family.find(e.family);
            if (found == best_by_family.end() || e.depth > found->second->depth)
                best_by_family[e.family] = &e;
        } else if (e.kind == ScoreKind::LowerBound) {
            has_lower = true;
            lower_max = std::max(lower_max, e.score);
        } else if (e.kind == ScoreKind::UpperBound) {
            has_upper = true;
            upper_min = std::min(upper_min, e.score);
        }
    }

    double point_sum = 0.0;
    for (const auto& entry : best_by_family)
        point_sum += entry.second->score;
    const bool has_point = !best_by_family.empty();
    const double point_mean = has_point ? point_sum / static_cast<double>(best_by_family.size()) : 0.0;

    if (proven_win) {
        assessment.candidate_class = CandidateClass::ProvenWin;
        assessment.value = win_value;
    } else if (proven_loss) {
        assessment.candidate_class = CandidateClass::ProvenLoss;
        assessment.value = point_mean;
    } else if (has_point) {
        assessment.candidate_class = CandidateClass::Point;
        assessment.value = point_mean;
    } else if (has_lower) {
        assessment.candidate_class = CandidateClass::LowerBoundOnly;
        assessment.value = lower_max;
    } else if (has_upper) {
        assessment.candidate_class = CandidateClass::UpperBoundOnly;
        assessment.value = upper_min;
    } else {
        assessment.candidate_class = CandidateClass::NoEvidence;
        assessment.value = 0.0;
    }
    return assessment;
}

} // namespace

FusionDecision fuse_root_evidence(std::span<const std::string> legal_moves, std::span<const ExpertSpec> experts,
                                  std::span<const RootEvidence> evidences, const FusionPolicy& policy) {
    const auto expert_table = validate_experts(experts);
    const auto move_index = build_move_index(legal_moves);

    FusionDecision decision;
    if (legal_moves.empty()) {
        decision.reason = DecisionReason::NoLegalMove;
        return decision;
    }

    // 合法手ごとに、検査を通った証拠を集める。
    std::vector<std::vector<NormalizedEvidence>> per_move(legal_moves.size());
    for (std::size_t i = 0; i < evidences.size(); ++i) {
        const RootEvidence& raw = evidences[i];
        const auto spec_found = expert_table.find(raw.expert_id);
        if (spec_found == expert_table.end()) {
            decision.rejected.push_back({i, RejectReason::UnknownExpert});
            continue;
        }
        const auto move_found = move_index.find(raw.move_usi);
        if (move_found == move_index.end()) {
            decision.rejected.push_back({i, RejectReason::IllegalMove});
            continue;
        }
        if (raw.status != EvidenceStatus::Completed) {
            decision.rejected.push_back({i, RejectReason::NotCompleted});
            continue;
        }
        if (raw.scale != policy.reference_scale) {
            decision.rejected.push_back({i, RejectReason::ScaleMismatch});
            continue;
        }
        if (!std::isfinite(raw.score)) {
            decision.rejected.push_back({i, RejectReason::NonFiniteScore});
            continue;
        }
        if (raw.completed_depth < 0)
            throw std::invalid_argument("completed_depth must be non-negative");
        if (!std::isfinite(raw.elapsed_ms) || raw.elapsed_ms < 0.0)
            throw std::invalid_argument("elapsed_ms must be finite and non-negative");
        // 読み筋は根の候補手から始まる必要がある（別の手の読み筋を根の証拠として扱わないため）。
        if (!raw.pv.empty() && raw.pv.front() != raw.move_usi)
            throw std::invalid_argument("pv must start with move_usi");
        for (const std::string& pv_move : raw.pv) {
            if (pv_move.empty())
                throw std::invalid_argument("pv must not contain empty moves");
        }

        // 相手視点の値は符号と境界の向きを反転し、手番側へ揃える。
        const bool flip = raw.perspective == Perspective::Opponent;
        NormalizedEvidence normalized;
        normalized.index = i;
        normalized.kind = flip ? flip_kind(raw.kind) : raw.kind;
        normalized.score = flip ? -raw.score : raw.score;
        normalized.depth = raw.completed_depth;
        normalized.family = spec_found->second->family;
        // 証明は検証済み・厳密値・証明能力のある専門AIの主張だけを認める（反証された勝利は評価値として残す）。
        const ProofClaim claim = flip ? flip_claim(raw.claim) : raw.claim;
        if (raw.check == ProofCheck::Verified && raw.kind == ScoreKind::Exact && spec_found->second->supports_proof)
            normalized.proof = claim;
        per_move[move_found->second].push_back(normalized);
    }

    // 合法手ごとに統合し、候補の評価を作る。
    decision.assessments.reserve(legal_moves.size());
    for (std::size_t i = 0; i < legal_moves.size(); ++i)
        decision.assessments.push_back(assess_move(legal_moves[i], per_move[i]));

    // 区分と値で最良の手を選ぶ。同点は入力順で先の手を選ぶ（決定的な選択）。
    std::size_t best = 0;
    for (std::size_t i = 1; i < decision.assessments.size(); ++i) {
        if (candidate_rank(decision.assessments[i], decision.assessments[best]))
            best = i;
    }

    decision.move_usi = legal_moves[best];
    switch (decision.assessments[best].candidate_class) {
    case CandidateClass::ProvenWin:
        decision.reason = DecisionReason::ProvenWin;
        break;
    case CandidateClass::ProvenLoss:
        decision.reason = DecisionReason::ProvenLossOnly;
        break;
    case CandidateClass::NoEvidence:
        decision.reason = DecisionReason::LegalFallback;
        break;
    default:
        decision.reason = DecisionReason::BestEvidence;
        break;
    }
    return decision;
}

} // namespace kadoka::merry_slime
