#pragma once

#include "kadoka/datagen/game_record.hpp"
#include "kadoka/datagen/league_config.hpp"
#include "kadoka/datagen/light_features.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace kadoka::datagen {

/* {
  "責務": "OpeningLine: 定跡の1系列（戦型・出所・初期局面からの USI 指し手）を保持する",
  "フィールド": {
    "family": "戦型名",
    "source_id": "出所の棋譜ID（外部棋譜由来を明示する）",
    "moves": "平手初期局面からの USI 指し手列"
  },
  "補足": "定跡データの供給元（Opening Provider）との接続は持たない。呼び出し側が渡す（#500）"
} */
struct OpeningLine {
    std::string family;
    std::string source_id;
    std::vector<std::string> moves;
};

/* {
  "責務": "DecisionContext: 着手判断に使う尺度・予算・定跡・頻度と訪問の snapshot を保持する",
  "フィールド": {
    "scales": "特徴の尺度係数",
    "checked_candidates": "静的評価の上位から応手検査する数",
    "extra_checked_candidates": "駒取り・王手を追加で検査する数",
    "max_reply_evaluations": "1手で評価する相手応手の上限（固定 node 予算）",
    "openings": "定跡系列（空なら定跡の特殊個体は balanced R2 と同じ）",
    "move_frequency": "frequency_key ごとの出現数の固定 snapshot（rare_move）",
    "cell_visits": "cell_descriptor ごとの訪問数の固定 snapshot（frontier）"
  },
  "補足": "予算の値は仮値（#500）"
} */
struct DecisionContext {
    FeatureScales scales = default_scales();
    std::size_t checked_candidates = 8;        // 仮値 #500
    std::size_t extra_checked_candidates = 4;  // 仮値 #500
    std::size_t max_reply_evaluations = 10000; // 仮値 #500
    std::vector<OpeningLine> openings;
    std::map<std::string, std::uint64_t> move_frequency;
    std::map<std::string, std::uint64_t> cell_visits;
};

/* {
  "責務": "Decision: 1局面の着手判断の結果と記録を保持する",
  "フィールド": {
    "move": "選んだ合法手",
    "chosen_index": "candidates 上の添字",
    "candidates": "全合法手の記録（合法手の列挙順）",
    "record": "保存する1手分の記録",
    "family_scores": "disagreement の時だけ、12 family の静的 score（family 表の順、候補順）",
    "opening_source_id": "定跡の手を使った時の出所ID。それ以外は空"
  }
} */
struct Decision {
    shogi::Move move{};
    std::size_t chosen_index = 0;
    std::vector<CandidateRecord> candidates;
    MoveRecord record;
    std::vector<std::vector<double>> family_scores;
    std::string opening_source_id;
};

/* {
  "責務": "frequency_key: 局面（手数を除く）と指し手から頻度 snapshot のキーを作る",
  "引数": "position: 着手前の局面 / usi_move: 指し手",
  "戻り値": "盤面・手番・持駒と指し手を連結した文字列",
  "処理": "SFEN から手数を落として指し手を付ける"
} */
[[nodiscard]] std::string frequency_key(const shogi::Position& position, const std::string& usi_move);

/* {
  "責務": "cell_descriptor: 局面を進行度・駒差・持駒数・王手の粗い cell に離散化する",
  "引数": "position: 局面",
  "戻り値": "cell のキー（手番側視点）",
  "処理": "手数20刻み、駒差5歩刻み、持駒数3刻み、王手の有無を連結する",
  "補足": "刻みは仮値（#500）。厳密な局面履歴キーとは別物"
} */
[[nodiscard]] std::string cell_descriptor(const shogi::Position& position);

/* {
  "責務": "mixed_weights: dg_weight_mix の重みを対局 seed から作る",
  "引数": "game_seed: 対局開始時の seed",
  "戻り値": "0.5〜4倍の重み。material と king_safety は1以上（駒損と玉の安全を無視しない）",
  "処理": "特徴ごとに seed から対数一様に抽出する",
  "補足": "範囲は仮値（#500）。同じ seed は同じ重みになる"
} */
[[nodiscard]] std::array<double, kEvalFeatureCount> mixed_weights(std::uint64_t game_seed);

/* {
  "責務": "decide_move: 参加者設定に従い、合法手列挙・軽量評価・応手検査・固有規則・選択の順で1手を決める",
  "引数": "position: 局面 / config: 参加者設定 / context: 尺度・予算・snapshot / game_seed: 対局の seed",
  "戻り値": "判断の結果。合法手が無ければ std::nullopt",
  "処理": "全合法手を静的評価し、上位と駒取り・王手を1ply検査して安全状態を付け、固有規則で score か重みを調整し、安全状態の優先集合から選ぶ",
  "エラー": "不明な family や未校正尺度での R1〜R3 は std::invalid_argument"
} */
[[nodiscard]] std::optional<Decision> decide_move(const shogi::Position& position,
                                                  const LeagueParticipantConfig& config, const DecisionContext& context,
                                                  std::uint64_t game_seed);

} // namespace kadoka::datagen
