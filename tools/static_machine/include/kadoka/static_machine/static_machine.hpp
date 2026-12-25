#pragma once

// {
//   責務: [スタティックマシンの最初の単位として、着手前後の盤面特徴の変化量（StaticFootprint）を計算し、最も小さい手をargminで選ぶ],
//   依存: [標準ライブラリのみ],
//   補足: [BoardDeltaの型は#359と共有する契約の暫定版。#359の確定後に置き換える]
// }

#include <cstddef>
#include <optional>
#include <span>
#include <string>

namespace kadoka::static_machine {

// {
//   責務: [BoardFeatures: 局面の特徴量の1時点分を保持する（呼び出し側が正規化して渡す）],
//   フィールド: [piece_placement: 駒配置の特徴量（0以上の有限値）] [material: 駒割・持駒の特徴量（0以上の有限値）]
//              [control_map: 利きの特徴量（0以上の有限値）] [mobility: 合法手数などの機動力の特徴量（0以上の有限値）],
//   副作用: [なし]
// }
struct BoardFeatures {
    double piece_placement = 0.0;
    double material = 0.0;
    double control_map = 0.0;
    double mobility = 0.0;
};

// {
//   責務: [BoardDelta: 着手前後の特徴量の各成分の絶対差を保持する（#359と共有する契約の暫定版）],
//   フィールド: [piece_placement: 駒配置の変化量] [material: 駒割・持駒の変化量]
//              [control_map: 利きの変化量] [mobility: 機動力の変化量]（いずれも0以上の有限値）,
//   副作用: [なし]
// }
struct BoardDelta {
    double piece_placement = 0.0;
    double material = 0.0;
    double control_map = 0.0;
    double mobility = 0.0;
};

// {
//   責務: [StaticWeights: BoardDeltaの各成分に掛ける重みを保持する],
//   フィールド: [piece_placement・material・control_map・mobility: 各成分の重み（0以上の有限値）],
//   補足: [既定値は全成分1.0。同じ尺度の特徴量を前提にした固定の初期値で、実測後に見直す]
// }
struct StaticWeights {
    double piece_placement = 1.0;
    double material = 1.0;
    double control_map = 1.0;
    double mobility = 1.0;
};

// {
//   責務: [StaticCandidate: 1つの合法手について、その手を指した後の特徴量と手の識別キーを保持する],
//   フィールド: [move_key: 正準の手順序に使う手の識別子（例: USI表記）] [after: 着手後の局面の特徴量]
// }
struct StaticCandidate {
    std::string move_key;
    BoardFeatures after;
};

// {
//   責務: [StaticSelection: argminで選ばれた候補の位置と、そのStaticFootprintを保持する],
//   フィールド: [index: 候補列の中の位置] [footprint: 選ばれた候補のStaticFootprint]
// }
struct StaticSelection {
    std::size_t index = 0;
    double footprint = 0.0;
};

// {
//   責務: [board_delta: 着手前後の特徴量の各成分の絶対差を求める],
//   処理: [1: 各成分の入力を検査する] [2: 成分ごとに after と before の差の絶対値を取る],
//   引数: [before: 着手前の特徴量] [after: 着手後の特徴量],
//   戻り値: [BoardDelta: 成分ごとの変化量],
//   副作用: [なし],
//   エラー: [いずれかの成分が負または非有限ならinvalid_argument]
// }
[[nodiscard]] BoardDelta board_delta(const BoardFeatures& before, const BoardFeatures& after);

// {
//   責務: [static_footprint: BoardDeltaを重み付きで合計し、1手分のStaticFootprintを求める],
//   処理: [1: 重みが0以上の有限値か検査する] [2: 各成分に重みを掛けて合計する],
//   引数: [delta: 変化量] [weights: 各成分の重み],
//   戻り値: [double: StaticFootprint（小さいほど静かな手）],
//   副作用: [なし],
//   エラー: [重みが負または非有限ならinvalid_argument]
// }
[[nodiscard]] double static_footprint(const BoardDelta& delta, const StaticWeights& weights);

// {
//   責務: [select_static_move: 合法手の候補から、StaticFootprintが最小の手をargminで選ぶ],
//   処理: [1: 重みと全候補の特徴量を検査する] [2: 各候補のBoardDeltaとStaticFootprintを求める]
//         [3: StaticFootprint昇順、駒配置の変化量昇順、move_key昇順、候補の位置昇順で最小を選ぶ],
//   引数: [before: 着手前の特徴量] [candidates: 合法手の候補列] [weights: 各成分の重み],
//   戻り値: [StaticSelection: 選ばれた候補の位置とStaticFootprint。候補が空ならnullopt],
//   副作用: [なし],
//   エラー: [重み・特徴量が不正ならinvalid_argument]
// }
[[nodiscard]] std::optional<StaticSelection> select_static_move(const BoardFeatures& before,
                                                                std::span<const StaticCandidate> candidates,
                                                                const StaticWeights& weights = StaticWeights{});

// {
//   責務: [cumulative_footprint: 一連の着手のStaticFootprintを合計し、対局全体のCumulativeFootprintを求める],
//   処理: [1: 各StaticFootprintが0以上の有限値か検査する] [2: 先頭から順に合計する],
//   引数: [footprints: 着手ごとのStaticFootprintの列（指した順）],
//   戻り値: [double: 列の合計。列が空なら0.0],
//   副作用: [なし],
//   エラー: [負または非有限の値があればinvalid_argument]
// }
[[nodiscard]] double cumulative_footprint(std::span<const double> footprints);

// {
//   責務: [forced_change: 合法手のうち最も小さいStaticFootprintを求め、静かにできない局面かを測る],
//   処理: [1: select_static_move と同じ検査を行う] [2: argminで選ばれた手のStaticFootprintを返す],
//   引数: [before: 着手前の特徴量] [candidates: 合法手の候補列] [weights: 各成分の重み],
//   戻り値: [std::optional<double>: 候補の中の最小StaticFootprint。候補が空ならnullopt],
//   副作用: [なし],
//   エラー: [重み・特徴量が不正ならinvalid_argument]
// }
[[nodiscard]] std::optional<double> forced_change(const BoardFeatures& before,
                                                  std::span<const StaticCandidate> candidates,
                                                  const StaticWeights& weights = StaticWeights{});

} // namespace kadoka::static_machine
