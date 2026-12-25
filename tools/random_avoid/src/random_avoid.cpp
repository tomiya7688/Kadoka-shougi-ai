#include "kadoka/random_avoid/random_avoid.hpp"

#include <cmath>
#include <limits>
#include <random>
#include <stdexcept>
#include <utility>

namespace kadoka::random_avoid {
namespace {

/* 乱数の版。出力を候補数で割った余りで選ぶ方式を識別する（分布の再現に使う） */
constexpr std::string_view kRngVersion = "mt19937_64_mod_v1";

/* 方式の表示名。RandomAvoidSelector::name() が返す */
constexpr std::string_view kSelectorName = "pure_random_avoid";

/* 一様抽選の評価器名。評価器を使わないことを表す */
constexpr std::string_view kUniformName = "uniform";

/*
{
  "責務": "mix64: 64ビットの値を splitmix64 の混ぜ方で散らす",
  "処理": ["定数を足す", "ビットを混ぜて乗算する", "最後に上位ビットを下位へ混ぜる"],
  "引数": {
    "value": "混ぜる値"
  },
  "戻り値": {
    "mixed": "混ぜた後の値"
  },
  "副作用": "なし",
  "エラー": "なし"
}
*/
std::uint64_t mix64(std::uint64_t value) noexcept {
    value += 0x9E3779B97F4A7C15ULL;
    value = (value ^ (value >> 30)) * 0xBF58476D1CE4E5B9ULL;
    value = (value ^ (value >> 27)) * 0x94D049BB133111EBULL;
    return value ^ (value >> 31);
}

/*
{
  "責務": "is_unit_interval: 値が有限で [0, 1] に入るかを判定する",
  "引数": {
    "value": "判定する値"
  },
  "戻り値": {
    "ok": "有限かつ [0, 1] ならtrue"
  },
  "副作用": "なし",
  "エラー": "なし"
}
*/
bool is_unit_interval(const double value) noexcept {
    return std::isfinite(value) && value >= 0.0 && value <= 1.0;
}

/*
{
  "責務": "pick_from_candidates: 決定の seed で候補から一様に1手を選び、確率と選んだ手を記録する",
  "処理": ["候補が無ければ何もしない", "seed で乱数を作る", "乱数を候補数で割った余りを添字にする", "選んだ手と確率 1/件数 を記録する"],
  "引数": {
    "decision": "候補と seed を持つ抽選結果（選んだ手と確率を書き込む）"
  },
  "戻り値": {},
  "副作用": "decision の selected と probability を書き換える",
  "エラー": "なし"
}
*/
void pick_from_candidates(RandomDecision& decision) {
    if (decision.candidates.empty())
        return;
    /* 同じ seed なら同じ乱数列になるよう、抽選ごとに新しい乱数源を作る。 */
    std::mt19937_64 rng(decision.seed);
    const std::size_t index = static_cast<std::size_t>(rng() % decision.candidates.size());
    decision.selected = decision.candidates[index];
    decision.probability = 1.0 / static_cast<double>(decision.candidates.size());
}

} /* namespace */

/*
{
  "責務": "preset_config: プリセットに対応する悪手閾値の設定を返す",
  "処理": ["loose は 0.8、standard は 0.5、strict は 0.2 を閾値にする", "min_confidence は 0 にする"],
  "引数": {
    "preset": "悪手回避の強度プリセット"
  },
  "戻り値": {
    "config": "そのプリセットの悪手判定の設定"
  },
  "副作用": "なし",
  "エラー": "なし",
  "補足": ["standard の 0.5 は SafetySelectionConfig の既定値と同じにした", "loose と strict は standard から対称に0.3ずつ離した"]
}
*/
RandomAvoidConfig preset_config(const AvoidPreset preset) noexcept {
    RandomAvoidConfig config{};
    switch (preset) {
    case AvoidPreset::loose:
        config.unsafe_threshold = 0.8;
        break;
    case AvoidPreset::standard:
        config.unsafe_threshold = 0.5;
        break;
    case AvoidPreset::strict:
        config.unsafe_threshold = 0.2;
        break;
    }
    config.min_confidence = 0.0;
    return config;
}

/*
{
  "責務": "preset_name: プリセットの表示名を返す",
  "引数": {
    "preset": "悪手回避の強度プリセット"
  },
  "戻り値": {
    "name": "loose・standard・strict のいずれか"
  },
  "副作用": "なし",
  "エラー": "なし"
}
*/
std::string_view preset_name(const AvoidPreset preset) noexcept {
    switch (preset) {
    case AvoidPreset::loose:
        return "loose";
    case AvoidPreset::standard:
        return "standard";
    case AvoidPreset::strict:
        return "strict";
    }
    return "standard";
}

/*
{
  "責務": "derive_seed: 対局と手番から、1回の抽選に使う seed を決定的に求める",
  "処理": ["global_seed を混ぜる", "participant_id・game_id・ply・component_id を順に加えて混ぜる"],
  "引数": {
    "key": "参加者ごとに固定の seed の元",
    "game_id": "対局の識別子",
    "ply": "手数"
  },
  "戻り値": {
    "seed": "抽選に使う 64 ビットの seed"
  },
  "副作用": "なし",
  "エラー": "なし"
}
*/
std::uint64_t derive_seed(const RandomSeedKey& key, const std::uint64_t game_id, const std::uint64_t ply) noexcept {
    std::uint64_t state = mix64(key.global_seed);
    state = mix64(state + key.participant_id);
    state = mix64(state + game_id);
    state = mix64(state + ply);
    state = mix64(state + key.component_id);
    return state;
}

/*
{
  "責務": "choose_uniform: 全合法手から一様乱数で1手を選ぶ（R0 Uniform Random）",
  "処理": ["seed を求める", "合法手を全て候補にする", "seed で1手を選ぶ"],
  "引数": {
    "key": "参加者ごとに固定の seed の元",
    "game_id": "対局の識別子",
    "ply": "手数",
    "legal_moves": "合法手の列（重複が無いこと）"
  },
  "戻り値": {
    "decision": "抽選の結果と由来"
  },
  "副作用": "なし（同じ引数なら同じ結果を返す）",
  "エラー": "なし"
}
*/
RandomDecision choose_uniform(const RandomSeedKey& key, const std::uint64_t game_id, const std::uint64_t ply,
                              std::span<const Move> legal_moves) {
    RandomDecision decision;
    decision.seed = derive_seed(key, game_id, ply);
    decision.evaluator_name = std::string(kUniformName);
    decision.rng_version = std::string(kRngVersion);
    decision.candidates.assign(legal_moves.begin(), legal_moves.end());
    pick_from_candidates(decision);
    return decision;
}

/*
{
  "責務": "RandomAvoidSelector: 評価器・閾値・seed の元を組み合わせて作る",
  "処理": ["評価器が空でないか確かめる", "閾値と最小信頼度が [0, 1] の有限値か確かめる", "評価器・設定・seed の元を保持する"],
  "引数": {
    "evaluator": "悪手評価器（所有権を受け取る。空でないこと）",
    "config": "悪手判定の設定",
    "key": "参加者ごとに固定の seed の元"
  },
  "戻り値": {
    "selector": "作った選択器"
  },
  "副作用": "なし",
  "エラー": {
    "std::invalid_argument": "評価器が空、または閾値・最小信頼度が範囲外か非有限の場合"
  }
}
*/
RandomAvoidSelector::RandomAvoidSelector(std::unique_ptr<bad_move::BadMoveEvaluator> evaluator,
                                         const RandomAvoidConfig config, const RandomSeedKey key)
    : evaluator_(std::move(evaluator)), config_(config), key_(key) {
    if (!evaluator_)
        throw std::invalid_argument("RandomAvoidSelector: evaluator must not be null");
    if (!is_unit_interval(config_.unsafe_threshold) || !is_unit_interval(config_.min_confidence))
        throw std::invalid_argument("RandomAvoidSelector: threshold and min_confidence must be finite in [0, 1]");
}

/*
{
  "責務": "name: 方式の表示名を返す",
  "戻り値": {
    "name": "pure_random_avoid"
  },
  "副作用": "なし",
  "エラー": "なし"
}
*/
std::string RandomAvoidSelector::name() const {
    return std::string(kSelectorName);
}

/*
{
  "責務": "choose: 悪手を除外してから一様乱数で1手を選ぶ",
  "処理": [
    "seed を求め、評価器で合法手ごとの悪さを求めて契約を検査する",
    "悪さが閾値以上で信頼度が min_confidence 以上の手を悪手として除外する",
    "残りを候補にし、候補が無ければ悪さが最小の手の集合（least-bad 集合）を候補にする",
    "seed で候補から1手を選ぶ"
  ],
  "引数": {
    "position": "評価の基準となる局面（変更しない）",
    "legal_moves": "合法手の列（重複が無いこと）",
    "game_id": "対局の識別子",
    "ply": "手数"
  },
  "戻り値": {
    "decision": "抽選の結果と由来（除外した手・候補・seed を含む）"
  },
  "副作用": "なし（評価器の呼び出し以外に状態を変えない）",
  "エラー": {
    "std::invalid_argument": "評価器の返した評価が契約を満たさない場合"
  }
}
*/
RandomDecision RandomAvoidSelector::choose(const shogi::Position& position, std::span<const Move> legal_moves,
                                           const std::uint64_t game_id, const std::uint64_t ply) const {
    RandomDecision decision;
    decision.seed = derive_seed(key_, game_id, ply);
    decision.evaluator_name = std::string(evaluator_->name());
    decision.rng_version = std::string(kRngVersion);
    if (legal_moves.empty())
        return decision;

    const bad_move::BadMoveEvaluation evaluation = evaluator_->evaluate(position, legal_moves);
    bad_move::validate_evaluation(legal_moves, evaluation);

    /* 信頼度が足りない手は悪さを判定できないため、悪手として除外しない。 */
    for (const bad_move::BadMoveScore& score : evaluation.moves) {
        const bool judged = score.confidence >= config_.min_confidence;
        if (judged && score.badness >= config_.unsafe_threshold)
            decision.excluded.push_back(score.move);
        else
            decision.candidates.push_back(score.move);
    }

    /* 全手が悪手なら、悪さが最小の手の集合から選ぶ。 */
    if (decision.candidates.empty()) {
        decision.least_bad_fallback = true;
        double least = std::numeric_limits<double>::infinity();
        for (const bad_move::BadMoveScore& score : evaluation.moves) {
            if (score.badness < least)
                least = score.badness;
        }
        for (const bad_move::BadMoveScore& score : evaluation.moves) {
            if (score.badness == least)
                decision.candidates.push_back(score.move);
        }
    }

    pick_from_candidates(decision);
    return decision;
}

} /* namespace kadoka::random_avoid */
