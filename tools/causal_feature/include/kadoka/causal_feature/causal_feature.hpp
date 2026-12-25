#pragma once

#include "kadoka/alpha_beta/alpha_beta_search.hpp"
#include "kadoka/position.hpp"
#include "kadoka/types.hpp"

#include <cstddef>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace kadoka::causal_feature {

/* {
  "責務": {"FeatureTerm": "評価項目の名前と重みの組を保持する"},
  "フィールド": {"name": "項目ID（material・mobility など）", "weight": "重み付き和での係数"}
} */
struct FeatureTerm {
    std::string name;
    int weight{1};
};

/* {
  "責務": {"FeatureScorer": "評価項目ごとの生の値と、項目を1つ無効化した重み付き和を提供する"},
  "フィールド": {"terms_": "項目の名前と重みの列（spec の並び順）", "evaluators_": "各項目の評価関数（重み1の単項目。terms_ と同じ順）"},
  "補足": ["spec の書式は EvalTerms（make_evaluator_from_spec）と同じで、同じ値の重み付き和を返す", "無効化は項目の寄与を0にすることで、do(特徴 := 0) の介入に当たる"]
} */
class FeatureScorer final {
  public:
    /* {
      "責務": {"from_spec": "spec から評価項目の一覧と評価関数を作る"},
      "処理": ["spec を make_evaluator_from_spec で検証する", "カンマで区切って名前と重みに分ける", "項目ごとに重み1の評価関数を作る"],
      "引数": {"spec": "名前=重み をカンマで並べた文字列（空白は許さない）"},
      "戻り値": {"scorer": "作った評価器"},
      "副作用": {},
      "エラー": {"invalid_argument": "spec が不正（make_evaluator_from_spec と同じ条件）"}
    } */
    [[nodiscard]] static FeatureScorer from_spec(std::string_view spec);

    /* {
      "責務": {"terms": "評価項目の名前と重みの一覧を返す"},
      "引数": {},
      "戻り値": {"terms": "項目の列（spec の並び順）"},
      "副作用": {},
      "エラー": {}
    } */
    [[nodiscard]] const std::vector<FeatureTerm>& terms() const noexcept;

    /* {
      "責務": {"raw_values": "局面について、各項目の重みを掛けない生の値を並べて返す"},
      "処理": ["項目ごとに重み1の評価関数で局面を評価する"],
      "引数": {"position": "評価する局面（変更しない）"},
      "戻り値": {"values": "terms と同じ順の生の値"},
      "副作用": {},
      "エラー": {}
    } */
    [[nodiscard]] std::vector<int> raw_values(const shogi::Position& position) const;

    /* {
      "責務": {"score": "局面の手番側の視点の重み付き和を返す。指定した項目の寄与を0として数える"},
      "処理": ["項目ごとに生の値に重みを掛けて足す", "ablated の項目は足さない"],
      "引数": {"position": "評価する局面（変更しない）", "ablated": "寄与を0にする項目の番号（terms の添字）。空なら無効化しない"},
      "戻り値": {"score": "手番側の視点の重み付き和"},
      "副作用": {},
      "エラー": {"invalid_argument": "ablated が terms の範囲外"}
    } */
    [[nodiscard]] int score(const shogi::Position& position, std::optional<std::size_t> ablated = std::nullopt) const;

  private:
    std::vector<FeatureTerm> terms_;
    std::vector<std::unique_ptr<alpha_beta::Evaluator>> evaluators_;
};

/* {
  "責務": {"Decision": "局面で選ばれた手と、その手を指した側の視点の評価値を保持する"},
  "フィールド": {"move": "選ばれた手", "score": "手番側の視点の評価値（指した後の局面を相手側の視点で評価して符号を反転した値）"}
} */
struct Decision {
    shogi::Move move;
    int score{0};
};

/* {
  "責務": {"decide": "合法手のうち評価値が最大の手を、1手先の評価で選ぶ"},
  "処理": ["合法手を生成する", "各手を指した後の局面を重み付き和で評価し、符号を反転する", "最初に現れた最大値の手を選ぶ（同点は生成順で先のもの）"],
  "引数": {"position": "判断する局面（変更しない）", "scorer": "評価器", "ablated": "寄与を0にする項目の番号。空なら無効化しない"},
  "戻り値": {"decision": "選ばれた手。合法手が無ければ空"},
  "副作用": {},
  "エラー": {"invalid_argument": "ablated が terms の範囲外"}
} */
[[nodiscard]] std::optional<Decision> decide(const shogi::Position& position, const FeatureScorer& scorer,
                                             std::optional<std::size_t> ablated = std::nullopt);

/* {
  "責務": {"legal_neighbors": "根の局面から、双方が合法手を1手ずつ指した合法な近傍局面を列挙する"},
  "処理": ["根の手番側の合法手を順に指す", "相手側の合法手を順に指す", "得られた局面を、指定件数に達するまで列挙する"],
  "引数": {"root": "根の局面（変更しない）", "max_count": "列挙する上限件数（1以上）"},
  "戻り値": {"neighbors": "近傍局面の列。手番は根と同じ側。相手が指せない局面は含めない"},
  "副作用": {},
  "エラー": {"invalid_argument": "max_count が0"},
  "補足": ["近傍局面は合法な局面だけを返す。相手の玉が取られる状態は合法手の生成で除かれる", "上限に達した時点で列挙を止めるため、順序は生成順に依存する"]
} */
[[nodiscard]] std::vector<shogi::Position> legal_neighbors(const shogi::Position& root, std::size_t max_count);

/* {
  "責務": {"TermEffect": "1項目の介入の結果（判断の変化数・変化率・評価との相関・値の範囲）を保持する"},
  "フィールド": {
    "name": "項目ID",
    "weight": "重み",
    "changed_count": "項目を無効化すると判断が変わった近傍の件数",
    "change_rate": "判断が変わった割合（近傍が0件なら空）",
    "correlation": "項目の生の値と評価値の Pearson 相関（値が一定、または2件未満なら空）",
    "min_value": "近傍での生の値の最小（近傍が0件なら空）",
    "max_value": "近傍での生の値の最大（近傍が0件なら空）"
  },
  "補足": ["相関が高くても判断が変わらなければ、その項目は判断の原因ではない候補になる。閾値による判定は本クラスでは行わない"]
} */
struct TermEffect {
    std::string name;
    int weight{0};
    std::size_t changed_count{0};
    std::optional<double> change_rate;
    std::optional<double> correlation;
    std::optional<int> min_value;
    std::optional<int> max_value;
};

/* {
  "責務": {"InterventionReport": "根の局面の近傍に対する項目ごとの介入結果をまとめて保持する"},
  "フィールド": {"neighbor_count": "列挙できた近傍の件数", "terms": "項目ごとの結果（scorer.terms と同じ順）"}
} */
struct InterventionReport {
    std::size_t neighbor_count{0};
    std::vector<TermEffect> terms;
};

/* {
  "責務": {"analyze_interventions": "近傍局面ごとに、各項目を無効化する介入で判断が変わるかを測り、項目ごとに集計する"},
  "処理": ["legal_neighbors で近傍を列挙する", "近傍ごとに、無効化なしの判断と項目ごとの無効化の判断を比べる", "項目ごとに変化数・変化率・生の値の範囲・評価値との相関を集計する"],
  "引数": {"root": "根の局面（変更しない）", "scorer": "評価器", "max_neighbors": "列挙する近傍の上限件数（1以上）"},
  "戻り値": {"report": "介入の結果"},
  "副作用": {},
  "エラー": {"invalid_argument": "max_neighbors が0"},
  "補足": ["判断の比較は選ばれた手の同一性で行い、評価値の差は見ない", "介入は評価関数の項目に対して行う。実際の探索結果を使う判断の因果性は対象外"]
} */
[[nodiscard]] InterventionReport analyze_interventions(const shogi::Position& root, const FeatureScorer& scorer,
                                                       std::size_t max_neighbors);

} /* namespace kadoka::causal_feature */
