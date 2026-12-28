#pragma once

#include "kadoka/engine.hpp"
#include "kadoka/rin_graph/graph_policy_value.hpp"
#include "kadoka/rin_graph/relational_gnn.hpp"

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace kadoka::shogi::rin {

/* {
  "責務": { "build_full_graph": "基本の関係グラフに利き・守り・滑り・遮蔽・玉との関係の辺を足したグラフを作る" },
  "処理": ["build_position_graph の辺の後ろに build_relation_edges の辺を順に追加する"],
  "引数": { "position": "元になる局面（読み取り専用）" },
  "戻り値": { "graph": "全8種の関係を持つ決定的な PositionGraph" }
}
*/
PositionGraph build_full_graph(const Position& position);

/* {
  "責務": { "RinLayer": "方策と探索の切り分け（Raw / Integrated / Full）を表す" },
  "値": {
    "Raw": "GNN の方策 logit が最大の合法手を選ぶ",
    "Integrated": "方策の確率と1手先の value を合成して選ぶ",
    "Full": "方策で手を並べ、葉を value で評価する反復深化の alpha-beta 探索で選ぶ"
  }
}
*/
enum class RinLayer : std::uint8_t {
    Raw,
    Integrated,
    Full,
};

/* {
  "責務": { "RinConfig": "熊のリンの着手器の設定を保持する" },
  "フィールド": {
    "gnn": "関係別メッセージ伝播の設定（既定は全8関係を有効にする）",
    "pooling": "value の pooling 方式",
    "layer": "Raw / Integrated / Full",
    "policy_weight": "Integrated で方策の確率に掛ける重み。暫定値で実測後に決める（#403）",
    "default_depth": "Full で深さの指定が無い時の深さ。暫定値で実測後に決める（#403）"
  }
}
*/
struct RinConfig {
    RelationalGnnConfig gnn{16, 2, 1, 0.1F, {true, true, true, true, true, true, true, true}};
    ValuePooling pooling{ValuePooling::Mean};
    RinLayer layer{RinLayer::Raw};
    double policy_weight{1.0}; // 暫定値 (#403)
    unsigned default_depth{2}; // 暫定値 (#403)
};

/* {
  "責務": { "RinPreset": "Pure / Reference の固定した構成1件を表す（#317）" },
  "フィールド": {
    "machine_name": "機械名（pure_*_v1）",
    "layer": "使う層",
    "relations": "関係の種類ごとに使うかどうか"
  }
}
*/
struct RinPreset {
    std::string_view machine_name;
    RinLayer layer{RinLayer::Raw};
    std::array<bool, kEdgeTypeCount> relations{};
};

/* {
  "責務": { "rin_pure_presets": "Pure / Reference の4構成を固定の順で返す" },
  "戻り値": {
    "presets": "pure_relational_gnn_v1・pure_attack_graph_v1・pure_graph_policy_value_v1・pure_graph_guided_search_v1"
  }
}
*/
const std::array<RinPreset, 4>& rin_pure_presets();

/* {
  "責務": { "rin_config_from_preset": "機械名から着手器の設定を作る" },
  "引数": { "machine_name": "rin_pure_presets の機械名" },
  "戻り値": { "config": "一致した構成の設定。無ければ nullopt" }
}
*/
std::optional<RinConfig> rin_config_from_preset(std::string_view machine_name);

/* {
  "責務": { "RinEngine": "熊のリンのグラフと頭を Core の Engine 契約へ接続する着手器" },
  "処理": [
    "合法手は Core の generate_legal_moves、終局は adjudicate_terminal_position に任せる",
    "同点は合法手の列で先の手を選ぶ"
  ],
  "フィールド": { "config_": "設定", "gnn_": "符号化器", "head_": "方策と value の頭" },
  "補足": ["重みは学習していない。千日手の判定と Registry への登録は未接続（#205）"]
}
*/
class RinEngine : public Engine {
  public:
    /* {
      "責務": { "RinEngine": "設定から着手器を作る" },
      "引数": { "config": "着手器の設定" },
      "エラー": { "std::invalid_argument": "hidden_dim または layers が0の時" }
    }
    */
    explicit RinEngine(RinConfig config = {});

    /* {
      "責務": { "name": "層を含む着手器の名前を返す" },
      "戻り値": { "name": "rin_raw / rin_integrated / rin_full" }
    }
    */
    [[nodiscard]] std::string name() const override;

    using Engine::search;

    /* {
      "責務": { "search": "局面の着手を層の方式で選ぶ" },
      "処理": [
        "合法手が無ければ投了を返す",
        "Raw・Integrated は深さと時間の制限を使わない",
        "Full は深さ・ノード数・時間の制限まで反復深化し、最後に完了した深さの手を返す（未完了なら方策の手）"
      ],
      "引数": { "position": "探索対象の局面", "limits": "時間・ノード・深さの制限" },
      "戻り値": { "result": "手、評価値、ノード数、深さ、停止理由を含む info" }
    }
    */
    [[nodiscard]] SearchResult search(const Position& position, const SearchLimits& limits) override;

    /* {
      "責務": { "value_for_mover": "局面の手番側から見た value（勝率-負率）を返す" },
      "引数": { "position": "評価する局面" },
      "戻り値": { "value": "[-1, 1]。合法手が無い局面は終局の判定に従う" }
    }
    */
    [[nodiscard]] double value_for_mover(const Position& position) const;

  private:
    RinConfig config_;
    RelationalGnn gnn_;
    GraphPolicyValueHead head_;
};

} // namespace kadoka::shogi::rin
