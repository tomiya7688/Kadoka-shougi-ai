#include "kadoka/evaluation_program/program_evaluator.hpp"

#include <algorithm>
#include <stdexcept>
#include <utility>

namespace kadoka::evaluation_program {

/*
{
  "責務": {
    "ProgramEvaluator": "式を検査して評価関数を作る"
  },
  "処理": [
    "1: check_program で検査する",
    "2: hash を計算する",
    "3: 式を保持する"
  ],
  "引数": {
    "program": "評価式"
  },
  "戻り値": {
    "evaluator": "作った評価関数"
  },
  "副作用": {},
  "エラー": {
    "std::invalid_argument": "検査に失敗したら"
  }
}
*/
ProgramEvaluator::ProgramEvaluator(Node program) : program_(std::move(program)) {
    if (const auto error = check_program(program_, DslLimits{}))
        throw std::invalid_argument("評価式の検査に失敗しました: " + *error);
    hash_ = program_hash(program_);
}

/*
{
  "責務": {
    "evaluate": "局面を手番側の視点の整数スコアにする（±kProgramScoreLimit に収める）"
  },
  "処理": [
    "1: 特徴量を計算する",
    "2: 式を評価する",
    "3: 上限の範囲へ収める"
  ],
  "引数": {
    "position": "評価する局面（変更しない）"
  },
  "戻り値": {
    "score": "手番側の視点のスコア"
  },
  "副作用": {},
  "エラー": {}
}
*/
int ProgramEvaluator::evaluate(const shogi::Position& position) const {
    const FeatureVector features = compute_features(position);
    const std::int64_t value = evaluate_program(program_, features);
    return static_cast<int>(std::clamp<std::int64_t>(value, -kProgramScoreLimit, kProgramScoreLimit));
}

namespace {

/*
{
  "責務": {
    "collect_subtree_terms": "節点とその子孫の内訳を先行順に out へ追加する"
  },
  "処理": [
    "1: 現在の節点の部分木の値と正準テキストを out へ入れる",
    "2: 子を添字の順に、位置へ添字を続けて再帰する"
  ],
  "引数": {
    "node": "評価する節点（検査済みの式の部分木）",
    "path": "根からの位置（根は \"/\"）",
    "features": "特徴量ベクトル",
    "out": "追加先の内訳列"
  },
  "戻り値": {},
  "副作用": {
    "out": "節点ごとの内訳を末尾へ追加する"
  },
  "エラー": {}
}
*/
void collect_subtree_terms(const Node& node, const std::string& path, const FeatureVector& features,
                           std::vector<SubtreeTerm>& out) {
    out.push_back(SubtreeTerm{path, to_canonical_text(node), evaluate_program(node, features)});
    for (std::size_t index = 0; index < node.children.size(); ++index) {
        const std::string child_path = path == "/" ? "/" + std::to_string(index) : path + "/" + std::to_string(index);
        collect_subtree_terms(node.children[index], child_path, features, out);
    }
}

} // namespace

/*
{
  "責務": {
    "trace_program": "局面の評価の内訳を作る（根の直下の項、if の枝、特徴量、木の全節点）"
  },
  "処理": [
    "1: 特徴量を計算する",
    "2: 根の直下の項を評価する",
    "3: 根が if なら枝を決める",
    "4: 木の全節点を先行順に評価して nodes に入れる",
    "5: 総合値を評価して返す"
  ],
  "引数": {
    "program": "検査済みの式",
    "position": "局面"
  },
  "戻り値": {
    "trace": "内訳"
  },
  "副作用": {},
  "エラー": [
    "なし（未検査の式は不定。呼び出し前に check_program を通す）"
  ]
}
*/
ProgramTrace trace_program(const Node& program, const shogi::Position& position) {
    ProgramTrace trace;
    trace.features = compute_features(position);
    trace.total = evaluate_program(program, trace.features);
    for (const auto& child : program.children) {
        trace.terms.push_back(TraceTerm{to_canonical_text(child), evaluate_program(child, trace.features)});
    }
    if (program.op == Op::If && program.children.size() == 3) {
        trace.branch = evaluate_program(program.children[0], trace.features) != 0 ? "then" : "else";
    }
    collect_subtree_terms(program, "/", trace.features, trace.nodes);
    return trace;
}

} // namespace kadoka::evaluation_program
