#pragma once

// {
//   責務: [Tabu Searchの根手探索をCoreのEngineとして動かすadapterと、Registry登録用の個体情報を提供する],
//   依存: [kadoka_shogi_core（合法手・局面遷移）] [kadoka_shogi_alpha_beta（評価関数の境界と詰み点）] [kadoka_shogi_best_manifest（競技個体）]
// }

#include "kadoka/best/participant_registry.hpp"
#include "kadoka/engine.hpp"
#include "kadoka/tabu/tabu_search.hpp"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace kadoka::tabu {

// 登録ID（Registry ID）の識別子
inline constexpr const char* kPureTabuSearchId = "pure_tabu_search";

/*
{
  "責務": { "PureTabuOptions": "Tabu Searchの根手探索の設定を保持する" },
  "フィールド": {
    "seed": "候補の並べ替えに使う乱数seed",
    "neighborhood_size": "1反復で比較する候補の最大数（1以上）。既定値は仮の値（#485）",
    "tenure": "選んだ候補をtabuにする反復数",
    "max_iterations": "反復の上限。既定値は仮の値（#485）",
    "aspiration_on_best_update": "最良値の更新時にtabuを解除するか",
    "minimax_depth": "根手の評価に使う固定深さのminimax（既定の深さ。search の depth_limit があればそれを使う）。既定値は仮の値（#485）",
    "default_node_limit": "search の node_limit が無い時の探索ノード数の上限（暫定値。#485 で調整）",
    "cancel_check": "外部からの中断を問い合わせる関数。true を返すと探索を止める。未実装（依存: #305）。SearchLimits に cancel が無いため、現時点では呼び出し側が直接設定する。既定は空（中断なし）"
  },
  "補足": ["既定値は暫定の設定（#485）。対局試験の結果で変わり得るため、変えた時は設定の hash も変える","cancel_check は設定の hash に含めない（結果の再現性を変えない中断用の口）"]
}
*/
struct PureTabuOptions {
    std::uint64_t seed = 0;
    std::size_t neighborhood_size = 4; // 仮の値（#485）
    std::size_t tenure = 5;
    std::size_t max_iterations = 64; // 仮の値（#485）
    bool aspiration_on_best_update = true;
    int minimax_depth = 2;                   // 仮の値（#485）
    std::int64_t default_node_limit = 20000; // 暫定値 #485
    std::function<bool()> cancel_check{}; // 未実装（依存: #305）。SearchLimits に cancel が無いための口
};

/*
{
  "責務": { "PureTabuSearchEngine": "Tabu Searchの根手探索をCoreのEngineとして動かす。合法手・終局判定はCoreに従い、独自の合法手生成をしない" },
  "処理": [
    "合法手を生成し、無ければ投了相当の結果を返す",
    "各根手を固定深さのminimaxで評価する（ノード上限と時間上限を超えたら評価を捨てて止める）",
    "評価を run_tabu_search に渡して最良の根手を得る",
    "評価が1つも終わらなければ最初の合法手を返す（合法fallback）"
  ],
  "フィールド": {
    "options_": "探索の設定（構築時に固定）",
    "last_best_history_": "直前の search で得た最良評価値の推移（収束の記録）"
  },
  "補足": [
    "評価器は alpha_beta::MaterialEvaluator に固定する（対照群と同じ評価器）",
    "相手の協力を前提にしない。手番側の視点のスコアを返す"
  ]
}
*/
class PureTabuSearchEngine final : public shogi::Engine {
  public:
    using shogi::Engine::search;

    // {
    //   責務: [PureTabuSearchEngine: 探索の設定を保持して探索器を作る],
    //   引数: [options: 探索の設定],
    //   戻り値: [engine: 作った探索器],
    //   副作用: [なし],
    //   エラー: [neighborhood_size が0、minimax_depth が1未満、default_node_limit が1未満ならinvalid_argument]
    // }
    explicit PureTabuSearchEngine(PureTabuOptions options = {});

    // {
    //   責務: [last_best_history: 直前の search の最良評価値の推移（収束の記録）を返す],
    //   戻り値: [history: 各反復の終わりの最良評価値。直前の search が無ければ空],
    //   副作用: [なし],
    //   エラー: [なし]
    // }
    [[nodiscard]] const std::vector<int>& last_best_history() const noexcept;

    // {
    //   責務: [name: Engineの表示名（Registry ID）を返す],
    //   戻り値: [name: "pure_tabu_search"],
    //   副作用: [なし],
    //   エラー: [なし]
    // }
    [[nodiscard]] std::string name() const override;

    // {
    //   責務: [search: 局面の根手をTabu Searchで選ぶ],
    //   処理: [1: 合法手を生成する] [2: 根手の評価をrun_tabu_searchに任せる] [3: 最良の根手と評価値を返す] [4: 最良評価値の推移を記録する],
    //   引数: [position: 探索する局面（変更しない）] [limits: 探索の制限（node_limit・time_limit・depth_limit）],
    //   戻り値: [result: 合法手（無ければ空）・評価値（手番側の視点）・使ったノード数・深さ・停止理由の説明],
    //   副作用: [なし（局面は変更しない）。直前の収束の記録 last_best_history_ を書き換える],
    //   エラー: [なし（不正な制限は既定値に置き換える）]
    // }
    [[nodiscard]] shogi::SearchResult search(const shogi::Position& position,
                                             const shogi::SearchLimits& limits) override;

  private:
    PureTabuOptions options_;
    std::vector<int> last_best_history_{};
};

// {
//   責務: [make_pure_tabu_participant: Registryに登録する pure_tabu_search の競技個体を作る],
//   引数: [なし],
//   戻り値: [participant: family・model・設定hashとIDを設定した個体],
//   副作用: [なし],
//   エラー: [なし]
// }
[[nodiscard]] kadoka::best::Participant make_pure_tabu_participant();

} // namespace kadoka::tabu
