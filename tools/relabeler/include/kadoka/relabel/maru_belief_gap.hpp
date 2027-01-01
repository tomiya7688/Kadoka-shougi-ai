#pragma once

/* {"責務": "maru_belief_gap: おばけ まる（#203）の選んだ手を、#8 の複数AI再評価（RelabelRecord）と結び付ける接続点を提供する。まるの信念（MaruTrace）と強いAIの最善手の一致を個体ごとに記録する", "依存": ["kadoka_shogi_relabeler（evaluate_relabel_sample・RelabelRecord）", "kadoka_shogi_obake_maru（MaruTrace）"], "補足": "engines/obake_maru は relabeler に依存しない。接続は tools 側に置く。評価値の差（cp と まるの採点合計）は単位が違うため v1 では比べない"} */

#include "kadoka/obake_maru/obake_maru.hpp"
#include "kadoka/relabel/relabeler.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace kadoka::relabel {

// {
//   責務: [MaruBeliefEvaluatorGap: 1個の強いAIの評価と、まるの手との一致を保持する],
//   フィールド: [
//     participant_index: RelabelRecord.evaluations 上の添字,
//     completed: 評価が完了し、最善手を返したか,
//     strong_best_usi: 強いAIの最善手（USI。完了していなければ空）,
//     strong_score_cp: 強いAIの評価値（完了していなければ空）,
//     agrees_with_maru: まるの選んだ手と一致するか
//   ]
// }
struct MaruBeliefEvaluatorGap {
    std::size_t participant_index = 0;
    bool completed = false;
    std::optional<std::string> strong_best_usi{};
    std::optional<std::int32_t> strong_score_cp{};
    bool agrees_with_maru = false;
};

// {
//   責務: [MaruBeliefGap: まるの選んだ手と複数の強いAIの評価の差を1局面分保持する],
//   フィールド: [
//     sample_id: 元サンプルID,
//     maru_move_usi: まるが選んだ手（USI。候補が無ければ空）,
//     maru_total: まるの採点合計（未採点の手なら0）,
//     maru_fallback: まるが採点できず先頭の候補を選んだか,
//     completed_evaluators: 完了した強いAIの数,
//     agreeing_evaluators: まるの手と一致した強いAIの数,
//     evaluators: 個体ごとの結果（RelabelRecord.evaluations と同じ順）
//   ]
// }
struct MaruBeliefGap {
    std::string sample_id{};
    std::optional<std::string> maru_move_usi{};
    std::int32_t maru_total = 0;
    bool maru_fallback = false;
    std::size_t completed_evaluators = 0;
    std::size_t agreeing_evaluators = 0;
    std::vector<MaruBeliefEvaluatorGap> evaluators{};
};

// {
//   責務: [make_maru_relabel_source: まるの選んだ手を観測着手にした再評価元サンプルを作る],
//   処理: [
//     1: 元の識別子と局面を入れる,
//     2: まるが選んだ手を観測着手（USI）にする。候補が無ければ観測着手は空,
//     3: 観測評価値は空のままにする（まるの採点合計は cp と単位が違うため入れない）
//   ],
//   引数: [
//     dataset_id: 元データ集合ID,
//     dataset_revision: 元revision,
//     sample_id: 元サンプルID,
//     position_sfen: 観測局面のSFEN,
//     trace: まるの決定記録
//   ],
//   戻り値: [source: evaluate_relabel_sample に渡す元サンプル],
//   エラー: [なし]
// }
[[nodiscard]] RelabelSource make_maru_relabel_source(std::string dataset_id, std::string dataset_revision,
                                                     std::string sample_id, std::string position_sfen,
                                                     const obake_maru::MaruTrace& trace);

// {
//   責務: [analyze_maru_belief_gap: まるの選んだ手と再評価結果の一致を個体ごとに数える],
//   処理: [
//     1: まるの選んだ手を USI にする（無ければ一致は無し）,
//     2: 各評価について、完了していれば最善手と評価値を取り出す,
//     3: 最善手がまるの手と一致するかを記録し、件数を数える
//   ],
//   引数: [
//     trace: まるの決定記録,
//     record: evaluate_relabel_sample の結果（元ラベルは変更しない）
//   ],
//   戻り値: [gap: 一致と評価値の記録],
//   エラー: [なし。失敗した評価は completed=false として残す]
// }
[[nodiscard]] MaruBeliefGap analyze_maru_belief_gap(const obake_maru::MaruTrace& trace, const RelabelRecord& record);

} // namespace kadoka::relabel
