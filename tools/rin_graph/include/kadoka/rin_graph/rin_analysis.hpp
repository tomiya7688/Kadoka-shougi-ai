#pragma once

#include "kadoka/position.hpp"
#include "kadoka/rin_graph/graph_schema.hpp"
#include "kadoka/rin_graph/relational_gnn.hpp"

#include <array>
#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

namespace kadoka::shogi::rin {

/* {
  "責務": { "effective_rank": "ノード埋め込みの実効ランク（共分散の固有値の参加率）を返す" },
  "処理": ["列ごとの平均を引いて共分散 C を作る", "(tr C)^2 / tr(C C) を返す"],
  "引数": { "embeddings": "ノード数 x 次元の埋め込み" },
  "戻り値": { "rank": "0 以上、次元数以下。ノードが2個未満か分散が0の時は 0" },
  "エラー": { "std::invalid_argument": "行の次元が揃っていない時" }
}
*/
double effective_rank(const NodeEmbeddings& embeddings);

/* {
  "責務": { "DepthSample": "メッセージ伝播の層数1つの計測値を保持する" },
  "フィールド": {
    "layers": "層数",
    "mean_pairwise_distance": "全ノード対の距離の平均（over-smoothing の指標）",
    "effective_rank": "実効ランク"
  }
}
*/
struct DepthSample {
    std::size_t layers{0};
    double mean_pairwise_distance{0.0};
    double effective_rank{0.0};
};

/* {
  "責務": { "depth_sweep": "層数 2/4/6/8 の over-smoothing の指標を測る" },
  "引数": { "graph": "対象のグラフ", "config": "層数以外の設定" },
  "戻り値": { "samples": "層数の昇順の4件" },
  "エラー": { "std::invalid_argument": "hidden_dim が0の時" }
}
*/
std::array<DepthSample, 4> depth_sweep(const PositionGraph& graph, RelationalGnnConfig config);

/* {
  "責務": { "edge_type_name": "関係の種類の表示名を返す" },
  "引数": { "type": "関係の種類" },
  "戻り値": { "name": "大文字の名前（例: SLIDING_RAY）" }
}
*/
std::string_view edge_type_name(EdgeType type);

/* {
  "責務": { "ChallengeEdge": "課題の局面で確認する辺1本を升の座標で表す" },
  "フィールド": {
    "type": "関係の種類",
    "source": "始点の駒の升（HAND_CAN_DROP では未使用）",
    "target": "終点の升（駒が終点の関係ではその駒の升）",
    "expected": "辺がある事を期待するなら true、無い事を期待するなら false"
  }
}
*/
struct ChallengeEdge {
    EdgeType type{EdgeType::Attacks};
    Square source{};
    Square target{};
    bool expected{true};
};

/* {
  "責務": { "ChallengeCase": "GNN 固有の課題1件を保持する" },
  "フィールド": {
    "name": "課題の名前",
    "sfen": "固定局面",
    "edges": "確認する辺"
  }
}
*/
struct ChallengeCase {
    std::string_view name;
    std::string_view sfen;
    std::vector<ChallengeEdge> edges;
};

/* {
  "責務": { "rin_challenge_suite": "GNN 固有の7課題を固定の順で返す" },
  "戻り値": { "cases": "長射線・遮蔽の除去・遠い守り・ピン形・駒打ち・玉の攻め網・疎な戦術関係" }
}
*/
const std::vector<ChallengeCase>& rin_challenge_suite();

/* {
  "責務": { "ChallengeResult": "課題1件の判定を保持する" },
  "フィールド": {
    "name": "課題の名前",
    "represented": "期待する辺の有無がすべて一致したか",
    "contribution": "最初の辺の関係を無効にした時の埋め込みの変化量"
  }
}
*/
struct ChallengeResult {
    std::string_view name;
    bool represented{false};
    double contribution{0.0};
};

/* {
  "責務": { "run_challenge": "課題1件のグラフ表現と関係の寄与を判定する" },
  "引数": { "challenge": "課題", "config": "GNN の設定" },
  "戻り値": { "result": "判定" },
  "補足": ["学習していない重みの判定なので、着手の正しさは見ない"]
}
*/
ChallengeResult run_challenge(const ChallengeCase& challenge, const RelationalGnnConfig& config);

/* {
  "責務": { "rin_dashboard_json": "Rin Dashboard が表示する値を JSON にする（GUI への接続は #323）" },
  "処理": [
    "ノードと辺の種類別の数、関係別の寄与、層数別の指標を出す",
    "グラフ構築と符号化の時間を1回ずつ測る（CPU の参考値）",
    "升を持つ辺の重ね表示用の一覧を出す",
    "対局で決まる Raw / Full のレーティングは null にする"
  ],
  "引数": { "position": "表示する局面", "config": "GNN の設定" },
  "戻り値": { "json": "1行の JSON" }
}
*/
std::string rin_dashboard_json(const Position& position, const RelationalGnnConfig& config);

} // namespace kadoka::shogi::rin
