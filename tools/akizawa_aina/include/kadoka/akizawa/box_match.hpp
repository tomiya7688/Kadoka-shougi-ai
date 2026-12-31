#pragma once

// {
//   責務: [固定条件の対局で箱の指標と子孫データを作り、#323 の表示用の詳細を書き出す],
//   依存: [kadoka_shogi_core（Engine・終局）] [box_analysis],
//   補足: [#339 の公式AIは未実装のため、対戦相手の Engine を引数で受ける（接続部分）。#323 の GUI は JSON の読み手が未接続]
// }

#include "kadoka/akizawa/box_analysis.hpp"
#include "kadoka/engine.hpp"

#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace kadoka::akizawa {

// {
//   責務: [DatasetBucket: 子孫データの12区分を表す],
//   補足: [複数に当たる時は classify_bucket の順で1つに決める]
// }
enum class DatasetBucket : std::uint8_t {
    FunagakoiBase,
    Packing,
    Boxed,
    FastAttack,
    HorizontalAttack,
    EscapePressure,
    NoExit,
    Unboxing,
    Escaped,
    Reboxing,
    Descendant,
    OutsideControl,
};

// {
//   責務: [dataset_bucket_name: 区分の名前を返す],
//   引数: [bucket: 区分],
//   戻り値: [Issue #340 の大文字の名前]
// }
[[nodiscard]] const char* dataset_bucket_name(DatasetBucket bucket) noexcept;

// {
//   責務: [classify_bucket: 局面列の末尾を対象の色の区分にする],
//   処理: [1: 履歴の状態] [2: 逃げ道なし・横攻め・圧力] [3: 攻撃中] [4: 箱の位置の状態] [5: 舟囲いの土台か対照] の順に決める,
//   引数: [history: 古い順の局面列（空でない）] [color: 対象の色],
//   戻り値: [区分]
// }
[[nodiscard]] DatasetBucket classify_bucket(std::span<const shogi::Position> history, shogi::Color color);

// {
//   責務: [move_usi: 指し手を USI 表記にする],
//   引数: [move: 指し手],
//   戻り値: [例 7g7f、P*5e、2b3c+]
// }
[[nodiscard]] std::string move_usi(const shogi::Move& move);

// {
//   責務: [GameRecord: 1局の局面列・手・結果を保持する],
//   フィールド: [positions: 初期局面からの局面列] [moves: 各手] [winner: 1=先手勝ち、-1=後手勝ち、0=引き分け] [reason: 終局理由]
// }
struct GameRecord {
    std::vector<shogi::Position> positions;
    std::vector<shogi::Move> moves;
    int winner{0};
    std::string reason;
};

// {
//   責務: [play_game: 2つの Engine を同じ制限で対局させる],
//   処理: [1: 合法手なしは手番の負け] [2: 非合法手は指した側の負け] [3: 同一局面4回は引き分け（連続王手の反則は区別しない #340）] [4: 手数上限は引き分け],
//   引数: [black: 先手] [white: 後手] [start: 開始局面] [limits: 両者の制限] [max_plies: 手数上限],
//   戻り値: [棋譜]
// }
[[nodiscard]] GameRecord play_game(shogi::Engine& black, shogi::Engine& white, const shogi::Position& start,
                                   const shogi::SearchLimits& limits, int max_plies);

// {
//   責務: [descendant_records: 1局の手番の局面を区分つきの JSONL にする],
//   引数: [record: 棋譜] [color: 対象の色] [seed: 生成条件の seed],
//   戻り値: [1行1局面の JSON。最善手ではなく実際に指した手を記録する（正解扱いしない）]
// }
[[nodiscard]] std::vector<std::string> descendant_records(const GameRecord& record, shogi::Color color,
                                                          std::uint64_t seed);

// {
//   責務: [BoxMetrics: 対象側の固定条件対局の指標を保持する],
//   フィールド: [games/wins/losses/draws: 対局結果] [box_adoption: 箱を作った局数] [no_exit_incidents: 逃げ道なしになった局面数]
//   [successful_escapes: 箱を出て Escaped に達した局数] [completion_ply_sum: 箱が完成した手数の合計（box_adoption で割る）]
// }
struct BoxMetrics {
    int games{0};
    int wins{0};
    int losses{0};
    int draws{0};
    int box_adoption{0};
    int no_exit_incidents{0};
    int successful_escapes{0};
    std::int64_t completion_ply_sum{0};
};

// {
//   責務: [run_box_benchmark: 各開始局面で先後を入れ替えて対局し、対象側の指標を集める],
//   引数: [subject: 対象] [opponent: 相手（#339 の公式AIなどを渡す）] [openings: 開始局面] [limits: 制限] [max_plies: 手数上限],
//   戻り値: [対象側の指標]
// }
[[nodiscard]] BoxMetrics run_box_benchmark(shogi::Engine& subject, shogi::Engine& opponent,
                                           std::span<const shogi::Position> openings, const shogi::SearchLimits& limits,
                                           int max_plies);

// {
//   責務: [box_detail_json: #323 の秋沢愛菜詳細表示に渡す JSON を作る],
//   引数: [history: 古い順の局面列（空でない）] [color: 対象の色],
//   戻り値: [状態の時系列・affinity・逃走graph・圧力・守備駒・判断を持つ JSON],
//   エラー: [history が空なら std::invalid_argument]
// }
[[nodiscard]] std::string box_detail_json(std::span<const shogi::Position> history, shogi::Color color);

} // namespace kadoka::akizawa
