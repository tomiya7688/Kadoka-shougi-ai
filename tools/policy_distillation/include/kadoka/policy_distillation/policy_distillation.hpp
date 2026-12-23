#pragma once

/* {
  "責務": "[policy_distillation: 複数teacherの方策分布を強さと信頼度で重み付けして soft target へ統合し、その不一致度を保持する純粋計算と、soft target への交差エントロピーを提供する]",
  "依存": "[標準ライブラリのみ]"
} */

#include <cstddef>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace kadoka::policy_distillation {

/* {
  "責務": "[TeacherPolicy: 1つのteacherの方策分布と、統合時の強さ・信頼度を保持する]",
  "フィールド": "[name: teacherの識別名（provenance に残す。空不可）] [probabilities: 行動ごとの確率（0以上の有限値。合計は1）] [strength: teacherの強さ（0以上の有限値。呼び出し側が与える）] [confidence: 信頼度（0以上1以下の有限値）]"
} */
struct TeacherPolicy {
    std::string name;
    std::vector<double> probabilities;
    double strength = 1.0;
    double confidence = 1.0;
};

/* {
  "責務": "[TeacherContribution: 統合に使ったteacher1件の正規化後の重みと、元の分布を保持する（teacher disagreement の保存）]",
  "フィールド": "[name: teacherの識別名] [weight: 有効重み（strength×confidence）を合計1に正規化した値。重み0のteacherも残す] [probabilities: teacherが出した元の分布]"
} */
struct TeacherContribution {
    std::string name;
    double weight = 0.0;
    std::vector<double> probabilities;
};

/* {
  "責務": "[SoftTarget: 統合した soft target と、teacher間の不一致度、teacherごとの寄与を保持する]",
  "フィールド": "[distribution: 統合分布（0以上で合計1）] [disagreement: 重み付き Jensen-Shannon 型の不一致度（nat、0以上）] [contributions: teacherごとの寄与（入力と同じ順）]"
} */
struct SoftTarget {
    std::vector<double> distribution;
    double disagreement = 0.0;
    std::vector<TeacherContribution> contributions;
};

/* {
  "責務": "[build_soft_target: teacherの方策分布を、強さ×信頼度の有効重みで統合した soft target を作る]",
  "処理": "[1: teacherを検査する] [2: 有効重み（strength×confidence）を計算し、合計で割って正規化する] [3: 正規化した重みの加重平均で統合分布を作る] [4: 統合分布の entropy から teacher 各分布の重み付き entropy を引き、不一致度を求める] [5: teacherごとの寄与を入力と同じ順に保存する]",
  "引数": "[teachers: teacherの方策分布の列（空不可。全員の行動数が一致すること）]",
  "戻り値": "[target: 統合結果。有効重みの合計が0なら nullopt（0で割らない）]",
  "副作用": "[なし]",
  "エラー": "[teacherが空、名前が空、行動数が不一致、確率が負・非有限・合計が1でない、強さが負または非有限、信頼度が0〜1の外の場合は invalid_argument]",
  "補足": "[soft target であり one-hot の教師ではない。不一致度は teacher 間で方策が割れている度合いで、0 なら全員一致、log(行動数) 以下]"
} */
std::optional<SoftTarget> build_soft_target(std::span<const TeacherPolicy> teachers);

/* {
  "責務": "[soft_cross_entropy: soft target に対する学習器の出力分布の交差エントロピーを返す]",
  "処理": "[1: 温度・長さ・target の分布性を検査する] [2: logits を温度で割り、logsumexp で安定に計算する] [3: -Σ target_a × log(softmax_a) を計算する]",
  "引数": "[target: soft target（0以上で合計1）] [logits: 学習器の出力（target と同じ長さ）] [temperature: 温度（正の有限値）]",
  "戻り値": "[loss: 交差エントロピー（nat）]",
  "副作用": "[なし]",
  "エラー": "[長さが不一致、温度が正の有限値でない、値が非有限、target が分布でない場合は invalid_argument]"
} */
double soft_cross_entropy(std::span<const double> target, std::span<const double> logits, double temperature);

/* {
  "責務": "[soft_cross_entropy_gradient: soft_cross_entropy の logits に対する勾配を返す]",
  "処理": "[1: soft_cross_entropy と同じ検査をする] [2: softmax(logits / temperature) を求める] [3: 各成分を (softmax - target) / temperature とする]",
  "引数": "[target: soft target（0以上で合計1）] [logits: 学習器の出力] [temperature: 温度（正の有限値）]",
  "戻り値": "[gradient: logits と同じ長さの勾配]",
  "副作用": "[なし]",
  "エラー": "[soft_cross_entropy と同じ]"
} */
std::vector<double> soft_cross_entropy_gradient(std::span<const double> target, std::span<const double> logits,
                                                double temperature);

} // namespace kadoka::policy_distillation
