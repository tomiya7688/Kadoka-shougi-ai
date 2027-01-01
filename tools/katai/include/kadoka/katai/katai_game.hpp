#pragma once

// {
//   責務: [かたいやつの1局対局の核として、開始局面から合法手の選択と終局判定を繰り返し、終局まで進める],
//   依存: [kadoka_shogi_katai（choose_katai_move）] [kadoka_shogi_bad_move_evaluator] [kadoka_shogi_core（Move・Position・終局判定・千日手）]
// }

#include "kadoka/bad_move/bad_move_evaluator.hpp"
#include "kadoka/katai/katai_engine.hpp"
#include "kadoka/position.hpp"
#include "kadoka/types.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace kadoka::katai {

// {
//   責務: [KataiGameOptions: 1局対局の進め方（最大手数・tie-break の seed・安全手選択の設定）を保持する],
//   フィールド: [max_plies: この手数に達したら引き分けにする（既定 256）]
//              [tie_break_seed: 空なら合法手の生成順のまま使う。値があれば合法手の列順を決定的にシャッフルする]
//              [selection: 安全手選択の閾値と信頼度の下限],
//   補足: [seed は乱数で評価値を変えず、同点の手の選ばれ方だけを変える。再現性のため対局記録に保存する]
// }
struct KataiGameOptions {
    std::size_t max_plies = 256;
    std::optional<std::uint64_t> tie_break_seed{};
    bad_move::SafetySelectionConfig selection{};
};

// {
//   責務: [KataiGameResult: 対局の勝敗。先手勝ち・後手勝ち・引き分けのいずれか],
//   補足: [列挙値は KataiGameRecord::result に入る]
// }
enum class KataiGameResult : std::uint8_t {
    BlackWin,
    WhiteWin,
    Draw,
};

// {
//   責務: [KataiGameEndReason: 対局が終わった理由を表す],
//   補足: [Terminal は詰みや合法手無し、Repetition は千日手（連続王手を含む）、MaxPlies は最大手数到達]
// }
enum class KataiGameEndReason : std::uint8_t {
    Terminal,
    Repetition,
    MaxPlies,
};

// {
//   責務: [KataiGameRecord: 1局の記録。手順・結果・判断の統計・再現に必要な seed を保持する],
//   処理: [1: 手順と終局局面を保存する] [2: 判断数・least-bad 数・信頼度の再選択数を数える],
//   フィールド: [start_sfen: 開始局面の SFEN] [final_sfen: 終局時の SFEN] [moves: 指された手の順]
//              [result: 勝敗] [end_reason: 終局理由] [decisions: かたいやつが手を選んだ回数]
//              [least_bad_decisions: 全候補が危険で least-bad を選んだ回数]
//              [low_confidence_fallbacks: 信頼度の下限で候補が尽きて下限を外した回数]
//              [tie_break_seed: 使った seed（空なら生成順）],
//   副作用: [なし],
//   エラー: [なし]
// }
struct KataiGameRecord {
    std::string start_sfen{};
    std::string final_sfen{};
    std::vector<shogi::Move> moves{};
    KataiGameResult result = KataiGameResult::Draw;
    KataiGameEndReason end_reason = KataiGameEndReason::MaxPlies;
    std::size_t decisions = 0;
    std::size_t least_bad_decisions = 0;
    std::size_t low_confidence_fallbacks = 0;
    std::optional<std::uint64_t> tie_break_seed{};
};

// {
//   責務: [play_katai_game: 開始局面から、かたいやつの手を1手ずつ指して終局まで進め、記録を返す],
//   処理: [1: 終局判定で終わっていなければ合法手を生成する] [2: seed があれば合法手の列順を決定的にシャッフルする]
//         [3: choose_katai_move で手を選ぶ。信頼度の下限で候補が尽きたら下限を 0 にして選び直す]
//         [4: 手を適用し、千日手と最大手数を判定する] [5: 終局まで繰り返す],
//   引数: [start: 開始局面（変更しない）] [evaluator: 悪手評価器] [options: 対局の進め方],
//   戻り値: [record: 対局の記録],
//   副作用: [なし。評価器を呼ぶ],
//   エラー: [評価の契約違反や設定の不正は std::invalid_argument を送出する]
// }
[[nodiscard]] KataiGameRecord play_katai_game(const shogi::Position& start, const bad_move::BadMoveEvaluator& evaluator,
                                              const KataiGameOptions& options);

} // namespace kadoka::katai
