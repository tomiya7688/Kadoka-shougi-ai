#pragma once

// {
//   責務: [タダシサノウタの評価用局面: 合否が反転する局面の組と、棋譜に依らない合成局面を提供する（学習の信号には使わない）],
//   依存: [kadoka_shogi_tadashi_sanouta]
// }

#include "kadoka/tadashi/tadashi_sanouta.hpp"

#include <array>
#include <cstddef>
#include <random>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace kadoka::tadashi {

// {
//   責務: [RuleCategory: rule 別の集計に使う規則の分類（評価側だけが使い、モデルへは渡さない）]
// }
enum class RuleCategory {
    Movement,
    Capture,
    Promotion,
    Drop,
    Nifu,
    DeadPieceDrop,
    PinnedPiece,
    KingIntoAttack,
    CheckEvasion,
    Uchifuzume
};

// 規則の分類の数。
inline constexpr std::size_t kRuleCategoryCount = 10;

// {
//   責務: [rule_name: 規則の分類を出力用の名前にする],
//   引数: [rule: 規則の分類],
//   戻り値: [分類の名前],
//   副作用: [なし],
//   エラー: [範囲外は std::out_of_range]
// }
[[nodiscard]] std::string_view rule_name(RuleCategory rule);

// {
//   責務: [CounterfactualCase: ほぼ同じ条件で合否だけが反転する、合法側と違法側の組],
//   フィールド: [rule: 規則の分類] [legal_sfen: 合法側の局面] [legal_move: 合法側の手] [illegal_sfen: 違法側の局面] [illegal_move: 違法側の手]
// }
struct CounterfactualCase {
    RuleCategory rule{};
    std::string legal_sfen{};
    Move legal_move{};
    std::string illegal_sfen{};
    Move illegal_move{};
};

// {
//   責務: [counterfactual_suite: 全分類を1組以上含む固定の反実仮想の組を返す（#318）],
//   戻り値: [組の列],
//   副作用: [なし],
//   エラー: [なし]
// }
[[nodiscard]] std::vector<CounterfactualCase> counterfactual_suite();

// {
//   責務: [RuleStats: 反実仮想の組の判定結果の件数（#318）],
//   フィールド: [cases: 組の数] [accepted: 合法側を合法と予測した数] [rejected: 違法側を違法と予測した数] [flipped: 両方とも正しい数]
// }
struct RuleStats {
    std::size_t cases = 0;
    std::size_t accepted = 0;
    std::size_t rejected = 0;
    std::size_t flipped = 0;
};

// {
//   責務: [CounterfactualStats: 規則ごとと全体の判定結果],
//   フィールド: [per_rule: RuleCategory の順の件数] [total: 全体の件数]
// }
struct CounterfactualStats {
    std::array<RuleStats, kRuleCategoryCount> per_rule{};
    RuleStats total{};
};

// {
//   責務: [evaluate_counterfactual: 確率が閾値以上の手を合法と予測し、組ごとに判定が反転できるかを数える],
//   処理: [1: 両側の局面の提案確率を求める] [2: 閾値と比べて rule 別と全体へ加える],
//   引数: [policy: 評価する方策] [cases: 反実仮想の組] [config: temperature と prediction_threshold を使う（#318）],
//   戻り値: [判定結果],
//   副作用: [なし],
//   エラー: [温度・閾値・局面の不正は std::invalid_argument]
// }
[[nodiscard]] CounterfactualStats evaluate_counterfactual(const TadashiPolicy& policy,
                                                          std::span<const CounterfactualCase> cases,
                                                          const EvalConfig& config);

// {
//   責務: [procedural_position: 両玉と無作為な駒配置から、棋譜に依らない矛盾のない局面を作る（環境側の生成）],
//   処理: [1: 両玉と指定枚数の盤上の駒を置く] [2: 二歩・行き所のない駒・手番でない側の王手を含む配置は作り直す] [3: 合法手の無い局面は作り直す],
//   引数: [rng: 乱数源] [extra_pieces: 玉以外の盤上の駒の数（0 以上 38 以下）] [referee: 判定器],
//   戻り値: [生成した局面（持ち駒は無し）],
//   副作用: [rng の状態を進める],
//   エラー: [枚数が範囲外なら std::invalid_argument。作り直しが上限に達したら std::runtime_error],
//   補足: [駒種ごとの総数は上限を設けず、実戦に現れない配置も含む]
// }
[[nodiscard]] Position procedural_position(std::mt19937_64& rng, std::size_t extra_pieces,
                                           const LegalityReferee& referee);

} // namespace kadoka::tadashi
