#pragma once

/*
{
  "責務": "RandomAvoid 以外の Random Family（Softmax・Epsilon-Greedy・Rank）の抽選、Random Family の設定スキーマ、ランダム性の測定を提供する",
  "依存": ["kadoka_shogi_random_avoid（RandomDecision・RandomSeedKey・AvoidPreset・derive_seed）", "kadoka_shogi_core（Move）"]
}
*/

#include "kadoka/random_avoid/random_avoid.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>

namespace kadoka::random_avoid {

/*
{
  "責務": "Random Family の方式を表す（Uniform・RandomAvoid・Softmax・Epsilon-Greedy・Rank）",
  "フィールド": {
    "uniform": "全合法手から一様抽選する（R0）",
    "random_avoid": "悪手を除いてから一様抽選する（R1）",
    "softmax": "評価値を温度付き softmax で確率へ変えて抽選する（R2）",
    "epsilon_greedy": "確率 1-epsilon で最善手、残りで一様抽選する（R4）",
    "rank": "評価順位 r の手を exp(-lambda * r) の確率で抽選する（R5）"
  }
}
*/
enum class RandomFamilyKind { uniform, random_avoid, softmax, epsilon_greedy, rank };

/*
{
  "責務": "Random Family の1方式の設定（スキーマ）を保持する",
  "フィールド": {
    "kind": "方式の種類",
    "avoid_preset": "random_avoid のときに使う悪手回避の強度（それ以外では使わない）",
    "temperature": "softmax の温度 T（有限かつ 0 より大きいこと。T が大きいほど一様に近づく）",
    "epsilon": "epsilon_greedy の乱択確率（[0, 1] の有限値）",
    "lambda": "rank の減衰係数（有限かつ 0 以上。0 で一様）"
  },
  "補足": ["使わないフィールドも範囲は検査する（既定値は全て範囲内）"]
}
*/
struct RandomFamilyConfig {
    RandomFamilyKind kind = RandomFamilyKind::uniform;
    AvoidPreset avoid_preset = AvoidPreset::standard;
    double temperature = 1.0;
    double epsilon = 0.0;
    double lambda = 0.0;
};

/*
{
  "責務": "Random Family の設定が範囲内か検査する",
  "処理": ["temperature が有限かつ 0 より大きいか確かめる", "epsilon が [0, 1] の有限値か確かめる", "lambda が有限かつ 0 以上か確かめる"],
  "引数": {
    "config": "検査する設定"
  },
  "戻り値": {},
  "副作用": "なし",
  "エラー": {
    "std::invalid_argument": "いずれかの値が範囲外または非有限の場合"
  }
}
*/
void validate_family_config(const RandomFamilyConfig& config);

/*
{
  "責務": "方式の provenance 用の名前を返す（同じ方式の名前を記録の間で揃える）",
  "引数": {
    "kind": "方式の種類"
  },
  "戻り値": {
    "name": "pure_uniform_random_v1・pure_random_avoid_v1・pure_softmax_move_sampling_v1・pure_epsilon_greedy_v1・pure_rank_sampling_v1 のいずれか"
  },
  "副作用": "なし",
  "エラー": "なし"
}
*/
[[nodiscard]] std::string_view family_name(RandomFamilyKind kind) noexcept;

/*
{
  "責務": "softmax の確率で1手を選ぶ（R2 Softmax Random）",
  "処理": [
    "評価値を温度 T で割り、最大値を引いてから指数を取り正規化して確率にする",
    "seed から一様な実数を1つ作り、確率の累積分布でどの手かを決める"
  ],
  "引数": {
    "key": "参加者ごとに固定の seed の元",
    "game_id": "対局の識別子",
    "ply": "手数",
    "legal_moves": "合法手の列（重複が無いこと）",
    "scores": "legal_moves と同じ順の評価値（大きいほど良い。有限であること）",
    "temperature": "温度 T（有限かつ 0 より大きいこと）"
  },
  "戻り値": {
    "decision": "抽選の結果と由来（candidates は合法手全体、probability は選んだ手の確率）。合法手が無ければ selected は nullopt"
  },
  "副作用": "なし（同じ引数なら同じ結果を返す）",
  "エラー": {
    "std::invalid_argument": "scores の件数が合法手と違う、評価値が非有限、温度が範囲外の場合"
  }
}
*/
[[nodiscard]] RandomDecision choose_softmax(const RandomSeedKey& key, std::uint64_t game_id, std::uint64_t ply,
                                            std::span<const Move> legal_moves, std::span<const double> scores,
                                            double temperature);

/*
{
  "責務": "確率 1-epsilon で最善手、残りの確率で合法手から一様に1手を選ぶ（R4 Epsilon-Greedy）",
  "処理": [
    "seed から一様な実数 u を作り、u < 1-epsilon なら最善手を選ぶ",
    "そうでなければ別の一様な実数で合法手から1手を選ぶ",
    "選んだ手の確率（最善手は 1-epsilon+epsilon/n、他は epsilon/n）を記録する"
  ],
  "引数": {
    "key": "参加者ごとに固定の seed の元",
    "game_id": "対局の識別子",
    "ply": "手数",
    "legal_moves": "合法手の列（重複が無いこと）",
    "best_move": "最善手（legal_moves に含まれること）",
    "epsilon": "乱択の確率（[0, 1] の有限値）"
  },
  "戻り値": {
    "decision": "抽選の結果と由来。合法手が無ければ selected は nullopt"
  },
  "副作用": "なし（同じ引数なら同じ結果を返す）",
  "エラー": {
    "std::invalid_argument": "epsilon が範囲外、または最善手が合法手に無い場合"
  }
}
*/
[[nodiscard]] RandomDecision choose_epsilon_greedy(const RandomSeedKey& key, std::uint64_t game_id, std::uint64_t ply,
                                                   std::span<const Move> legal_moves, const Move& best_move,
                                                   double epsilon);

/*
{
  "責務": "評価順位の確率で1手を選ぶ（R5 Rank Random）",
  "処理": [
    "順位 r（0 が最善）の重み exp(-lambda * r) を正規化して確率にする",
    "seed から一様な実数を1つ作り、累積分布で順位を決める"
  ],
  "引数": {
    "key": "参加者ごとに固定の seed の元",
    "game_id": "対局の識別子",
    "ply": "手数",
    "ranked_moves": "評価の良い順に並んだ合法手の列（先頭が最善。重複が無いこと）",
    "lambda": "減衰係数（有限かつ 0 以上。0 なら一様）"
  },
  "戻り値": {
    "decision": "抽選の結果と由来（candidates は ranked_moves 全体）。手が無ければ selected は nullopt"
  },
  "副作用": "なし（同じ引数なら同じ結果を返す）",
  "エラー": {
    "std::invalid_argument": "lambda が有限かつ 0 以上でない場合"
  }
}
*/
[[nodiscard]] RandomDecision choose_rank(const RandomSeedKey& key, std::uint64_t game_id, std::uint64_t ply,
                                         std::span<const Move> ranked_moves, double lambda);

/*
{
  "責務": "局面の phase（序盤・中盤・終盤）を表す（R7 Phase Random の入力）。phase の境界は呼び出し側が決める",
  "フィールド": {
    "opening": "序盤（添字 0）",
    "middlegame": "中盤（添字 1）",
    "endgame": "終盤（添字 2）"
  },
  "補足": ["phase の境界と各 phase の方式の値は本文に無いため、本関数は値を決めない（仕様不足（#207））"]
}
*/
enum class GamePhase { opening, middlegame, endgame };

/*
{
  "責務": "局面の phase に対応する方式で1手を選ぶ（R7 Phase Random の機構）",
  "処理": [
    "phase_configs の全件を validate_family_config で検査し、random_avoid は本関数の対象外として拒否する",
    "scores が合法手と件数が違う、または非有限なら拒否する",
    "phase の添字の方式で抽選する。uniform は一様、softmax は温度 T、epsilon_greedy は scores が最大の手（同点は先頭）を最善手として epsilon、rank は scores の降順（同点は合法手の順）で lambda を使う"
  ],
  "引数": {
    "key": "参加者ごとに固定の seed の元",
    "game_id": "対局の識別子",
    "ply": "手数",
    "phase": "この局面の phase",
    "phase_configs": "phase の添字（opening=0・middlegame=1・endgame=2）ごとの方式の設定",
    "legal_moves": "合法手の列（重複が無いこと）",
    "scores": "legal_moves と同じ順の評価値（大きいほど良い。有限であること）"
  },
  "戻り値": {
    "decision": "抽選の結果と由来。合法手が無ければ selected は nullopt"
  },
  "副作用": "なし（同じ引数なら同じ結果を返す）",
  "エラー": {
    "std::invalid_argument": "設定が範囲外、random_avoid の指定、scores の件数不一致・非有限の場合"
  }
}
*/
[[nodiscard]] RandomDecision choose_phase_random(const RandomSeedKey& key, std::uint64_t game_id, std::uint64_t ply,
                                                 GamePhase phase,
                                                 const std::array<RandomFamilyConfig, 3>& phase_configs,
                                                 std::span<const Move> legal_moves, std::span<const double> scores);

/*
{
  "責務": "確率分布のShannonエントロピー（nat）を求める（RandomnessBudget の測定）",
  "引数": {
    "probabilities": "確率の列（非負・有限で、合計が 1 に近いこと）"
  },
  "戻り値": {
    "entropy": "-sum p log p（p=0 の項は 0 とする）"
  },
  "副作用": "なし",
  "エラー": {
    "std::invalid_argument": "空、負・非有限の値がある、または合計が 1 から 1e-9 を超えて離れる場合"
  }
}
*/
[[nodiscard]] double shannon_entropy(std::span<const double> probabilities);

/*
{
  "責務": "抽選分布が greedy 方策からどれだけ離れたかを、-log p(greedy) で測る",
  "処理": ["greedy 方策は最善手の確率が 1 の one-hot 分布とみなす", "KL(greedy || policy) = -log p(greedy) を返す"],
  "引数": {
    "probabilities": "抽選分布（shannon_entropy と同じ検査を受ける）",
    "greedy_index": "最善手の添字"
  },
  "戻り値": {
    "kl": "-log p(greedy)。最善手の確率が 0 なら正の無限大"
  },
  "副作用": "なし",
  "エラー": {
    "std::invalid_argument": "確率の検査に失敗、または greedy_index が範囲外の場合"
  }
}
*/
[[nodiscard]] double kl_from_greedy(std::span<const double> probabilities, std::size_t greedy_index);

/*
{
  "責務": "選んだ手が最善手よりどれだけ評価で劣るか（後悔量）を求める",
  "引数": {
    "scores": "評価値の列（有限であること）",
    "chosen_index": "選んだ手の添字"
  },
  "戻り値": {
    "regret": "max(scores) - scores[chosen_index]（0 以上）"
  },
  "副作用": "なし",
  "エラー": {
    "std::invalid_argument": "空、非有限の値がある、または添字が範囲外の場合"
  }
}
*/
[[nodiscard]] double regret(std::span<const double> scores, std::size_t chosen_index);

/*
{
  "責務": "対局全体で、確率的な選択がどれだけ最善から外れたかを累積する（RandomnessBudget）",
  "フィールド": {
    "decisions": "記録した抽選の件数",
    "stochastic_decisions": "候補が2手以上あり、確率が1つに決まらなかった抽選の件数",
    "cumulative_entropy": "各抽選のエントロピー（nat）の合計",
    "cumulative_kl_from_greedy": "各抽選の -log p(greedy) の合計",
    "cumulative_regret": "各抽選の後悔量（評価値の差）の合計"
  }
}
*/
struct RandomnessBudget {
    std::uint64_t decisions = 0;
    std::uint64_t stochastic_decisions = 0;
    double cumulative_entropy = 0.0;
    double cumulative_kl_from_greedy = 0.0;
    double cumulative_regret = 0.0;
};

/*
{
  "責務": "1回の抽選の分布と選んだ手を RandomnessBudget へ加える",
  "処理": [
    "エントロピー・greedy からの KL・後悔量を求める",
    "確率が1つに決まらない（非零の確率が2つ以上）抽選を stochastic として数える",
    "件数と合計を更新する"
  ],
  "引数": {
    "budget": "累積先（更新する）",
    "probabilities": "抽選分布",
    "scores": "probabilities と同じ順の評価値",
    "chosen_index": "選んだ手の添字"
  },
  "戻り値": {},
  "副作用": "budget を書き換える",
  "エラー": {
    "std::invalid_argument": "件数が一致しない、または各関数の検査に失敗した場合"
  }
}
*/
void add_decision(RandomnessBudget& budget, std::span<const double> probabilities, std::span<const double> scores,
                  std::size_t chosen_index);

} /* namespace kadoka::random_avoid */
