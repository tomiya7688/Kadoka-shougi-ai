#pragma once
#include "kadoka/tree/pure_tree.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <map>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace kadoka::shogi::tree {

/*
{
  "責務": {
    "TreeOutcome": "1手の結果を、その手を選んだ側の視点で表す"
  },
  "処理": [
    "勝ち・負け・引き分けの3値を定める"
  ],
  "補足": [
    "引分けは出所別統計に持たないため、全体統計にのみ加算する"
  ]
}
*/
enum class TreeOutcome : std::uint8_t {
    win = 0,
    loss = 1,
    draw = 2,
};

/*
{
  "責務": {
    "TrainingStep": "対局の1手分の辺と結果を保持する"
  },
  "フィールド": {
    "edge_id": "選ばれた辺の識別子",
    "outcome": "その手を選んだ側の結果",
    "value": "評価値（-1以上1以下、その手を選んだ側の視点）"
  },
  "処理": [
    "辺と結果・評価値を対にして保持する"
  ]
}
*/
struct TrainingStep {
    std::string edge_id{};
    TreeOutcome outcome{TreeOutcome::draw};
    double value{0.0};
};

/*
{
  "責務": {
    "TrainingGame": "1局分の探索結果（根からの手順）と由来を保持する"
  },
  "フィールド": {
    "game_id": "対局識別子",
    "dataset_id": "データセット識別子",
    "source": "出所",
    "steps": "根から順に並ぶ手"
  },
  "処理": [
    "対局の由来と手順を保持する"
  ],
  "補足": [
    "同じ game_id と dataset_id の組は1回だけ加算する"
  ]
}
*/
struct TrainingGame {
    std::string game_id{};
    std::string dataset_id{};
    TreeSource source{TreeSource::self};
    std::vector<TrainingStep> steps{};
};

/*
{
  "責務": {
    "TrainingLedger": "加算済みの (game_id, dataset_id) の組を保持する"
  },
  "フィールド": {
    "applied_keys": "加算済みの組の集合",
    "value_square_sums": "要素（node:ID または edge:ID）ごと・出所ごとの評価値の二乗和（分散の算出用）"
  },
  "処理": [
    "二重加算を防ぐための加算履歴を保持する"
  ]
}
*/
struct TrainingLedger {
    std::set<std::pair<std::string, std::string>> applied_keys{};
    std::map<std::string, std::array<double, kTreeSourceCount>> value_square_sums{};
};

/*
{
  "責務": {
    "TrainingApplyResult": "対局を加算した後の木・加算履歴・件数を保持する"
  },
  "フィールド": {
    "tree": "加算後の木",
    "ledger": "加算後の履歴",
    "applied_games": "加算した対局数",
    "skipped_duplicates": "既に加算済みだったため飛ばした対局数"
  },
  "処理": [
    "呼び出し側が入力と結果を比較し、採用するかを決められるよう結果を一式で返す"
  ]
}
*/
struct TrainingApplyResult {
    PureTree tree{};
    TrainingLedger ledger{};
    std::size_t applied_games{0};
    std::size_t skipped_duplicates{0};
};

/*
{
  "責務": {
    "apply_training_games": "対局の手順を木へ出所別に加算し、加算後の木を返す"
  },
  "処理": [
    "入力の木と履歴を複製し、対局を順に検証する",
    "加算済みの (game_id, dataset_id) の組は飛ばす",
    "手順の各辺と子ノードへ、訪問・勝敗・評価値を全体と出所別に加算する",
    "加算後の木を検証して返す。途中で失敗した場合は入力を変更しない"
  ],
  "引数": {
    "tree": "加算前の木（根が設定され、手順の辺を含むこと）",
    "ledger": "加算前の加算履歴",
    "games": "加算する対局の一覧（順序どおりに加算する）"
  },
  "戻り値": [
    "加算後の木・履歴・件数"
  ],
  "エラー": [
    "空の game_id・dataset_id、空の手順、未知の辺、手順の親子関係の不整合、範囲外の評価値、根のない木は std::invalid_argument を送出する"
  ],
  "補足": [
    "評価値と結果は、その手を選んだ側の視点で与える。根から辿れない手順は拒否する"
  ]
}
*/
[[nodiscard]] TrainingApplyResult apply_training_games(const PureTree& tree, const TrainingLedger& ledger,
                                                       const std::vector<TrainingGame>& games);

} /* namespace kadoka::shogi::tree */
