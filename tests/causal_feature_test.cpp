#include "kadoka/alpha_beta/evaluation_terms.hpp"
#include "kadoka/attack.hpp"
#include "kadoka/causal_feature/causal_feature.hpp"
#include "kadoka/movegen.hpp"

#include <iostream>
#include <stdexcept>
#include <string>

namespace {

using namespace kadoka::causal_feature;
using kadoka::alpha_beta::make_evaluator_from_spec;
using kadoka::shogi::Position;

/* {
  "責務": {"require": "条件が偽なら失敗理由つきで例外を送出する"},
  "引数": {"condition": "期待条件", "message": "失敗理由"},
  "戻り値": {},
  "副作用": {},
  "エラー": {"runtime_error": "期待条件が偽"}
} */
void require(const bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

/* {
  "責務": {"rejects_spec": "spec が invalid_argument で拒否されるかを返す"},
  "引数": {"spec": "検査する spec"},
  "戻り値": {"rejected": "拒否されたら true"},
  "副作用": {},
  "エラー": {}
} */
bool rejects_spec(const std::string& spec) {
    try {
        (void)FeatureScorer::from_spec(spec);
    } catch (const std::invalid_argument&) {
        return true;
    }
    return false;
}

/* 王だけの局面（両玉は盤の中央列の端に離れて置く）。 */
const char* const kKingsOnly = "4k4/9/9/9/9/9/9/9/4K4 b - 1";

/* {
  "責務": {"test_spec_and_terms": "spec の解析と項目の並び、不正な spec の拒否を確かめる"},
  "引数": {}, "戻り値": {}, "副作用": {}, "エラー": {"runtime_error": "不一致"}
} */
void test_spec_and_terms() {
    const FeatureScorer scorer = FeatureScorer::from_spec("material=2,mobility=-1,king_safety=0");
    require(scorer.terms().size() == 3, "term count");
    require(scorer.terms()[0].name == "material" && scorer.terms()[0].weight == 2, "material term");
    require(scorer.terms()[1].name == "mobility" && scorer.terms()[1].weight == -1, "mobility term");
    require(scorer.terms()[2].name == "king_safety" && scorer.terms()[2].weight == 0, "king_safety term");
    require(rejects_spec(""), "empty spec");
    require(rejects_spec("material"), "missing weight");
    require(rejects_spec("unknown=1"), "unknown term");
    require(rejects_spec("material=1,material=2"), "duplicate term");
}

/* {
  "責務": {"test_score_matches_weighted_evaluator": "項目ごとの重み付き和が EvalTerms の重み付き和と一致し、無効化が寄与の除去になることを確かめる"},
  "引数": {}, "戻り値": {}, "副作用": {}, "エラー": {"runtime_error": "不一致"}
} */
void test_score_matches_weighted_evaluator() {
    const std::string spec = "material=3,mobility=2,piece_square=1";
    const FeatureScorer scorer = FeatureScorer::from_spec(spec);
    const auto reference = make_evaluator_from_spec(spec);
    const Position position = Position::startpos();
    require(scorer.score(position) == reference->evaluate(position), "score equals weighted sum");

    /* 無効化は、その項目の重み付きの寄与を引くことと同じ。 */
    const std::vector<int> raw = scorer.raw_values(position);
    require(scorer.score(position, 1) == scorer.score(position) - 2 * raw[1], "ablation removes contribution");
    require(scorer.score(position, std::nullopt) == scorer.score(position), "no ablation");
    bool out_of_range = false;
    try {
        (void)scorer.score(position, 3);
    } catch (const std::invalid_argument&) {
        out_of_range = true;
    }
    require(out_of_range, "ablation index out of range");
}

/* {
  "責務": {"test_decide": "1手先の評価で最大の手を選び、評価値の符号が手番側の視点であることを確かめる。無効化は寄与を0にする"},
  "引数": {}, "戻り値": {}, "副作用": {}, "エラー": {"runtime_error": "不一致"}
} */
void test_decide() {
    const FeatureScorer scorer = FeatureScorer::from_spec("material=1");
    const Position position = Position::from_sfen(kKingsOnly);
    const auto decision = decide(position, scorer);
    require(decision.has_value(), "decision exists");
    require(decision->score == 0, "kings only material is zero");
    /* 材料だけの評価で無効化すると、全手が同点になるので生成順で最初の手になる。 */
    const auto ablated = decide(position, scorer, 0);
    require(ablated.has_value(), "ablated decision exists");
    require(ablated->move.to == kadoka::shogi::generate_legal_moves(position)[0].to &&
                ablated->move.from == kadoka::shogi::generate_legal_moves(position)[0].from,
            "all-tie decision is the first generated move");
}

/* {
  "責務": {"test_neighbors_are_legal": "近傍が上限件数で止まり、どの近傍も相手の玉が取られない合法な局面で、手番が根と同じであることを確かめる"},
  "引数": {}, "戻り値": {}, "副作用": {}, "エラー": {"runtime_error": "不一致"}
} */
void test_neighbors_are_legal() {
    const Position root = Position::from_sfen(kKingsOnly);
    /* 玉だけの局面では、双方の玉の手が各5手で、全件は25件になる。 */
    const auto all = legal_neighbors(root, 1000);
    require(all.size() == 25, "full neighbor count");
    for (const Position& neighbor : all) {
        require(neighbor.side_to_move() == root.side_to_move(), "same side to move");
        require(!kadoka::shogi::is_in_check(neighbor, kadoka::shogi::opposite(neighbor.side_to_move())),
                "opponent king is not attacked");
    }
    require(legal_neighbors(root, 7).size() == 7, "limit is honored");

    bool rejected_zero = false;
    try {
        (void)legal_neighbors(root, 0);
    } catch (const std::invalid_argument&) {
        rejected_zero = true;
    }
    require(rejected_zero, "zero limit rejected");
}

/* {
  "責務": {"test_analyze_interventions": "玉だけの局面で、値が一定の項目は判断も相関も変わらないことを確かめ、報告の件数を検証する"},
  "引数": {}, "戻り値": {}, "副作用": {}, "エラー": {"runtime_error": "不一致"}
} */
void test_analyze_interventions() {
    const Position root = Position::from_sfen(kKingsOnly);
    /* material は玉だけの局面では常に0なので、無効化しても判断は変わらず、相関は未定義になる。 */
    const FeatureScorer scorer = FeatureScorer::from_spec("material=1,mobility=1");
    const InterventionReport report = analyze_interventions(root, scorer, 1000);
    require(report.neighbor_count == 25, "neighbor count in report");
    require(report.terms.size() == 2, "term count in report");

    const TermEffect& material = report.terms[0];
    require(material.name == "material", "material name");
    require(material.changed_count == 0, "constant term never changes decision");
    require(material.change_rate.has_value() && *material.change_rate == 0.0, "constant term rate");
    require(!material.correlation.has_value(), "constant term correlation undefined");
    require(material.min_value.has_value() && *material.min_value == 0, "material min");
    require(material.max_value.has_value() && *material.max_value == 0, "material max");

    const TermEffect& mobility = report.terms[1];
    require(mobility.name == "mobility" && mobility.weight == 1, "mobility name and weight");
    require(mobility.change_rate.has_value() && *mobility.change_rate >= 0.0 && *mobility.change_rate <= 1.0,
            "mobility rate within [0,1]");
    require(mobility.changed_count == static_cast<std::size_t>(*mobility.change_rate * 25.0 + 0.5),
            "mobility count matches rate");

    bool rejected_zero = false;
    try {
        (void)analyze_interventions(root, scorer, 0);
    } catch (const std::invalid_argument&) {
        rejected_zero = true;
    }
    require(rejected_zero, "zero max_neighbors rejected");
}

} /* namespace */

/* {
  "責務": {"main": "因果的な特徴介入のテストをすべて実行する"},
  "戻り値": {"exit_code": "成功は0、失敗は1"}
} */
int main() {
    try {
        test_spec_and_terms();
        test_score_matches_weighted_evaluator();
        test_decide();
        test_neighbors_are_legal();
        test_analyze_interventions();
    } catch (const std::exception& error) {
        std::cerr << "causal_feature_test failed: " << error.what() << '\n';
        return 1;
    }
    return 0;
}
