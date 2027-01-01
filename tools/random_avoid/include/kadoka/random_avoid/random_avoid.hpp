#pragma once

/*
{
  "責務": "悪手を除外してから一様に抽選するRandomAvoid（R1）と、全合法手から一様に抽選するUniform（R0）を提供する",
  "依存": ["kadoka_shogi_bad_move_evaluator（BadMoveEvaluator・BadMoveScore・validate_evaluation）", "kadoka_shogi_core（Position・Move・合法手）"]
}
*/

#include "kadoka/bad_move/bad_move_evaluator.hpp"
#include "kadoka/position.hpp"
#include "kadoka/types.hpp"

#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace kadoka::random_avoid {

using shogi::Move;

/*
{
  "責務": "悪手回避の強度の既定プリセットを表す",
  "フィールド": {
    "loose": "悪さが0.8以上の手だけを悪手として除外する（回避は弱い）",
    "standard": "悪さが0.5以上の手を悪手として除外する（SafetySelectionConfig の既定値と同じ）",
    "strict": "悪さが0.2以上の手を悪手として除外する（回避は強い）"
  }
}
*/
enum class AvoidPreset { loose, standard, strict };

/*
{
  "責務": "乱数seedの元になる、参加者ごとに固定の値を保持する",
  "フィールド": {
    "global_seed": "リーグ全体で共有する seed",
    "participant_id": "参加者の識別子",
    "component_id": "乱数を使う部品の識別子（同じ参加者の別部品で乱数が重ならないようにする）"
  }
}
*/
struct RandomSeedKey {
    std::uint64_t global_seed = 0;
    std::uint64_t participant_id = 0;
    std::uint64_t component_id = 0;
};

/*
{
  "責務": "悪手と判定する閾値と、判定に必要な最小の信頼度を保持する",
  "フィールド": {
    "unsafe_threshold": "この値以上の badness の手を悪手とする（[0, 1] の有限値）",
    "min_confidence": "これ以上の confidence の評価だけで悪手を判定する（[0, 1] の有限値）"
  },
  "補足": ["confidence が min_confidence 未満の手は判定できないため、悪手として除外しない"]
}
*/
struct RandomAvoidConfig {
    double unsafe_threshold = 0.5;
    double min_confidence = 0.0;
};

/*
{
  "責務": "1回の抽選の結果と、再現に必要な由来（provenance）をまとめて保持する",
  "フィールド": {
    "selected": "選んだ手。合法手が無ければ nullopt",
    "candidates": "一様抽選の対象となった手（入力の合法手の部分集合、または全除外時の least-bad 集合）",
    "excluded": "悪手として除外した手（Uniform では空）",
    "least_bad_fallback": "全手が悪手で、least-bad 集合から抽選したかどうか",
    "probability": "選んだ手が選ばれる確率（1 / candidates の件数。候補が無ければ 0）",
    "seed": "この抽選に使った乱数 seed",
    "evaluator_name": "使った評価器の表示名（Uniform は uniform）",
    "rng_version": "乱数の版（mt19937_64 の出力を候補数で割った余り）"
  }
}
*/
struct RandomDecision {
    std::optional<Move> selected{};
    std::vector<Move> candidates{};
    std::vector<Move> excluded{};
    bool least_bad_fallback = false;
    double probability = 0.0;
    std::uint64_t seed = 0;
    std::string evaluator_name{};
    std::string rng_version{};
};

/*
{
  "責務": "プリセットに対応する悪手閾値の設定を返す",
  "処理": ["プリセットの種類で閾値を選ぶ", "min_confidence は 0 にする"],
  "引数": {
    "preset": "悪手回避の強度プリセット"
  },
  "戻り値": {
    "config": "そのプリセットの悪手判定の設定"
  },
  "副作用": "なし",
  "エラー": "なし"
}
*/
[[nodiscard]] RandomAvoidConfig preset_config(AvoidPreset preset) noexcept;

/*
{
  "責務": "プリセットの表示名を返す（provenance と参加者名の記録に使う）",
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
[[nodiscard]] std::string_view preset_name(AvoidPreset preset) noexcept;

/*
{
  "責務": "対局と手番から、1回の抽選に使う seed を決定的に求める",
  "処理": ["global_seed から始め、participant_id・game_id・ply・component_id を順に splitmix64 で混ぜる"],
  "引数": {
    "key": "参加者ごとに固定の seed の元",
    "game_id": "対局の識別子",
    "ply": "手数（0 から数える）"
  },
  "戻り値": {
    "seed": "抽選に使う 64 ビットの seed"
  },
  "副作用": "なし",
  "エラー": "なし",
  "補足": ["仕様の和（global + participant + game + ply + component）は値の組み合わせで衝突するため、各値を順に混ぜる方式にした"]
}
*/
[[nodiscard]] std::uint64_t derive_seed(const RandomSeedKey& key, std::uint64_t game_id, std::uint64_t ply) noexcept;

/*
{
  "責務": "全合法手から一様乱数で1手を選ぶ（R0 Uniform Random）",
  "処理": ["seed を求める", "合法手を全て候補にする", "seed で乱数を作り候補から1手を選ぶ"],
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
[[nodiscard]] RandomDecision choose_uniform(const RandomSeedKey& key, std::uint64_t game_id, std::uint64_t ply,
                                            std::span<const Move> legal_moves);

/*
{
  "責務": "悪手を除外してから一様乱数で1手を選ぶ（R1 RandomAvoid）",
  "処理": [
    "評価器で合法手ごとの悪さを求め、契約を検査する",
    "悪さが閾値以上で信頼度が足りる手を悪手として除外する",
    "残りを候補とし、候補が無ければ悪さが最小の手の集合（least-bad 集合）を候補とする",
    "seed で乱数を作り候補から1手を選ぶ"
  ],
  "フィールド": {
    "evaluator_": "悪手評価器（差し替え可能）",
    "config_": "悪手判定の閾値と最小信頼度",
    "key_": "参加者ごとに固定の seed の元"
  },
  "補足": ["評価器を差し替えると、評価軸（variant）だけを変えられる", "同じ局面・同じ評価器・同じ seed なら同じ手を返す"]
}
*/
class RandomAvoidSelector final {
  public:
    /*
    {
      "責務": "RandomAvoidSelector: 評価器・閾値・seed の元を組み合わせて作る",
      "処理": ["評価器が空でないか確かめる", "閾値と最小信頼度が [0, 1] の有限値か確かめる"],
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
    RandomAvoidSelector(std::unique_ptr<bad_move::BadMoveEvaluator> evaluator, RandomAvoidConfig config,
                        RandomSeedKey key);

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
    [[nodiscard]] std::string name() const;

    /*
    {
      "責務": "choose: 悪手を除外してから一様乱数で1手を選ぶ",
      "処理": ["評価器で悪さを求める", "悪手を除外して候補を作る", "候補が無ければ least-bad 集合を候補にする", "seed で1手を選ぶ"],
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
    [[nodiscard]] RandomDecision choose(const shogi::Position& position, std::span<const Move> legal_moves,
                                        std::uint64_t game_id, std::uint64_t ply) const;

  private:
    std::unique_ptr<bad_move::BadMoveEvaluator> evaluator_;
    RandomAvoidConfig config_;
    RandomSeedKey key_;
};

} /* namespace kadoka::random_avoid */
