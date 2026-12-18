#pragma once

// トラップネズミの盤面アダプタ（Issue #307）。
// 局面と評価関数から、相手モデルへ渡す候補手と応手（MoveCandidate / ReplyCandidate）を作る。
// 棋譜の1手ずつから相手の観測（Observation）を取り出し、相手プロファイルを更新する。

#include "kadoka/alpha_beta/alpha_beta_search.hpp"
#include "kadoka/position.hpp"
#include "kadoka/trap_nezumi/trap_nezumi.hpp"
#include "kadoka/types.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace kadoka::trap {

/*
{
  "責務": { "BoardAdapterConfig": "盤面から候補手を作る時の探索の深さを表す（Base Engine の強さの設定）" },
  "フィールド": {
    "search_depth": "候補手ごとの基準評価を求める αβ 探索の深さ（1 以上、仮値 2。#307）"
  },
  "補足": ["深さは強さと計算量のトレードオフ。閾値と同じく実測後に決める"]
}
*/
struct BoardAdapterConfig {
    int search_depth = 2;
};

/*
{
  "責務": { "KifuRecord": "開始局面と USI の指し手列からなる棋譜を表す" },
  "フィールド": {
    "start_sfen": "開始局面の SFEN。startpos の場合は標準の初期局面の SFEN",
    "moves": "USI 形式の指し手列（初手から順に）",
    "trap_color": "トラップネズミの手番（この色の着手の後の相手の応手を観測する）"
  },
  "補足": ["棋譜の指し手は合法手として検証する。不正な手は例外にする"]
}
*/
struct KifuRecord {
    std::string start_sfen;
    std::vector<std::string> moves;
    shogi::Color trap_color = shogi::Color::Black;
};

/*
{
  "責務": { "ObservationBatch": "棋譜から取り出した観測の列と、その集計を表す" },
  "フィールド": {
    "observations": "観測の列（指された順）",
    "mistakes": "mistake_gap_cp 以上の応手の数",
    "skipped_plies": "観測に使えなかった手数（終局後など）"
  }
}
*/
struct ObservationBatch {
    std::vector<Observation> observations;
    std::size_t mistakes = 0;
    std::size_t skipped_plies = 0;
};

/*
{
  "責務": { "reply_key_of": "指し手を応手の種類（取り・成り・打ち・王手・静か）のキーにする" },
  "処理": [
    "打ちなら drop を入れる",
    "取る手なら capture を入れる（移動先に駒がある）",
    "成るなら promote を入れる",
    "指した後に相手の玉が王手されるなら check を入れる",
    "何も無ければ quiet にする。要素は + で連結する"
  ],
  "引数": {
    "before": "指す前の局面（変更しない）",
    "move": "指す手（before の合法手）"
  },
  "戻り値": { "key": "応手キー（例: capture+check）" },
  "副作用": "なし",
  "エラー": "なし",
  "補足": ["応手キーは一般 prior と相手別の観測の両方で同じ規則を使う"]
}
*/
[[nodiscard]] std::string reply_key_of(const shogi::Position& before, const shogi::Move& move);

/*
{
  "責務": { "value_after": "局面を手番側の視点の評価値（cp）にする。詰みは ±kMateScore とする" },
  "処理": [
    "手番側が勝つ終局なら +kMateScore、負ける終局なら -kMateScore を返す",
    "それ以外は評価関数の値を返す"
  ],
  "引数": {
    "position": "評価する局面（変更しない）",
    "evaluator": "葉の評価に使う評価関数"
  },
  "戻り値": { "value": "手番側の視点の評価値（cp）" },
  "副作用": "なし",
  "エラー": "なし"
}
*/
[[nodiscard]] double value_after(const shogi::Position& position, const alpha_beta::Evaluator& evaluator);

/*
{
  "責務": { "build_move_candidate": "局面の1つの合法手について、基準評価と応手一覧（MoveCandidate）を作る" },
  "処理": [
    "指した後の局面が終局なら、基準評価を ±kMateScore とし、応手は空にする",
    "終局でなければ αβ 探索（search_depth）で相手側の最善手を求め、その評価の符号を反転して基準評価にする",
    "相手の合法手ごとに、指した後の自分側の評価を応手の value_cp にする",
    "相手が詰ませる（探索の評価が詰みの範囲）なら forced_loss を true にする"
  ],
  "引数": {
    "position": "自分の手番の局面（変更しない）",
    "move": "自分が指す合法手（position の合法手であること）",
    "evaluator": "葉の評価に使う評価関数",
    "config": "探索の深さなどの設定"
  },
  "戻り値": { "candidate": "その手の MoveCandidate（move_id は USI 文字列）" },
  "副作用": "なし",
  "エラー": "search_depth が 1 未満なら std::invalid_argument"
}
*/
[[nodiscard]] MoveCandidate build_move_candidate(const shogi::Position& position, const shogi::Move& move,
                                                 const alpha_beta::Evaluator& evaluator,
                                                 const BoardAdapterConfig& config);

/*
{
  "責務": { "build_decision_input": "局面の全合法手から DecisionInput を作る（Core adapter の入口）" },
  "処理": [
    "search_depth が 1 未満なら例外にする",
    "局面の合法手が無ければ例外にする",
    "各合法手について build_move_candidate を呼ぶ"
  ],
  "引数": {
    "position": "自分の手番の局面（変更しない）",
    "evaluator": "葉の評価に使う評価関数",
    "config": "探索の深さなどの設定",
    "context": "局面の文脈（例: opening・middle・endgame）",
    "think_ms": "相手の思考時間（ミリ秒）。無ければ空"
  },
  "戻り値": { "input": "TrapNezumi::decide へ渡す入力" },
  "副作用": "なし",
  "エラー": "search_depth が 1 未満、または合法手が無い時は std::invalid_argument"
}
*/
[[nodiscard]] DecisionInput build_decision_input(const shogi::Position& position,
                                                 const alpha_beta::Evaluator& evaluator,
                                                 const BoardAdapterConfig& config, const std::string& context,
                                                 const std::optional<double>& think_ms);

/*
{
  "責務": { "phase_context": "手数から局面の文脈（序盤・中盤・終盤）を作る" },
  "処理": ["ply が 40 以下なら opening、100 以下なら middle、それ以外は endgame を返す"],
  "引数": { "ply": "手数（1 始まり）" },
  "戻り値": { "context": "文脈の文字列" },
  "副作用": "なし",
  "エラー": "なし",
  "補足": ["区切りの手数（40・100）は仮値（#307）。実測後に決める"]
}
*/
[[nodiscard]] std::string phase_context(std::uint32_t ply);

/*
{
  "責務": { "extract_observations": "棋譜から、トラップネズミの着手の後に相手が指した応手の観測を取り出し、相手プロファイルを更新する" },
  "処理": [
    "開始局面から指し手を1手ずつ進める（不正な手は例外）",
    "トラップネズミの手の時、その局面の MoveCandidate を作る",
    "直後の相手の応手について、観測（予測確率・実際の応手・ミスの幅）を作る",
    "作った観測を profile へ反映し、次の観測の予測に使う（時系列の順）",
    "相手の手番で無い手や、直後に応手が無い手は skipped_plies に数える"
  ],
  "引数": {
    "record": "棋譜（開始局面・指し手列・トラップネズミの手番）",
    "trap": "相手モデルの設定を持つトラップネズミ",
    "evaluator": "葉の評価に使う評価関数",
    "config": "探索の深さなどの設定",
    "profile": "相手プロファイル（更新される）。opponent_id は呼び出し側が決める"
  },
  "戻り値": { "batch": "観測の列と集計" },
  "副作用": "profile に観測を反映する",
  "エラー": "不正な指し手、トラップネズミ以外の手番の不整合、search_depth が 1 未満なら std::invalid_argument"
}
*/
[[nodiscard]] ObservationBatch extract_observations(const KifuRecord& record, const TrapNezumi& trap,
                                                    const alpha_beta::Evaluator& evaluator,
                                                    const BoardAdapterConfig& config, OpponentProfile& profile);

} // namespace kadoka::trap
