#include "kadoka/causal_feature/causal_feature.hpp"

#include "kadoka/alpha_beta/evaluation_terms.hpp"
#include "kadoka/movegen.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <utility>

namespace kadoka::causal_feature {

namespace {

using alpha_beta::Evaluator;
using alpha_beta::make_evaluator_from_spec;
using shogi::Move;
using shogi::Position;

/* {
  "責務": {"same_move": "2つの手が同じ手かを返す"},
  "引数": {"a": "比較する手", "b": "比較する手"},
  "戻り値": {"same": "始点・終点・打つ駒・成りが一致すれば true"},
  "副作用": {},
  "エラー": {}
} */
bool same_move(const Move& a, const Move& b) {
    return a.from == b.from && a.to == b.to && a.drop_piece == b.drop_piece && a.promote == b.promote;
}

/* {
  "責務": {"same_decision": "2つの判断が同じ手を選んだかを返す"},
  "処理": ["両方とも手が無ければ同じ", "片方だけ手が無ければ違う", "両方あれば手の同一性を比べる"],
  "引数": {"a": "比較する判断", "b": "比較する判断"},
  "戻り値": {"same": "同じ手を選んでいれば true"},
  "副作用": {},
  "エラー": {}
} */
bool same_decision(const std::optional<Decision>& a, const std::optional<Decision>& b) {
    if (!a || !b)
        return !a && !b;
    return same_move(a->move, b->move);
}

/* {
  "責務": {"pearson": "2つの系列の Pearson 相関を返す"},
  "処理": ["平均を求める", "偏差の積と偏差の二乗の和を求める", "どちらかの分散が0なら未定義として空を返す"],
  "引数": {"xs": "生の値の系列", "ys": "評価値の系列（xs と同じ長さ）"},
  "戻り値": {"correlation": "相関係数。2件未満または分散が0なら空"},
  "副作用": {},
  "エラー": {}
} */
std::optional<double> pearson(const std::vector<int>& xs, const std::vector<double>& ys) {
    const std::size_t n = xs.size();
    if (n < 2)
        return std::nullopt;
    double mean_x = 0.0;
    double mean_y = 0.0;
    for (std::size_t i = 0; i < n; ++i) {
        mean_x += xs[i];
        mean_y += ys[i];
    }
    mean_x /= static_cast<double>(n);
    mean_y /= static_cast<double>(n);

    double sxx = 0.0;
    double syy = 0.0;
    double sxy = 0.0;
    for (std::size_t i = 0; i < n; ++i) {
        const double dx = xs[i] - mean_x;
        const double dy = ys[i] - mean_y;
        sxx += dx * dx;
        syy += dy * dy;
        sxy += dx * dy;
    }
    /* 分散が0の系列は相関が定まらないので、空を返して未定義を表す。 */
    if (sxx == 0.0 || syy == 0.0)
        return std::nullopt;
    return sxy / std::sqrt(sxx * syy);
}

} /* namespace */

/* {
  "責務": {"from_spec": "spec から評価項目の一覧と評価関数を作る"},
  "処理": ["spec を make_evaluator_from_spec で検証する", "カンマで区切って名前と重みに分ける", "項目ごとに重み1の評価関数を作る"],
  "引数": {"spec": "名前=重み をカンマで並べた文字列（空白は許さない）"},
  "戻り値": {"scorer": "作った評価器"},
  "副作用": {},
  "エラー": {"invalid_argument": "spec が不正（make_evaluator_from_spec と同じ条件）"}
} */
FeatureScorer FeatureScorer::from_spec(const std::string_view spec) {
    /* 不正な spec はここで invalid_argument として弾く。 */
    (void)make_evaluator_from_spec(spec);

    FeatureScorer scorer;
    std::size_t begin = 0;
    while (begin <= spec.size()) {
        const std::size_t comma = spec.find(',', begin);
        const std::string_view item = spec.substr(begin, comma == std::string_view::npos ? comma : comma - begin);
        const std::size_t equal = item.find('=');
        const std::string name(item.substr(0, equal));
        const int weight = std::stoi(std::string(item.substr(equal + 1)));

        /* 項目の生の値を得るため、重み1の単項目の評価器を作る。 */
        std::unique_ptr<alpha_beta::WeightedEvaluator> single = make_evaluator_from_spec(name + "=1");
        scorer.terms_.push_back(FeatureTerm{name, weight});
        scorer.evaluators_.push_back(std::move(single));

        if (comma == std::string_view::npos)
            break;
        begin = comma + 1;
    }
    return scorer;
}

/* {
  "責務": {"terms": "評価項目の名前と重みの一覧を返す"},
  "引数": {},
  "戻り値": {"terms": "項目の列（spec の並び順）"},
  "副作用": {},
  "エラー": {}
} */
const std::vector<FeatureTerm>& FeatureScorer::terms() const noexcept {
    return terms_;
}

/* {
  "責務": {"raw_values": "局面について、各項目の重みを掛けない生の値を並べて返す"},
  "処理": ["項目ごとに重み1の評価関数で局面を評価する"],
  "引数": {"position": "評価する局面（変更しない）"},
  "戻り値": {"values": "terms と同じ順の生の値"},
  "副作用": {},
  "エラー": {}
} */
std::vector<int> FeatureScorer::raw_values(const Position& position) const {
    std::vector<int> values;
    values.reserve(evaluators_.size());
    for (const auto& evaluator : evaluators_)
        values.push_back(evaluator->evaluate(position));
    return values;
}

/* {
  "責務": {"score": "局面の手番側の視点の重み付き和を返す。指定した項目の寄与を0として数える"},
  "処理": ["項目ごとに生の値に重みを掛けて足す", "ablated の項目は足さない"],
  "引数": {"position": "評価する局面（変更しない）", "ablated": "寄与を0にする項目の番号（terms の添字）。空なら無効化しない"},
  "戻り値": {"score": "手番側の視点の重み付き和"},
  "副作用": {},
  "エラー": {"invalid_argument": "ablated が terms の範囲外"}
} */
int FeatureScorer::score(const Position& position, const std::optional<std::size_t> ablated) const {
    if (ablated && *ablated >= terms_.size())
        throw std::invalid_argument("無効化する項目の番号が範囲外です");

    int total = 0;
    for (std::size_t i = 0; i < evaluators_.size(); ++i) {
        if (ablated && *ablated == i)
            continue;
        total += terms_[i].weight * evaluators_[i]->evaluate(position);
    }
    return total;
}

/* {
  "責務": {"decide": "合法手のうち評価値が最大の手を、1手先の評価で選ぶ"},
  "処理": ["合法手を生成する", "各手を指した後の局面を重み付き和で評価し、符号を反転する", "最初に現れた最大値の手を選ぶ（同点は生成順で先のもの）"],
  "引数": {"position": "判断する局面（変更しない）", "scorer": "評価器", "ablated": "寄与を0にする項目の番号。空なら無効化しない"},
  "戻り値": {"decision": "選ばれた手。合法手が無ければ空"},
  "副作用": {},
  "エラー": {"invalid_argument": "ablated が terms の範囲外"}
} */
std::optional<Decision> decide(const Position& position, const FeatureScorer& scorer,
                               const std::optional<std::size_t> ablated) {
    std::optional<Decision> best;
    for (const Move& move : shogi::generate_legal_moves(position)) {
        /* 指した後は相手側の視点になるので、符号を反転して手番側の視点にそろえる。 */
        const int score = -scorer.score(position.after_move(move), ablated);
        if (!best || score > best->score)
            best = Decision{move, score};
    }
    return best;
}

/* {
  "責務": {"legal_neighbors": "根の局面から、双方が合法手を1手ずつ指した合法な近傍局面を列挙する"},
  "処理": ["根の手番側の合法手を順に指す", "相手側の合法手を順に指す", "得られた局面を、指定件数に達するまで列挙する"],
  "引数": {"root": "根の局面（変更しない）", "max_count": "列挙する上限件数（1以上）"},
  "戻り値": {"neighbors": "近傍局面の列。手番は根と同じ側。相手が指せない局面は含めない"},
  "副作用": {},
  "エラー": {"invalid_argument": "max_count が0"},
  "補足": ["近傍局面は合法な局面だけを返す。相手の玉が取られる状態は合法手の生成で除かれる", "上限に達した時点で列挙を止めるため、順序は生成順に依存する"]
} */
std::vector<Position> legal_neighbors(const Position& root, const std::size_t max_count) {
    if (max_count == 0)
        throw std::invalid_argument("近傍の上限件数は1以上が必要です");

    std::vector<Position> neighbors;
    for (const Move& own : shogi::generate_legal_moves(root)) {
        const Position after_own = root.after_move(own);
        /* 相手の合法手が無い局面は、手番が根と同じ近傍にならないので含めない。 */
        for (const Move& reply : shogi::generate_legal_moves(after_own)) {
            neighbors.push_back(after_own.after_move(reply));
            if (neighbors.size() >= max_count)
                return neighbors;
        }
    }
    return neighbors;
}

/* {
  "責務": {"analyze_interventions": "近傍局面ごとに、各項目を無効化する介入で判断が変わるかを測り、項目ごとに集計する"},
  "処理": ["legal_neighbors で近傍を列挙する", "近傍ごとに、無効化なしの判断と項目ごとの無効化の判断を比べる", "項目ごとに変化数・変化率・生の値の範囲・評価値との相関を集計する"],
  "引数": {"root": "根の局面（変更しない）", "scorer": "評価器", "max_neighbors": "列挙する近傍の上限件数（1以上）"},
  "戻り値": {"report": "介入の結果"},
  "副作用": {},
  "エラー": {"invalid_argument": "max_neighbors が0"},
  "補足": ["判断の比較は選ばれた手の同一性で行い、評価値の差は見ない", "介入は評価関数の項目に対して行う。実際の探索結果を使う判断の因果性は対象外"]
} */
InterventionReport analyze_interventions(const Position& root, const FeatureScorer& scorer,
                                         const std::size_t max_neighbors) {
    const std::vector<Position> neighbors = legal_neighbors(root, max_neighbors);
    const std::size_t term_count = scorer.terms().size();

    /* 項目ごとの生の値の系列と、近傍ごとの評価値の系列。 */
    std::vector<std::vector<int>> values(term_count);
    std::vector<double> scores;
    std::vector<std::size_t> changed(term_count, 0);

    for (const Position& neighbor : neighbors) {
        const std::vector<int> raw = scorer.raw_values(neighbor);
        for (std::size_t k = 0; k < term_count; ++k)
            values[k].push_back(raw[k]);
        scores.push_back(static_cast<double>(scorer.score(neighbor)));

        /* 無効化なしの判断と、項目ごとに無効化した判断を比べる。 */
        const std::optional<Decision> base = decide(neighbor, scorer);
        for (std::size_t k = 0; k < term_count; ++k) {
            if (!same_decision(base, decide(neighbor, scorer, k)))
                ++changed[k];
        }
    }

    InterventionReport report;
    report.neighbor_count = neighbors.size();
    for (std::size_t k = 0; k < term_count; ++k) {
        TermEffect effect;
        effect.name = scorer.terms()[k].name;
        effect.weight = scorer.terms()[k].weight;
        effect.changed_count = changed[k];
        if (!values[k].empty()) {
            effect.change_rate = static_cast<double>(changed[k]) / static_cast<double>(values[k].size());
            effect.min_value = *std::min_element(values[k].begin(), values[k].end());
            effect.max_value = *std::max_element(values[k].begin(), values[k].end());
        }
        effect.correlation = pearson(values[k], scores);
        report.terms.push_back(std::move(effect));
    }
    return report;
}

} /* namespace kadoka::causal_feature */
