#pragma once

// {
//   責務: [地下鉄言霊線の公式AIを Core の Engine として動かす。合法手・終局判定は Core に従い、地下鉄の路線評価は安全床の内側でだけ加点する（Issue #338）],
//   依存: [kadoka_shogi_core（合法手・局面遷移）] [kadoka_shogi_alpha_beta（評価関数と詰み点）] [kadoka_shogi_best_manifest（競技個体）] [territory・route_planner（地下鉄の特徴量と路線）]
// }

#include "kadoka/best/participant_registry.hpp"
#include "kadoka/engine.hpp"
#include "kadoka/subway/route_planner.hpp"
#include "kadoka/subway/territory.hpp"

#include <cstdint>
#include <string>

namespace kadoka::shogi::subway {

/*
{
  "責務": { "SubwayVariant": "地下鉄言霊線の版を表す（Issue #338 の Reference 比較用）" },
  "値": {
    "Territory": "統合版（Route Planner の加点 + Subway Territory の親和性の加点）。pure_subway_territory_v1",
    "RoutePlannerOnly": "Route Planner だけの版（Territory の親和性を使わない）。pure_subway_route_planner_v1"
  },
  "補足": ["Book だけの版（pure_subway_rook_book_v1）は subway_book が別の Engine として提供する"]
}
*/
enum class SubwayVariant : std::uint8_t {
    Territory,
    RoutePlannerOnly,
};

/*
{
  "責務": { "SubwayOptions": "地下鉄言霊線の探索の設定を保持する" },
  "フィールド": {
    "variant": "版（統合または Route Planner だけ）",
    "depth": "根手の評価に使う固定深さの minimax（search の depth_limit があればそれを使う）。初期値 #338",
    "default_node_limit": "search の node_limit が無い時の探索ノード数の上限。初期値 #338",
    "route_bonus_cap_cp": "路線の加点の上限（cp）。初期値 #338",
    "route_score_divisor": "RouteScore を cp にする除数。初期値 #338",
    "affinity_cap_cp": "Territory の親和性の加点の上限（cp）。初期値 #338",
    "safety_margin_cp": "安全床。最善の評価からこの cp 以上下回る手は、路線の加点があっても選ばない。初期値 #338",
    "weights": "RouteScore の重み"
  },
  "補足": ["既定値は初期値。変えた時は設定の hash も変わる"]
}
*/
struct SubwayOptions {
    SubwayVariant variant{SubwayVariant::Territory};
    int depth{2};                            // 初期値 #338
    std::int64_t default_node_limit{200000}; // 初期値 #338
    int route_bonus_cap_cp{100};             // 初期値 #338
    int route_score_divisor{10};             // 初期値 #338
    int affinity_cap_cp{50};                 // 初期値 #338
    int safety_margin_cp{150};               // 初期値 #338
    RouteWeights weights{};
};

/*
{
  "責務": { "SubwayEngine": "地下鉄言霊線の公式AIを Core の Engine として動かす" },
  "処理": [
    "合法手を生成し、無ければ詰みの評価を返す",
    "各根手を固定深さの minimax で評価する（ノード上限と時間上限を超えたら、その根手は捨てる）",
    "根手ごとに、指した後の局面の最良路線（と Territory の親和性）を加点として足す。加点は上限で切る",
    "安全床: 最善の材料評価から safety_margin_cp 以上下回る手は選ばない",
    "上限で評価が1つも終わらなければ、合法手の先頭を返す（合法 fallback）"
  ],
  "フィールド": { "options_": "探索の設定（構築時に固定）" },
  "補足": [
    "評価器は alpha_beta::MaterialEvaluator に固定する",
    "局面の状態は持たない。探索ごとに Territory と Route を作り直す"
  ]
}
*/
class SubwayEngine final : public shogi::Engine {
  public:
    using shogi::Engine::search;

    // {
    //   責務: [SubwayEngine: 探索の設定を保持して探索器を作る],
    //   引数: [options: 探索の設定],
    //   戻り値: [engine: 作った探索器],
    //   副作用: [なし],
    //   エラー: [depth が1未満、default_node_limit が1未満、各上限・除数・margin が範囲外なら invalid_argument]
    // }
    explicit SubwayEngine(SubwayOptions options = {});

    // {
    //   責務: [name: Engine の表示名（Registry ID）を返す],
    //   戻り値: [name: 版に対応する ID（pure_subway_territory_v1 または pure_subway_route_planner_v1）],
    //   副作用: [なし],
    //   エラー: [なし]
    // }
    [[nodiscard]] std::string name() const override;

    // {
    //   責務: [search: 局面の根手を地下鉄言霊線の評価で選ぶ],
    //   処理: [1: 合法手を生成する] [2: 根手を minimax で評価する（予算切れなら途中まで）] [3: 指した後の路線の加点を足す] [4: 安全床の内側で最良を選ぶ],
    //   引数: [position: 探索する局面（変更しない）] [limits: 探索の制限（node_limit・time_limit・depth_limit）],
    //   戻り値: [result: 合法手（無ければ空）・評価値（手番側の視点）・ノード数・深さ・説明],
    //   副作用: [なし（局面は変更しない）],
    //   エラー: [なし（不正な制限は既定値に置き換える）]
    // }
    [[nodiscard]] shogi::SearchResult search(const shogi::Position& position,
                                             const shogi::SearchLimits& limits) override;

  private:
    SubwayOptions options_;
};

/*
{
  "責務": { "make_subway_participant": "設定から Registry に登録する地下鉄言霊線の競技個体を作る" },
  "引数": { "options": "探索の設定（版を含む）" },
  "戻り値": { "participant": "family・model・設定 hash と ID を設定した個体" },
  "補足": ["版ごとに ID が変わる。Book 版は make_subway_book_participant が作る"]
}
*/
[[nodiscard]] kadoka::best::Participant make_subway_participant(const SubwayOptions& options = {});

} // namespace kadoka::shogi::subway
