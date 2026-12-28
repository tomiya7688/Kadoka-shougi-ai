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
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace kadoka::tabu {

// 登録ID（Registry ID）の識別子
inline constexpr const char* kPureTabuSearchId = "pure_tabu_search";

/*
{
  "責務": { "SearchMethod": "根手の選び方を表す。IndexTabu が現行版（既定・対照）、StructuredTabu は構造的近傍、Random はランダム非復元（#542）" }
}
*/
enum class SearchMethod : std::uint8_t { IndexTabu, StructuredTabu, Random };

/*
{
  "責務": { "PureTabuOptions": "Tabu Searchの根手探索の設定を保持する" },
  "フィールド": {
    "seed": "候補の並べ替えに使う乱数seed",
    "neighborhood_size": "1反復で比較する候補の最大数（1以上）",
    "tenure": "選んだ候補をtabuにする反復数",
    "max_iterations": "反復の上限",
    "aspiration_on_best_update": "最良値の更新時にtabuを解除するか",
    "minimax_depth": "根手の評価に使う固定深さのminimax（既定の深さ。search の depth_limit があればそれを使う。0は既定に置き換え、上限8（#542 暫定）を超えたら上限に丸める）",
    "default_node_limit": "search の node_limit が無い時の探索ノード数の上限（暫定値。#485 で調整）",
    "method": "根手の選び方。tabu なしの比較は tenure を0にする",
    "max_evaluations": "根手の評価回数の上限（0なら無制限）",
    "stagnation_limit": "StructuredTabu の停滞による再出発までの反復数（暫定値 #542）"
  },
  "補足": ["既定値は暫定の設定。対局試験の結果で変わり得るため、変えた時は設定の hash も変える"]
}
*/
struct PureTabuOptions {
    std::uint64_t seed = 0;
    std::size_t neighborhood_size = 4;
    std::size_t tenure = 5;
    std::size_t max_iterations = 64;
    bool aspiration_on_best_update = true;
    int minimax_depth = 2;
    std::int64_t default_node_limit = 20000; // 暫定値 #485
    SearchMethod method = SearchMethod::IndexTabu;
    std::size_t max_evaluations = 0;
    std::size_t stagnation_limit = 4; // 暫定値 #542
};

/*
{
  "責務": { "TabuAnalysis": "探索結果と内部の記録を外から観測するための値（比較と試験に使う）" },
  "フィールド": {
    "search": "Engine の探索結果",
    "tabu": "根手の選択の記録",
    "root_scores": "根手（Core の合法手の列の順）ごとの評価値。未評価は空"
  }
}
*/
struct TabuAnalysis {
    shogi::SearchResult search{};
    TabuResult tabu{};
    std::vector<std::optional<int>> root_scores{};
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
  "フィールド": { "options_": "探索の設定（構築時に固定）" },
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
    //   責務: [name: Engineの表示名（Registry ID）を返す],
    //   戻り値: [name: "pure_tabu_search"],
    //   副作用: [なし],
    //   エラー: [なし]
    // }
    [[nodiscard]] std::string name() const override;

    // {
    //   責務: [search: 局面の根手をTabu Searchで選ぶ（履歴は局面1つだけとして扱う）],
    //   処理: [1: 局面だけの履歴で analyze を呼ぶ],
    //   引数: [position: 探索する局面（変更しない）] [limits: 探索の制限（node_limit・time_limit・depth_limit）],
    //   戻り値: [result: 合法手（無ければ空）・評価値（手番側の視点）・使ったノード数・深さ（評価が無ければ0）・停止理由の説明],
    //   副作用: [なし（局面は変更しない）],
    //   エラー: [なし（不正な制限は既定値に置き換える）]
    // }
    [[nodiscard]] shogi::SearchResult search(const shogi::Position& position,
                                             const shogi::SearchLimits& limits) override;

    // {
    //   責務: [search: 履歴つきの要求を受けて、履歴で千日手と連続王手を判定しながら根手を選ぶ],
    //   処理: [1: 履歴が空、または末尾が局面と一致しなければ例外にする] [2: analyze で探索する],
    //   引数: [request: 局面・制限・履歴をまとめた要求],
    //   戻り値: [result: 探索の結果],
    //   副作用: [なし],
    //   エラー: [履歴が空、または末尾が局面と一致しない時は std::invalid_argument]
    // }
    [[nodiscard]] shogi::SearchResult search(const shogi::SearchRequest& request) override;

    // {
    //   責務: [history_aware: 履歴を使う探索を実装しているかを返す],
    //   戻り値: [aware: 千日手と連続王手を履歴で判定するため true],
    //   副作用: [なし],
    //   エラー: [なし]
    // }
    [[nodiscard]] bool history_aware() const override;

    // {
    //   責務: [analyze: 履歴を根から積みながら根手を評価し、設定の方法で最良の根手を選んで記録と共に返す],
    //   引数: [position: 探索する局面] [limits: 探索の制限] [history: 初期局面から position までの局面列],
    //   戻り値: [analysis: 探索結果・選択の記録・根手の評価値],
    //   副作用: [なし],
    //   エラー: [履歴が空、または末尾が局面と一致しない時は std::invalid_argument]
    // }
    [[nodiscard]] TabuAnalysis analyze(const shogi::Position& position, const shogi::SearchLimits& limits,
                                       std::span<const shogi::Position> history) const;

  private:
    PureTabuOptions options_;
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
