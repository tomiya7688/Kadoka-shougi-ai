#include "kadoka/evaluation_program/program_evaluator.hpp"

#include <algorithm>
#include <stdexcept>

namespace kadoka::evaluation_program {

namespace {

/*
{
  "責務": {"saturate_score": "評価値を kMaxEvalScore の範囲に収める"},
  "引数": {"raw": "式の根の値"},
  "戻り値": {"score": "探索へ渡す評価値"},
  "副作用": {},
  "エラー": {}
}
*/
int saturate_score(std::int64_t raw) {
    const auto limit = static_cast<std::int64_t>(kMaxEvalScore);
    return static_cast<int>(std::clamp(raw, -limit, limit));
}

/*
{
  "責務": {"index_or_throw": "特徴量の名前から番号を求め、無ければ例外にする"},
  "引数": {"library": "特徴量の表", "name": "名前"},
  "戻り値": {"index": "番号"},
  "副作用": {},
  "エラー": {},
  "補足": ["名前が無ければ std::logic_error"]
}
*/
std::size_t index_or_throw(const FeatureLibrary& library, std::string_view name) {
    const auto index = library.index_of(name);
    if (!index.has_value())
        throw std::logic_error("特徴量の名前が表にありません");
    return *index;
}

} // namespace

ProgramEvaluator::ProgramEvaluator(Node root, const FeatureLibrary& library, ProgramLimits limits)
    : root_(std::move(root)), library_(library), limits_(limits) {
    (void)check_program(root_, library_, limits_);
    hash_ = program_hash(root_, library_);
}

int ProgramEvaluator::evaluate(const shogi::Position& position) const {
    const std::vector<std::int64_t> features = library_.compute(position);
    const EvalOutcome outcome = evaluate_program(root_, features, limits_.max_ops, nullptr);
    // 検査済みの式は節点数が max_ops 以下なので予算を超えない。超えた場合も探索を止めないよう0を返す。
    if (!outcome.ok)
        return 0;
    return saturate_score(outcome.value);
}

EvaluationTrace ProgramEvaluator::explain(const shogi::Position& position) const {
    EvaluationTrace trace;
    trace.features = library_.compute(position);
    const EvalOutcome outcome = evaluate_program(root_, trace.features, limits_.max_ops, &trace.entries);
    trace.ops = outcome.ops;
    trace.raw = outcome.value;
    trace.score = outcome.ok ? saturate_score(outcome.value) : 0;
    return trace;
}

Node make_pure_symbolic_reference(const FeatureLibrary& library) {
    // (own_board + own_hand - (opp_board + opp_hand)) + (own_legal - opp_legal)
    const std::size_t own_board = index_or_throw(library, "own_board_pieces");
    const std::size_t own_hand = index_or_throw(library, "own_hand_total");
    const std::size_t opp_board = index_or_throw(library, "opp_board_pieces");
    const std::size_t opp_hand = index_or_throw(library, "opp_hand_total");
    const std::size_t own_moves = index_or_throw(library, "own_legal_moves");
    const std::size_t opp_moves = index_or_throw(library, "opp_legal_moves");

    Node material = make_op(OpKind::Sub, {make_op(OpKind::Add, {make_feature(own_board), make_feature(own_hand)}),
                                          make_op(OpKind::Add, {make_feature(opp_board), make_feature(opp_hand)})});
    Node mobility = make_op(OpKind::Sub, {make_feature(own_moves), make_feature(opp_moves)});
    return make_op(OpKind::Add, {std::move(material), std::move(mobility)});
}

} // namespace kadoka::evaluation_program
