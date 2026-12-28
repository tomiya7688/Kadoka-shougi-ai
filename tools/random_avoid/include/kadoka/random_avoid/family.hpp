#pragma once

/*
{
  "責務": "Random Family（R0〜R12）の設定schema・抽選・RandomnessBudget・provenance・参加者登録を提供する",
  "依存": ["random_avoid.hpp", "variants.hpp", "kadoka_shogi_best_manifest（ParticipantRegistry・config hash）"]
}
*/

#include "kadoka/best/participant_registry.hpp"
#include "kadoka/random_avoid/random_avoid.hpp"
#include "kadoka/random_avoid/variants.hpp"

#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace kadoka::random_avoid {

/* 設定schemaの版 */
inline constexpr std::string_view kFamilySchemaVersion = "kadoka.random_family.v1";

/*
{
  "責務": "乱数を委ねる場所（方式）を表す",
  "フィールド": {
    "uniform": "R0",
    "filtered_uniform": "R1 RandomAvoid",
    "softmax": "R2",
    "top_k": "R3",
    "epsilon_greedy": "R4",
    "rank": "R5",
    "confidence": "R6",
    "phase": "R7",
    "search_budget": "R8",
    "evaluator_mix": "R9",
    "persona": "R10",
    "opening": "R11",
    "branch": "R12"
  }
}
*/
enum class RandomMode {
    uniform,
    filtered_uniform,
    softmax,
    top_k,
    epsilon_greedy,
    rank,
    confidence,
    phase,
    search_budget,
    evaluator_mix,
    persona,
    opening,
    branch
};

/*
{
  "責務": "mode_name: 方式の識別名（pure_*_v1）を返す",
  "引数": { "mode": "方式" },
  "戻り値": { "name": "識別名" }
}
*/
[[nodiscard]] std::string_view mode_name(RandomMode mode) noexcept;

/*
{
  "責務": "Random Family の1個体の設定（既定値は仮の値 #207）",
  "フィールド": {
    "mode": "方式",
    "variant": "悪手回避と既定の評価値に使う評価軸",
    "threshold": "filtered_uniform の悪手閾値",
    "temperature": "softmax の温度（0は最善手）",
    "top_k": "top_k の手数",
    "epsilon": "epsilon_greedy の確率。phase では序盤の確率",
    "epsilon_decay_games": "正なら epsilon を対局数で指数減衰する",
    "epsilon_middle": "phase の中盤の確率",
    "epsilon_end": "phase の終盤の確率",
    "opening_end_ply": "この手数未満を序盤とする",
    "endgame_ply": "この手数以上を終盤とする",
    "lambda": "rank の減衰率",
    "gap_scale": "confidence で迷いとみなす上位2手の評価差の幅",
    "budget_min": "search_budget の下限",
    "budget_max": "search_budget の上限",
    "budget_unit": "nodes・depth・time_ms・simulations",
    "alpha": "evaluator_mix の Dirichlet の集中度",
    "opening_min": "opening の乱数手数の下限",
    "opening_max": "opening の乱数手数の上限",
    "branch_min": "branch の分岐手数の下限",
    "branch_max": "branch の分岐手数の上限"
  }
}
*/
struct RandomFamilyConfig {
    RandomMode mode = RandomMode::uniform;
    EvaluatorVariant variant = EvaluatorVariant::balanced;
    double threshold = 0.5;
    double temperature = 0.1;
    std::uint64_t top_k = 3;
    double epsilon = 0.1;
    double epsilon_decay_games = 0.0;
    double epsilon_middle = 0.05;
    double epsilon_end = 0.0;
    std::uint64_t opening_end_ply = 30;
    std::uint64_t endgame_ply = 90;
    double lambda = 0.5;
    double gap_scale = 0.2;
    std::uint64_t budget_min = 100;
    std::uint64_t budget_max = 10000;
    std::string budget_unit = "nodes";
    double alpha = 1.0;
    std::uint64_t opening_min = 8;
    std::uint64_t opening_max = 16;
    std::uint64_t branch_min = 12;
    std::uint64_t branch_max = 40;
};

/*
{
  "責務": "config_to_map: 設定を全項目のキーと値の表にする",
  "引数": { "config": "設定" },
  "戻り値": { "map": "schema を含む表（config hash と保存に使う）" }
}
*/
[[nodiscard]] std::map<std::string, std::string> config_to_map(const RandomFamilyConfig& config);

/*
{
  "責務": "config_from_map: 表から設定を復元して検査する",
  "処理": ["schema の版を確かめる", "未知のキーを拒否する", "無いキーは既定値にする", "値域を確かめる"],
  "引数": { "map": "設定の表" },
  "戻り値": { "config": "設定" },
  "エラー": { "std::invalid_argument": "版違い・未知のキー・不正な値" }
}
*/
[[nodiscard]] RandomFamilyConfig config_from_map(const std::map<std::string, std::string>& map);

/*
{
  "責務": "validate_config: 設定の値域を検査する",
  "引数": { "config": "設定" },
  "エラー": { "std::invalid_argument": "値が非有限・範囲外、または下限が上限を超える場合" }
}
*/
void validate_config(const RandomFamilyConfig& config);

/*
{
  "責務": "抽選の対象になる1手の入力",
  "フィールド": {
    "move": "合法手",
    "eval": "手番側から見た評価値（大きいほど良い）",
    "confidence": "評価の信頼度 [0, 1]",
    "disagreement": "評価器どうしの不一致 [0, 1]",
    "rarity": "珍しさ [0, 1]（棋譜履歴を持つ呼び出し側が与える）"
  }
}
*/
struct Candidate {
    Move move{};
    double eval = 0.0;
    double confidence = 1.0;
    double disagreement = 0.0;
    double rarity = 0.0;
};

/*
{
  "責務": "1回の抽選の結果と由来",
  "フィールド": {
    "selected": "選んだ手。候補が無ければ nullopt",
    "candidates": "入力の候補（使った評価値を含む）",
    "probabilities": "candidates と同じ順の確率",
    "sampled": "抽選した付随値（思考量・重み・persona・乱数手数・分岐手数）",
    "seed": "抽選の seed",
    "greedy_index": "評価値が最大の候補の位置"
  }
}
*/
struct FamilyDecision {
    std::optional<Move> selected{};
    std::vector<Candidate> candidates{};
    std::vector<double> probabilities{};
    std::map<std::string, std::string> sampled{};
    std::uint64_t seed = 0;
    std::size_t selected_index = 0;
    std::size_t greedy_index = 0;
};

/*
{
  "責務": "default_candidates: 評価軸の悪さを符号反転した評価値で候補を作る（強い評価器が無い場合の参照実装）",
  "引数": { "position": "局面", "legal_moves": "合法手", "weights": "評価軸の重み" },
  "戻り値": { "candidates": "入力順の候補" }
}
*/
[[nodiscard]] std::vector<Candidate>
default_candidates(const shogi::Position& position, std::span<const Move> legal_moves, const VariantWeights& weights);

/*
{
  "責務": "sample_family: 方式に従って確率分布を作り、seed で1手を選ぶ",
  "処理": [
    "方式に必要な付随値を対局 seed で抽選する",
    "候補ごとの確率を作る",
    "seed の乱数で累積確率から1手を選ぶ"
  ],
  "引数": {
    "config": "設定",
    "key": "seed の元",
    "game_id": "対局の識別子",
    "ply": "手数",
    "position": "局面（evaluator_mix・persona の特徴量に使う）",
    "candidates": "評価値を持つ候補（強い方策の評価値は呼び出し側が与える）",
    "games_played": "epsilon の減衰に使う対局数"
  },
  "戻り値": { "decision": "結果と由来" },
  "エラー": { "std::invalid_argument": "設定または候補の値が不正な場合" }
}
*/
[[nodiscard]] FamilyDecision sample_family(const RandomFamilyConfig& config, const RandomSeedKey& key,
                                           std::uint64_t game_id, std::uint64_t ply, const shogi::Position& position,
                                           std::vector<Candidate> candidates, std::uint64_t games_played = 0);

/*
{
  "責務": "1局でbestから外れた量を集計する",
  "フィールド": {
    "decisions": "着手の回数",
    "stochastic_decisions": "確率が2手以上に割れた回数",
    "deviations": "最善手以外を指した回数",
    "cumulative_regret": "最善手との評価値の差の累積",
    "entropy_sum": "分布のエントロピー（nats）の累積",
    "surprisal_sum": "最善手の -log p の累積（greedy 方策からの KL）。確率0は1e-12に切り上げる"
  }
}
*/
struct RandomnessBudget {
    std::uint64_t decisions = 0;
    std::uint64_t stochastic_decisions = 0;
    std::uint64_t deviations = 0;
    double cumulative_regret = 0.0;
    double entropy_sum = 0.0;
    double surprisal_sum = 0.0;

    /*
    { "責務": "add: 1回の抽選を集計に加える", "引数": { "decision": "抽選結果（選んだ手が無ければ数えない）" } }
    */
    void add(const FamilyDecision& decision) noexcept;
};

/*
{
  "責務": "provenance_json: 1回の抽選を1行のJSONにする（指した手は教師ラベルにせず別欄にする）",
  "引数": {
    "config": "設定（評価軸・重み・閾値を含む）",
    "key": "seed の元",
    "game_id": "対局の識別子",
    "ply": "手数",
    "position": "局面",
    "decision": "抽選結果"
  },
  "戻り値": { "line": "改行を含まないJSON。teacher_label は null（後の再解析で付ける）" }
}
*/
[[nodiscard]] std::string provenance_json(const RandomFamilyConfig& config, const RandomSeedKey& key,
                                          std::uint64_t game_id, std::uint64_t ply, const shogi::Position& position,
                                          const FamilyDecision& decision);

/*
{
  "責務": "make_participant: 設定から再現可能なリーグ参加者を作る",
  "処理": ["設定の hash を search_config_hash にする", "family は random_exploration にする"],
  "引数": { "config": "設定", "match_config_hash": "対局側の orchestrator と持ち時間の config hash" },
  "戻り値": { "participant": "参加者" }
}
*/
[[nodiscard]] best::Participant make_participant(const RandomFamilyConfig& config,
                                                 const std::string& match_config_hash);

/*
{
  "責務": "register_variant_population: 評価軸4種と閾値preset3種の12個体を登録する",
  "引数": { "registry": "登録先", "match_config_hash": "対局側の config hash" },
  "戻り値": { "configs": "登録した設定（登録順）" },
  "副作用": "registry に参加者を追加する",
  "エラー": { "std::invalid_argument": "登録済みなど Registry が拒否した場合" }
}
*/
std::vector<RandomFamilyConfig> register_variant_population(best::ParticipantRegistry& registry,
                                                            const std::string& match_config_hash);

} /* namespace kadoka::random_avoid */
