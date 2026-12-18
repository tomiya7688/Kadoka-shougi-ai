#pragma once

// {
//   責務: [対局による適応度を求める。Evaluation Program を αβ探索の葉の評価に使って固定の条件で先後を入れ替えて指し、勝率を返す],
//   依存: [alpha_beta_search.hpp（探索）] [kadoka_shogi_core（終局判定・着手）]
//   補足: [#319 Match fitness（ローカル版）。AI Pool / League の対局とは別で、League 登録と Hall of Fame の永続化は未実装]
// }

#include "kadoka/alpha_beta/alpha_beta_search.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace kadoka::evaluation_program {

// {
//   責務: [MatchSettings: 対局の固定条件（開始局面・手数上限・探索の深さとノード数）],
//   フィールド: [opening_sfens: 開始局面のSFEN（各局面を先後入れ替えて2局指す）] [max_plies: 手数の上限（超えたら駒の差で判定）]
//   [search_depth: αβ探索の深さ] [node_limit: 1手あたりの探索ノード数の上限]
//   補足: [#319 仮の値。値は既定の探索予算と同じ桁にした初期値で、学習の成績で調整する]
// }
struct MatchSettings {
    std::vector<std::string> opening_sfens{};
    int max_plies = 40;               // #319 仮の値
    int search_depth = 1;             // #319 仮の値
    std::int64_t node_limit = 100000; // #319 仮の値
};

// {
//   責務: [match_score: subject の勝率（引き分けは0.5）を [0,1] で返す],
//   処理: [1: 各開始局面について先手と後手を入れ替えて2局指す] [2: 各手で手番側の評価器で探索して指す] [3: 終局・手数上限で勝敗を決める] [4: 全局の平均を返す],
//   引数: [subject: 評価する側の評価器] [reference: 相手の評価器] [settings: 対局の条件],
//   戻り値: [score: subject の平均得点（勝ち1・引き分け0.5・負け0）],
//   副作用: [なし],
//   エラー: [開始局面が空、またはSFENが不正なら std::invalid_argument]
// }
[[nodiscard]] double match_score(const alpha_beta::Evaluator& subject, const alpha_beta::Evaluator& reference,
                                 const MatchSettings& settings);

} // namespace kadoka::evaluation_program
