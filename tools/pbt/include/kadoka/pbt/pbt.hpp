#pragma once

#include "kadoka/tuning/auto_tuning.hpp"

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace kadoka::pbt {

/*
{
  "責務": { "MemberScore": "世代内の1個体の目的関数の値を表す" },
  "フィールド": {
    "member_id": "個体の識別子（世代内で一意）",
    "objective": "目的関数の値（有限値。大きいほど良い）"
  }
}
*/
struct MemberScore {
    std::size_t member_id = 0;
    double objective = 0.0;
};

/*
{
  "責務": { "ExploitAction": "負けた個体が勝った個体の設定と重みを継承する1件の交代を表す" },
  "フィールド": {
    "target_member_id": "交代させられる個体（負けた側）の識別子",
    "source_member_id": "複製元の個体（勝った側）の識別子"
  }
}
*/
struct ExploitAction {
    std::size_t target_member_id = 0;
    std::size_t source_member_id = 0;
};

/*
{
  "責務": { "PerturbationPolicy": "設定の摂動に使う倍率の集合を表す" },
  "フィールド": {
    "factors": "各パラメータに掛ける倍率の候補（有限かつ正。空でない。既定は0.8と1.2）"
  }
}
*/
struct PerturbationPolicy {
    std::vector<double> factors = {0.8, 1.2};
};

/*
{
  "責務": { "StopPolicy": "個体の打ち切りと学習の上限を表す" },
  "フィールド": {
    "grace_steps": "打ち切りの判定を始める最小の学習ステップ数（max_steps以下）",
    "max_steps": "個体ごとの学習ステップ数の上限（1以上）"
  }
}
*/
struct StopPolicy {
    std::size_t grace_steps = 0;
    std::size_t max_steps = 1;
};

/*
{
  "責務": { "MemberAction": "個体の判定結果（継続・打ち切り・上限到達）を表す" },
  "フィールド": {
    "Continue": "学習を続ける",
    "StopEarly": "中央値を下回ったため打ち切る",
    "BudgetExhausted": "学習ステップ数の上限に達した"
  }
}
*/
enum class MemberAction {
    Continue,
    StopEarly,
    BudgetExhausted,
};

/*
{
  "責務": { "MemberState": "世代間で持ち越す1個体の状態（設定・重みの参照・学習済みステップ数）を表す" },
  "フィールド": {
    "member_id": "個体の識別子",
    "checkpoint_ref": "重みのcheckpointへの参照（学習の実装が解釈する。空でもよい）",
    "values": "パラメータ空間の順に並んだ学習設定の値",
    "steps_done": "これまでに学習したステップ数"
  }
}
*/
struct MemberState {
    std::size_t member_id = 0;
    std::string checkpoint_ref;
    std::vector<tuning::ParameterValue> values;
    std::size_t steps_done = 0;
};

/*
{
  "責務": { "SegmentResult": "1区間の学習と評価の結果を表す" },
  "フィールド": {
    "checkpoint_ref": "学習後の重みのcheckpointへの参照",
    "objective": "評価で得た目的関数の値（有限値。大きいほど良い）"
  }
}
*/
struct SegmentResult {
    std::string checkpoint_ref;
    double objective = 0.0;
};

/*
{
  "責務": { "SegmentTrainer": "1個体を指定ステップだけ学習し評価する口。学習の実行は実装側が担う" },
  "処理": [
    "run_segmentの派生クラスが、個体の設定と重みの参照から学習を実行する",
    "学習後の重みの参照と評価値を返す"
  ],
  "補足": [
    "学習の実装（checkpointからの再開と評価対局）は本モジュールの範囲外。依存: 学習の実行（未実装）",
    "run_generationは個体を順次に呼ぶ。同時に複数の学習を起動しない"
  ]
}
*/
class SegmentTrainer {
  public:
    SegmentTrainer() = default;
    SegmentTrainer(const SegmentTrainer&) = delete;
    SegmentTrainer& operator=(const SegmentTrainer&) = delete;
    SegmentTrainer(SegmentTrainer&&) = delete;
    SegmentTrainer& operator=(SegmentTrainer&&) = delete;
    virtual ~SegmentTrainer() = default;

    /*
    {
      "責務": { "run_segment": "個体を指定ステップだけ学習し、学習後の参照と評価値を返す" },
      "処理": ["派生クラスが設定と重みの参照から学習と評価を行う"],
      "引数": {
        "member": "学習する個体の状態（設定・重みの参照）",
        "steps": "学習するステップ数（1以上）"
      },
      "戻り値": { "result": "学習後の重みの参照と評価値" },
      "エラー": { "実装依存": "学習の失敗は派生クラスが例外で報告する" }
    }
    */
    virtual SegmentResult run_segment(const MemberState& member, std::size_t steps) const = 0;
};

/*
{
  "責務": { "GenerationPlan": "1世代の実行結果（評価値・交代の計画・次世代の状態）を表す" },
  "フィールド": {
    "scores": "各個体の評価値（入力の順）",
    "exploits": "この世代で行った交代の一覧",
    "next_states": "次世代の個体の状態（入力の順）"
  }
}
*/
struct GenerationPlan {
    std::vector<MemberScore> scores;
    std::vector<ExploitAction> exploits;
    std::vector<MemberState> next_states;
};

/*
{
  "責務": { "validate_values": "学習設定の値が探索空間と一致し、範囲内で有限かを確認する" },
  "処理": [
    "値の個数と名前が空間のパラメータの順に一致するか確認する",
    "各値が有限で、下限以上上限以下かを確認する"
  ],
  "引数": {
    "space": "探索空間",
    "values": "検査する学習設定の値"
  },
  "戻り値": {},
  "エラー": { "invalid_argument": "個数・名前が一致しない、または値が非有限か範囲外" }
}
*/
void validate_values(const tuning::ParameterSpace& space, std::span<const tuning::ParameterValue> values);

/*
{
  "責務": { "inherit_values": "勝った個体の学習設定を検査して複製する" },
  "処理": ["validate_valuesで複製元の設定を検査する", "検査済みの設定を複製して返す"],
  "引数": {
    "space": "探索空間",
    "source_values": "複製元（勝った個体）の学習設定"
  },
  "戻り値": { "values": "複製した学習設定" },
  "エラー": { "invalid_argument": "複製元の設定が空間と一致しない" }
}
*/
std::vector<tuning::ParameterValue> inherit_values(const tuning::ParameterSpace& space,
                                                   std::span<const tuning::ParameterValue> source_values);

/*
{
  "責務": { "perturb_values": "学習設定の各値を倍率で動かし、範囲内に収めた新しい設定を作る" },
  "処理": [
    "validate_valuesで入力の設定を検査する",
    "seedから乱数を作り、各パラメータについて倍率の候補から1つを選ぶ",
    "値に倍率を掛け、下限と上限の範囲に丸める"
  ],
  "引数": {
    "space": "探索空間",
    "current": "摂動する元の学習設定",
    "policy": "倍率の集合",
    "seed": "乱数初期値（同じ入力と同じseedなら同じ結果）"
  },
  "戻り値": { "values": "摂動後の学習設定（空間の順）" },
  "エラー": {
    "invalid_argument": "設定が空間と一致しない、または倍率が空・非有限・0以下"
  },
  "補足": [
    "倍率の選択は engine() を倍率の個数で割った余りで行う。分布の偏りは倍率が少数（既定は2個）のため無視する",
    "下限と上限の丸めにより、値が0の既定値はそのまま0に留まる"
  ]
}
*/
std::vector<tuning::ParameterValue> perturb_values(const tuning::ParameterSpace& space,
                                                   std::span<const tuning::ParameterValue> current,
                                                   const PerturbationPolicy& policy, std::uint64_t seed);

/*
{
  "責務": { "plan_exploit": "評価の上位と下位を対にし、下位の個体を上位の個体で置き換える計画を作る（打ち切り選択）" },
  "処理": [
    "評価値の大きい順に並べ、同点は個体の識別子が小さい方を先にする",
    "下位の floor(個体数 × truncation_fraction) 件を、上位の同数と順に対にする",
    "最下位を最上位と組むように対を並べる"
  ],
  "引数": {
    "members": "世代内の個体の評価値（識別子は一意）",
    "truncation_fraction": "置き換える割合（0より大きく0.5以下）"
  },
  "戻り値": { "exploits": "交代の一覧。対象が無ければ空" },
  "エラー": {
    "invalid_argument": "識別子が重複する、評価値が非有限、割合が範囲外"
  },
  "補足": ["個体数が2未満、または割合から求めた件数が0なら交代は作らない"]
}
*/
std::vector<ExploitAction> plan_exploit(std::span<const MemberScore> members, double truncation_fraction);

/*
{
  "責務": { "population_median": "評価値の中央値を求める" },
  "処理": ["評価値を昇順に並べる", "奇数個なら中央の値、偶数個なら中央2つの平均を返す"],
  "引数": { "members": "個体の評価値" },
  "戻り値": { "median": "中央値" },
  "エラー": { "invalid_argument": "個体が空、または評価値が非有限" }
}
*/
double population_median(std::span<const MemberScore> members);

/*
{
  "責務": { "decide_member_action": "個体を継続・打ち切り・上限到達のどれにするかを判定する" },
  "処理": [
    "policyを検査する",
    "学習ステップ数が上限以上なら上限到達とする",
    "最小ステップ数以上で評価値が中央値より小さければ打ち切る",
    "それ以外は継続とする"
  ],
  "引数": {
    "steps_done": "これまでの学習ステップ数",
    "objective": "その個体の評価値",
    "population_median": "世代の評価値の中央値",
    "policy": "打ち切りと上限の方針"
  },
  "戻り値": { "action": "判定結果" },
  "エラー": {
    "invalid_argument": "max_stepsが0、grace_stepsがmax_stepsより大きい、評価値が非有限"
  }
}
*/
MemberAction decide_member_action(std::size_t steps_done, double objective, double population_median,
                                  const StopPolicy& policy);

/*
{
  "責務": { "run_generation": "1世代の個体を順次に学習・評価し、交代の計画と次世代の状態を作る" },
  "処理": [
    "入力（個体・空間・割合・倍率）を検査する",
    "個体を順番に trainer で steps 分学習し、評価値と参照を更新する",
    "plan_exploitで交代の対を決める",
    "負けた個体は勝った個体の参照と学習ステップ数を引き継ぎ、設定を複製して摂動する",
    "勝った個体と残りの個体は自分の参照と設定を保つ"
  ],
  "引数": {
    "trainer": "1個体の学習と評価の口",
    "members": "現世代の個体の状態（識別子は一意）",
    "space": "学習設定の探索空間",
    "steps": "1世代で各個体に与える学習ステップ数（1以上）",
    "truncation_fraction": "交代の割合（0より大きく0.5以下）",
    "policy": "摂動の倍率",
    "seed": "摂動の乱数初期値"
  },
  "戻り値": { "plan": "評価値・交代・次世代の状態" },
  "エラー": {
    "invalid_argument": "入力の検査に失敗した場合（個体が空、識別子の重複、設定の不整合、steps が0 など）"
  },
  "副作用": { "trainer": "個体ごとに run_segment を1回ずつ順次呼ぶ（学習が走る）" },
  "補足": [
    "個体の学習は順次に行う。GTX1080のような単一GPU環境で並列の学習を起動しないため",
    "trainer が例外を投げた場合は、その世代の結果を返さず例外をそのまま送出する"
  ]
}
*/
GenerationPlan run_generation(const SegmentTrainer& trainer, std::span<const MemberState> members,
                              const tuning::ParameterSpace& space, std::size_t steps, double truncation_fraction,
                              const PerturbationPolicy& policy, std::uint64_t seed);

} // namespace kadoka::pbt
