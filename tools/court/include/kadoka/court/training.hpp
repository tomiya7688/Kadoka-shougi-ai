#pragma once

#include "kadoka/court/court.hpp"

#include <cstddef>
#include <string>
#include <vector>

namespace kadoka::court {

/*
{
  "責務": { "EvidenceOption": "説明者が提出できる根拠の1案を特徴量で表す" },
  "フィールド": {
    "features": "根拠の特徴量（有限値）",
    "verified": "検証器が verified と判定したか。false の案は提出できない"
  }
}
*/
struct EvidenceOption {
    std::vector<double> features;
    bool verified = false;
};

/*
{
  "責務": { "AdversarialExample": "敵対学習の1局面分。教師の正誤と根拠の案を持つ" },
  "フィールド": {
    "options": "根拠の案",
    "move_correct": "教師・検索・対局結果の証拠で候補手が正しいか"
  }
}
*/
struct AdversarialExample {
    std::vector<EvidenceOption> options;
    bool move_correct = false;
};

/*
{
  "責務": { "LinearModel": "説明者と評価者に共通の線形モデル" },
  "フィールド": { "weights": "特徴量の重み", "bias": "定数項" }
}
*/
struct LinearModel {
    std::vector<double> weights;
    double bias = 0.0;
};

/*
{
  "責務": { "AdversarialSettings": "敵対学習の設定" },
  "フィールド": {
    "rounds": "交互更新の回数",
    "learning_rate": "学習率",
    "snapshot_interval": "説明者の過去世代を保存する間隔"
  },
  "補足": ["数値はすべて #333 の初期値。実測後に定義する"]
}
*/
struct AdversarialSettings {
    std::size_t rounds = 200;           /* #333 初期値 */
    double learning_rate = 0.1;         /* #333 初期値 */
    std::size_t snapshot_interval = 20; /* #333 初期値 */
};

/*
{
  "責務": { "AdversarialResult": "学習した両モデルと説明者の過去世代を返す" },
  "フィールド": {
    "explainer": "最新の説明者",
    "critic": "最新の評価者。出力は反証確率",
    "explainer_history": "過去世代の説明者（古い順）"
  }
}
*/
struct AdversarialResult {
    LinearModel explainer;
    LinearModel critic;
    std::vector<LinearModel> explainer_history;
};

/*
{
  "責務": { "choose_evidence": "説明者が検証済みの案から最も高得点の1案を選ぶ" },
  "引数": { "explainer": "説明者", "options": "根拠の案" },
  "戻り値": { "index": "案の番号。検証済みが無ければ options の件数（説明不能）" },
  "エラー": { "std::invalid_argument": "特徴量の次元が不一致" }
}
*/
[[nodiscard]] std::size_t choose_evidence(const LinearModel& explainer, const std::vector<EvidenceOption>& options);

/*
{
  "責務": { "refutation_probability": "評価者が根拠を反証する確率を返す" },
  "引数": { "critic": "評価者", "features": "根拠の特徴量" },
  "戻り値": { "probability": "0から1" },
  "エラー": { "std::invalid_argument": "特徴量の次元が不一致" }
}
*/
[[nodiscard]] double refutation_probability(const LinearModel& critic, const std::vector<double>& features);

/*
{
  "責務": { "train_adversarial": "説明者と評価者を交互に更新する" },
  "処理": [
    "1: 評価者は最新と過去世代の説明者が選んだ根拠と、検証済みの全案で教師の誤りを予測するよう学ぶ",
    "2: 説明者は検証済みの案の中で、評価者の反証確率が低くなるように学ぶ",
    "3: 一定間隔で説明者の世代を保存する"
  ],
  "引数": { "examples": "学習例", "settings": "学習設定" },
  "戻り値": { "result": "学習結果。同じ入力なら同じ結果" },
  "エラー": { "std::invalid_argument": "学習例が空、次元の不一致、非有限値、設定が不正" }
}
*/
[[nodiscard]] AdversarialResult train_adversarial(const std::vector<AdversarialExample>& examples,
                                                  const AdversarialSettings& settings);

/*
{
  "責務": { "DistillSample": "Full Court の記録から得た Fast Court の学習例" },
  "フィールド": {
    "features": "審理前に分かる特徴量",
    "move_remanded": "着手差戻しになったか",
    "explanation_remanded": "説明差戻しがあったか。着手差戻しとは混ぜない"
  }
}
*/
struct DistillSample {
    std::vector<double> features;
    bool move_remanded = false;
    bool explanation_remanded = false;
};

/*
{
  "責務": { "distill_sample": "Case Record の1候補を蒸留の学習例にする" },
  "引数": { "record": "記録", "attempt": "候補番号", "features": "呼び出し側が作る審理前の特徴量" },
  "戻り値": { "sample": "学習例" },
  "エラー": { "std::invalid_argument": "候補番号が範囲外" }
}
*/
[[nodiscard]] DistillSample distill_sample(const CaseRecord& record, std::size_t attempt, std::vector<double> features);

/* Fast Court の判断。escalate は Full Court へ回すことを表す */
enum class FastDecision { accept, move_remand, escalate };

/*
{
  "責務": { "FastCourt": "審理を省いた近似判定。着手差戻しと説明差戻しを別の頭で予測する" },
  "フィールド": {
    "move_head": "着手差戻しの予測器",
    "explanation_head": "説明差戻しの予測器",
    "accept_below": "両確率がこれ未満なら採用（#333 初期値）",
    "remand_above": "着手差戻し確率がこれ以上なら差戻し（#333 初期値）"
  }
}
*/
struct FastCourt {
    LinearModel move_head;
    LinearModel explanation_head;
    double accept_below = 0.3; /* #333 初期値 */
    double remand_above = 0.7; /* #333 初期値 */

    /*
    {
      "責務": { "decide": "特徴量から採用・差戻し・Full Court 行きを決める" },
      "引数": { "features": "審理前の特徴量" },
      "戻り値": { "decision": "判断" }
    }
    */
    [[nodiscard]] FastDecision decide(const std::vector<double>& features) const;
};

/*
{
  "責務": { "distill_fast_court": "Full Court の教師データから Fast Court を学習する" },
  "引数": { "samples": "学習例", "rounds": "全件学習の回数（#333 初期値）", "learning_rate": "学習率（#333 初期値）" },
  "戻り値": { "court": "学習した Fast Court" },
  "エラー": { "std::invalid_argument": "学習例が空、次元の不一致、非有限値、設定が不正" }
}
*/
[[nodiscard]] FastCourt distill_fast_court(const std::vector<DistillSample>& samples, std::size_t rounds = 500,
                                           double learning_rate = 0.5);

/*
{
  "責務": { "FastCourtGap": "Full Court との差を表す指標" },
  "フィールド": {
    "total": "評価件数",
    "escalated": "Full Court へ回した件数",
    "false_accept": "Full Court が着手差戻しにした手を採用した件数",
    "false_remand": "Full Court が差し戻さなかった手を差し戻した件数"
  }
}
*/
struct FastCourtGap {
    std::size_t total = 0;
    std::size_t escalated = 0;
    std::size_t false_accept = 0;
    std::size_t false_remand = 0;
};

/*
{
  "責務": { "measure_gap": "学習に使わない例で Fast Court と Full Court の差を数える" },
  "引数": { "court": "Fast Court", "samples": "評価例" },
  "戻り値": { "gap": "指標" }
}
*/
[[nodiscard]] FastCourtGap measure_gap(const FastCourt& court, const std::vector<DistillSample>& samples);

} /* namespace kadoka::court */
