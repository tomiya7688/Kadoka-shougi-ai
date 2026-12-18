#pragma once

/*
{
  "責務": {},
  "補足": ["#319 賢者メリースライム Expert I/F（#16 の Symbolic Evaluator Expert 向け）。接続と学習の成績への反映は未実装", "記号評価の Expert の応答形式を作る。評価値・候補の順位・寄与の内訳・確信度・式の版を1つにまとめる", "program_evaluator.hpp（評価と内訳）", "kadoka_shogi_core（合法手と着手）"]
}
*/

#include "kadoka/evaluation_program/program_evaluator.hpp"
#include "kadoka/position.hpp"
#include "kadoka/types.hpp"

#include <string>
#include <vector>

namespace kadoka::evaluation_program {

/*
{
  "責務": {"RankedMove": "候補手と、その手を指した後の評価（手番側の視点）"},
  "フィールド": {"move": "候補手", "score": "指した側の視点の評価値（大きいほど良い）"}
}
*/
struct RankedMove {
    shogi::Move move;
    int score = 0;
};

/*
{
  "責務": {"SymbolicExpertResponse": "記号評価 Expert の応答"},
  "フィールド": {"score": "局面の評価値（手番側の視点）", "candidate_ranking": "合法手の順位（高い順、同点は生成順）", "contributions": "根の直下の節点の値（寄与の内訳）", "confidence": "1位と2位の差に基づく確信度（0以上1以下）", "program_hash": "式の identity", "feature_library_version": "特徴量表の版", "dsl_version": "DSL の版"}
}
*/
struct SymbolicExpertResponse {
    int score = 0;
    std::vector<RankedMove> candidate_ranking;
    std::vector<TraceEntry> contributions;
    double confidence = 0.0;
    std::string program_hash;
    std::string feature_library_version;
    std::string dsl_version;
};

/*
{
  "責務": {"answer_symbolic_expert": "局面について記号評価 Expert の応答を作る"},
  "処理": ["局面の評価と内訳を求める", "合法手ごとに指した後の評価を求めて順位を付ける", "1位と2位の差から確信度を求める", "版と identity を付ける"],
  "引数": {"evaluator": "記号評価の式（検査済み）", "position": "局面（変更しない）"},
  "戻り値": {"response": "応答"},
  "副作用": {},
  "エラー": {},
  "補足": ["なし（合法手が無ければ順位は空、確信度は0）"]
}
*/
[[nodiscard]] SymbolicExpertResponse answer_symbolic_expert(const ProgramEvaluator& evaluator,
                                                            const shogi::Position& position);

} // namespace kadoka::evaluation_program
