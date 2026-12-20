#pragma once

/*
{
  "責務": {
    "official_manifest": "公式実行の manifest と記号 Expert の応答形式: 公式の個体の識別情報（式の hash・版・探索条件・検査用の成績）を JSON テキストにし、記号 Expert の応答（評価値・候補順位・寄与・版）を1つにまとめる"
  },
  "補足": [
    "依存: [optimizer.hpp（個体）] [match_fitness.hpp（対局の条件）] [program_evaluator.hpp（評価と内訳）]"
  ]
}
*/

#include "kadoka/evaluation_program/match_fitness.hpp"
#include "kadoka/evaluation_program/optimizer.hpp"
#include "kadoka/evaluation_program/program_evaluator.hpp"

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace kadoka::evaluation_program {

// manifest の形式の版。
inline constexpr std::string_view kManifestVersion = "kadoka_fushigi_tane_manifest_v1";

// 最小の参照式（駒数の差と持ち駒の差だけ）。Pure/Reference の登録（Issue #317）の前の比較用。#319
inline constexpr std::string_view kReferenceProgramText =
    "(add (sub $own_board_pieces $opp_board_pieces) (sub $own_hand_total $opp_hand_total))";

/*
{
  "責務": {
    "build_official_manifest": "公式の個体の識別情報を JSON テキストにする（登録はしない）"
  },
  "処理": [
    "1: 式の hash・正準形・世代・系譜を書く",
    "2: 版と探索条件を書く",
    "3: 検査用の成績を書く",
    "4: 登録の未達を明示する"
  ],
  "引数": {
    "champion": "公式の個体",
    "optimizer": "進化の条件",
    "match": "対局の条件",
    "held_out": "検査用の勝率",
    "held_out_seed": "検査用の種"
  },
  "戻り値": {
    "json": "manifest の JSON テキスト"
  },
  "副作用": {},
  "エラー": {}
}
*/
[[nodiscard]] std::string build_official_manifest(const Individual& champion, const OptimizerConfig& optimizer,
                                                  const MatchConfig& match, double held_out,
                                                  std::uint64_t held_out_seed);

/*
{
  "責務": {
    "ExpertCandidate": "記号 Expert の候補手1つの順位と評価値（手番側の視点）を保持する"
  },
  "フィールド": {
    "move": "手（USI 形式）",
    "score": "指した後の手番側の視点の評価値"
  }
}
*/
struct ExpertCandidate {
    std::string move{};
    int score = 0;
};

/*
{
  "責務": {
    "SymbolicExpertResponse": "記号 Expert の応答（評価値・候補順位・寄与・版）を保持する"
  },
  "フィールド": {
    "score": "局面の評価値",
    "ranking": "候補手の順位（評価値の大きい順）",
    "contributions": "根の直下の寄与",
    "program_hash": "式の hash",
    "dsl_version": "DSL の版"
  }
}
*/
struct SymbolicExpertResponse {
    int score = 0;
    std::vector<ExpertCandidate> ranking{};
    std::vector<TraceTerm> contributions{};
    std::string program_hash{};
    std::string dsl_version{};
};

/*
{
  "責務": {
    "move_to_usi": "指し手を USI 形式の文字列にする"
  },
  "処理": [
    "1: 打つ手は駒種の字と * と升目にする",
    "2: 通常の手は升目の並びに成りの + を付ける"
  ],
  "引数": {
    "move": "指し手"
  },
  "戻り値": {
    "text": "USI 形式の文字列"
  },
  "副作用": {},
  "エラー": {}
}
*/
[[nodiscard]] std::string move_to_usi(const shogi::Move& move);

/*
{
  "責務": {
    "answer_symbolic_expert": "局面と候補手を評価し、記号 Expert の応答を作る（手番側の視点）"
  },
  "処理": [
    "1: 局面の評価と内訳を求める",
    "2: 合法手ごとに指した後の評価を求め、手番側の視点に直す",
    "3: 評価値の大きい順に並べる"
  ],
  "引数": {
    "evaluator": "検査済みの評価式",
    "position": "局面"
  },
  "戻り値": {
    "response": "応答"
  },
  "副作用": {},
  "エラー": [
    "なし（合法手が無い局面では順位は空）"
  ],
  "補足": [
    "確信度（安定性）は未達（Issue #16 の賢者メリースライム接続の定義に依存）"
  ]
}
*/
[[nodiscard]] SymbolicExpertResponse answer_symbolic_expert(const ProgramEvaluator& evaluator,
                                                            const shogi::Position& position);

} // namespace kadoka::evaluation_program
