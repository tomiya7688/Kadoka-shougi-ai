#pragma once

// {
//   責務: [賢者メリースライムの統括頭脳が使う、専門AIの根局面評価（RootEvidence）と専門AIの宣言（ExpertSpec）の型、および候補手ごとに証拠を選択・統合する純粋関数を提供する（Issue #443）],
//   依存: [標準ライブラリのみ],
//   補足: [接続先（個々の公式AIのadapter・探索時間の配分・randomizer）は未実装。本ヘッダーは入力の検証と統合規則だけを持つ]
// }

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace kadoka::merry_slime {

// {
//   責務: [ScoreScale: 評価値の尺度を表す。統合は基準尺度と一致する証拠だけを比較する],
//   補足: [尺度の異なる値を無条件に混ぜない（異尺度の混在を拒否するため）]
// }
enum class ScoreScale {
    CentiPawn,
    WinDrawLoss,
};

// {
//   責務: [ScoreKind: 評価値が点推定か境界かを表す。境界を点推定として扱わない],
//   補足: [Exact: 厳密値] [LowerBound: 真値以上] [UpperBound: 真値以下] [Estimate: 推定値]
// }
enum class ScoreKind {
    Exact,
    LowerBound,
    UpperBound,
    Estimate,
};

// {
//   責務: [Perspective: 評価値がどちらの手番の視点かを表す],
//   補足: [Opponent の値は統合時に符号と境界の向きを反転して手番側へ揃える]
// }
enum class Perspective {
    SideToMove,
    Opponent,
};

// {
//   責務: [ProofClaim: 専門AIが主張する証明結果（手番側から見た勝ち・負け）を表す]
// }
enum class ProofClaim {
    None,
    Win,
    Loss,
};

// {
//   責務: [ProofCheck: 証明主張の検証結果を表す。Verified のみを証明として優先する],
//   補足: [Refuted の主張は証明ではなく、評価値としてだけ扱う（反証された勝利は敗北と同義でないため）]
// }
enum class ProofCheck {
    Unchecked,
    Verified,
    Refuted,
};

// {
//   責務: [EvidenceStatus: 専門AIの実行が完了したかを表す。完了していない結果は統合に使わない],
//   補足: [TimedOut と Failed の結果は時間切れ・障害の印であり、評価値として読まない]
// }
enum class EvidenceStatus {
    Completed,
    TimedOut,
    Failed,
};

// {
//   責務: [ExpertSpec: 専門AIの宣言（識別子・系統・版・出自・証明能力・取消契約・費用）を保持する],
//   フィールド: [id: 専門AIの一意な識別子（空不可）] [family: 相関する教師の系統（空不可。同系統は1票にまとめる）]
//              [version: 設定・モデルの版（空不可）] [provenance: 出自（作者・配布元・学習データの由来の記述。空不可。Issue #443 の provenance 要求）]
//              [supports_proof: 証明主張を返せるか] [cancellable: 外部からの取消に応じるか]
//              [cost_ms: 1局面あたりの想定費用（ミリ秒、0以上の有限値。統合では使わず記録のみ）]
// }
struct ExpertSpec {
    std::string id;
    std::string family;
    std::string version;
    std::string provenance;
    bool supports_proof = false;
    bool cancellable = true;
    double cost_ms = 0.0;
};

// {
//   責務: [RootEvidence: 1つの専門AIが1つの根の候補手について返した評価の記録を保持する],
//   フィールド: [expert_id: 返した専門AIの識別子] [move_usi: 評価対象の候補手（USI形式）] [scale: 評価値の尺度]
//              [kind: 点推定か境界か] [perspective: 評価値の視点] [score: 評価値（有限値）]
//              [completed_depth: 完了した探索深さ（0以上）] [status: 実行の完了状態] [claim: 証明主張] [check: 証明主張の検証結果]
//              [pv: 読み筋（USI形式の手の列。空可。空でなければ先頭は move_usi と一致し、各要素は空不可）]
//              [nodes: 使ったノード数] [elapsed_ms: 使った時間（ミリ秒、0以上の有限値）]
// }
struct RootEvidence {
    std::string expert_id;
    std::string move_usi;
    ScoreScale scale = ScoreScale::CentiPawn;
    ScoreKind kind = ScoreKind::Estimate;
    Perspective perspective = Perspective::SideToMove;
    double score = 0.0;
    int completed_depth = 0;
    EvidenceStatus status = EvidenceStatus::Completed;
    ProofClaim claim = ProofClaim::None;
    ProofCheck check = ProofCheck::Unchecked;
    std::vector<std::string> pv;
    std::uint64_t nodes = 0;
    double elapsed_ms = 0.0;
};

// {
//   責務: [FusionPolicy: 統合時の基準尺度を保持する],
//   フィールド: [reference_scale: 比較に使う評価値の尺度。これと一致しない証拠は拒否する]
// }
struct FusionPolicy {
    ScoreScale reference_scale = ScoreScale::CentiPawn;
};

// {
//   責務: [CandidateClass: 候補手の統合上の順位区分を表す。大きいほど優先する],
//   補足: [ProvenLoss: 検証済みの負け（最下位）] [UpperBoundOnly: 上界のみ（証拠なしより悪い。上界は悲観的な情報のため）]
//          [NoEvidence: 証拠なし] [LowerBoundOnly: 下界のみ] [Point: 点推定（Exact/Estimate）] [ProvenWin: 検証済みの勝ち]
// }
enum class CandidateClass : int {
    ProvenLoss = -2,
    UpperBoundOnly = -1,
    NoEvidence = 0,
    LowerBoundOnly = 1,
    Point = 2,
    ProvenWin = 3,
};

// {
//   責務: [RejectReason: 証拠を統合から外した理由を表す],
//   補足: [UnknownExpert: 宣言されていない専門AI] [IllegalMove: 合法手でない候補] [NonFiniteScore: 評価値が有限でない]
//          [ScaleMismatch: 基準尺度と一致しない] [NotCompleted: 完了していない]
// }
enum class RejectReason {
    UnknownExpert,
    IllegalMove,
    NonFiniteScore,
    ScaleMismatch,
    NotCompleted,
};

// {
//   責務: [RejectedEvidence: 統合から外した証拠の位置と理由を保持する],
//   フィールド: [index: 入力 evidences 内の位置] [reason: 外した理由]
// }
struct RejectedEvidence {
    std::size_t index = 0;
    RejectReason reason = RejectReason::UnknownExpert;
};

// {
//   責務: [MoveAssessment: 1つの合法手の統合結果（区分・値・証明状態・使った証拠数）を保持する],
//   フィールド: [move_usi: 候補手] [candidate_class: 順位区分] [value: 手番側から見た評価値（区分内の比較に使う）]
//              [proof_conflict: 同じ手に勝ちと負けの検証済み証明が両方ある] [used_evidence_count: 統合に使った証拠数]
// }
struct MoveAssessment {
    std::string move_usi;
    CandidateClass candidate_class = CandidateClass::NoEvidence;
    double value = 0.0;
    bool proof_conflict = false;
    std::size_t used_evidence_count = 0;
};

// {
//   責務: [DecisionReason: 選ばれた手の理由を表す],
//   補足: [ProvenWin: 検証済みの勝ちを優先] [BestEvidence: 点推定・境界の中で最良] [ProvenLossOnly: 全候補が検証済みの負け]
//          [LegalFallback: 使える証拠がなく、証拠なしの合法手のうち入力順で先の手へ戻した] [NoLegalMove: 合法手が無い]
// }
enum class DecisionReason {
    ProvenWin,
    BestEvidence,
    ProvenLossOnly,
    LegalFallback,
    NoLegalMove,
};

// {
//   責務: [FusionDecision: 統合の結果（選んだ手・理由・外した証拠・証明の矛盾・候補ごとの評価）を保持する],
//   フィールド: [move_usi: 選んだ手（合法手が無ければ空）] [reason: 理由] [rejected: 外した証拠] [assessments: 合法手ごとの評価]
// }
struct FusionDecision {
    std::optional<std::string> move_usi;
    DecisionReason reason = DecisionReason::NoLegalMove;
    std::vector<RejectedEvidence> rejected;
    std::vector<MoveAssessment> assessments;
};

// {
//   責務: [fuse_root_evidence: 合法手ごとに専門AIの証拠を統合し、最も良い合法手を1つ選ぶ],
//   処理: [1: 専門AIの宣言と合法手の重複・空欄を検査する] [2: 証拠を宣言・合法性・完了・尺度・有限性で検査し、視点を手番側へ揃える]
//         [3: 検証済みの証明主張を集計し、勝ちと負けが同時にある手は矛盾として証明を無効にする]
//         [4: 同系統の点推定は深さが最大の1票にまとめ、無ければ下界・上界の順に使う] [5: 区分と値で最良の手を選ぶ（同点は入力順で先の手）]
//         [6: 証拠が無ければ証拠なしの合法手のうち入力順で先の手へ戻す],
//   引数: [legal_moves: 合法手のUSI列（重複不可。順序が同点時の決定順）] [experts: 専門AIの宣言列（識別子は一意）]
//         [evidences: 専門AIが返した根の評価の列] [policy: 統合の方針],
//   戻り値: [decision: 統合の結果。合法手が無ければ move_usi は空],
//   副作用: [なし],
//   エラー: [宣言の識別子が空・重複、版・系統・出自が空、費用が不正、取消不可、合法手が空欄または重複、深さが負、経過時間が不正、読み筋が候補手で始まらないか空欄を含む場合 invalid_argument]
// }
[[nodiscard]] FusionDecision fuse_root_evidence(std::span<const std::string> legal_moves,
                                                std::span<const ExpertSpec> experts,
                                                std::span<const RootEvidence> evidences, const FusionPolicy& policy);

} // namespace kadoka::merry_slime
