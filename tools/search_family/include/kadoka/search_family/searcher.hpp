#pragma once

// {
//   責務: [探索ファミリ（Alpha-Beta・MCTS・Expectimax・Beam）に共通の設定・停止条件・結果の契約（Searcher v1）を提供する],
//   依存: [標準ライブラリのみ]
// }

#include <cstdint>
#include <optional>
#include <string>

namespace kadoka::search_family {

// {
//   責務: [SearchFamily: 探索の方式の種類を表す],
//   補足: [AlphaBeta: Minimax/NegaMax/Alpha-Beta（反復深化）。Mcts: MCTS/UCT/PUCT。Expectimax: chance-node を含む期待値探索。BeamBestFirst: Beam/best-first。v1 で実装があるのは AlphaBeta だけ（他は #210 の残件）]
// }
enum class SearchFamily { AlphaBeta, Mcts, Expectimax, BeamBestFirst };

// {
//   責務: [StopReason: 探索が止まった理由を表す],
//   補足: [Completed: 最大の深さまで完了した。NodeLimit: ノード上限で止まった。TimeLimit: 時間上限で止まった。NoAction: 合法手が無く、指す手が無い]
// }
enum class StopReason { Completed, NodeLimit, TimeLimit, NoAction };

// {
//   責務: [ComputeBudget: 1回の探索に使ってよい計算量の上限を保持する],
//   フィールド: [node_limit: 探索ノード数の上限（1以上、既定1000000）] [time_limit_ms: 時間の上限（ミリ秒、1以上。空なら時間制限なし。既定は空）],
//   補足: [MCTS の反復回数や Beam の幅は、v1 では対象外（#210 の残件で、node_limit を流用するかを決める）]
// }
struct ComputeBudget {
    std::int64_t node_limit = 1000000;
    std::optional<std::int64_t> time_limit_ms{};
};

// {
//   責務: [SearchSettings: 探索ファミリ共通の設定（方式・最大の深さ・計算量の上限）を保持する],
//   フィールド: [family: 探索の方式（Searcher の family() と一致すること）] [max_depth: 最大の深さ（1以上、既定3）] [budget: 計算量の上限]
// }
struct SearchSettings {
    SearchFamily family = SearchFamily::AlphaBeta;
    int max_depth = 3;
    ComputeBudget budget{};
};

// {
//   責務: [validate_settings: 共通設定の値域を検査し、不正なら例外を投げる],
//   処理: [1: max_depth が1以上か確かめる] [2: node_limit が1以上か確かめる] [3: time_limit_ms が指定されていれば1以上か確かめる],
//   引数: [settings: 検査する設定],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [値域外なら invalid_argument]
// }
void validate_settings(const SearchSettings& settings);

// {
//   責務: [SearchReport: 探索の結果（指す手・評価値・深さ・停止理由・完了率・信頼度）を保持する],
//   フィールド: [best_action: 指す手（無ければ空）] [score: 評価値（手番側の視点）] [depth_reached: 完了した最大の深さ] [nodes: 探索したノード数]
//   [completion_ratio: depth_reached / max_depth（0以上1以下）。探索がどこまで進んだかを表し、正しさの確率ではない]
//   [confidence: 信頼度（0以上1以下）。family が校正済みの値を出す時だけ入る。v1 の AlphaBeta は空（#210 の baseline で定義する）]
//   [stop_reason: 探索が止まった理由]
// }
template <class Action> struct SearchReport {
    std::optional<Action> best_action{};
    double score = 0.0;
    int depth_reached = 0;
    std::uint64_t nodes = 0;
    double completion_ratio = 0.0;
    std::optional<double> confidence{};
    StopReason stop_reason = StopReason::NoAction;
};

// {
//   責務: [Searcher: 探索ファミリの共通の境界（family・name・search）。State は局面、Action は指す手の型],
//   処理: [1: 設定の family が自分と一致するか確かめる] [2: 共通設定を検査する] [3: 局面を探索して報告を返す]
// }
template <class State, class Action> class Searcher {
  public:
    // {
    //   責務: [~Searcher: 派生クラスを基底ポインタ経由で安全に破棄する],
    //   副作用: [なし]
    // }
    virtual ~Searcher() = default;

    // {
    //   責務: [family: この探索器の方式を返す],
    //   引数: [なし],
    //   戻り値: [family: 探索の方式],
    //   副作用: [なし],
    //   エラー: [なし]
    // }
    [[nodiscard]] virtual SearchFamily family() const = 0;

    // {
    //   責務: [name: 探索器の表示名を返す],
    //   引数: [なし],
    //   戻り値: [name: 表示名],
    //   副作用: [なし],
    //   エラー: [なし]
    // }
    [[nodiscard]] virtual std::string name() const = 0;

    // {
    //   責務: [search: 局面を共通設定の範囲で探索し、指す手と停止理由を報告する],
    //   処理: [1: 設定の family が自分と一致するか確かめる] [2: validate_settings で値域を検査する] [3: 方式ごとに探索する],
    //   引数: [root: 探索する局面（変更しない）] [settings: 共通設定],
    //   戻り値: [report: 探索の結果],
    //   副作用: [なし],
    //   エラー: [family が一致しない、または値域外なら invalid_argument]
    // }
    [[nodiscard]] virtual SearchReport<Action> search(const State& root, const SearchSettings& settings) const = 0;
};

} // namespace kadoka::search_family
