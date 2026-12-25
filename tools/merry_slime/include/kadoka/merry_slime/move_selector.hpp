#pragma once

// {
//   責務: [賢者メリースライムの着手確定（MoveSelector）を提供する。統合の結果と期限の状態から、最終の1手を決める。期限を過ぎた時は、完了済みの最後の手へ戻す（Issue #443、#498）],
//   依存: [kadoka/merry_slime/evidence_fusion.hpp（FusionDecision・DecisionReason）] [標準ライブラリのみ],
//   補足: [本モジュールの MoveSelector は kadoka::move_selector::MoveSelector（スコア付き候補の選択器）とは別物。名前空間で区別する]
// }

#include "kadoka/merry_slime/evidence_fusion.hpp"

#include <optional>
#include <span>
#include <string>

namespace kadoka::merry_slime {

// {
//   責務: [SelectionSource: 確定した手の出所を表す],
//   補足: [Fusion: 統合の結果] [LastCompleted: 期限切れのため、完了済みの最後の手へ戻した] [FirstLegal: 統合の結果も完了済みの手も無く、合法手の先頭] [NoLegalMove: 合法手が無い]
// }
enum class SelectionSource {
    Fusion,
    LastCompleted,
    FirstLegal,
    NoLegalMove,
};

// {
//   責務: [MoveSelection: 確定した手・出所・統合時の理由を保持する],
//   フィールド: [move_usi: 確定した手（無ければ空）] [source: 出所] [fusion_reason: 統合時の理由]
// }
struct MoveSelection {
    std::optional<std::string> move_usi;
    SelectionSource source = SelectionSource::NoLegalMove;
    DecisionReason fusion_reason = DecisionReason::NoLegalMove;
};

// {
//   責務: [MoveSelector: 統合の結果から最終の1手を決め、完了済みの最後の手を覚える],
//   補足: [完了済みの手は、期限内に確定した手だけを記録する。期限切れで完了済みの手が無い時は、統合の手をそのまま使い、記録はしない]
// }
class MoveSelector {
  public:
    // {
    //   責務: [select: 統合の結果と期限の状態から、最終の1手を確定する],
    //   処理: [1: 統合の手が合法手でなければ invalid_argument とする] [2: 合法手が無ければ NoLegalMove を返す]
    //         [3: 期限切れで、完了済みの最後の手が合法ならそれを返す] [4: 統合の手があればそれを返し、期限内なら完了済みの手として記録する]
    //         [5: どちらも無ければ合法手の先頭を返す],
    //   引数: [decision: 統合の結果] [legal_moves: 合法手のUSI列（順序は統合と同じ）] [deadline_passed: 期限を過ぎたか],
    //   戻り値: [selection: 確定した手と出所],
    //   副作用: [期限内に確定した手を完了済みの最後の手として記録する],
    //   エラー: [統合の手が合法手に無い場合 invalid_argument]
    // }
    [[nodiscard]] MoveSelection select(const FusionDecision& decision, std::span<const std::string> legal_moves,
                                       bool deadline_passed);

    // {
    //   責務: [last_completed: 完了済みの最後の手を返す],
    //   引数: [なし],
    //   戻り値: [完了済みの最後の手。記録が無ければ空],
    //   副作用: [なし],
    //   エラー: [なし]
    // }
    [[nodiscard]] const std::optional<std::string>& last_completed() const noexcept;

    // {
    //   責務: [clear: 局面をまたいで残さないよう、完了済みの最後の手の記録を消す],
    //   引数: [なし],
    //   戻り値: [なし],
    //   副作用: [記録を消す],
    //   エラー: [なし]
    // }
    void clear() noexcept;

  private:
    std::optional<std::string> last_completed_;
};

} // namespace kadoka::merry_slime
