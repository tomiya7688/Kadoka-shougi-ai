#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace kadoka::expert_iteration {

/*
{
  "責務": "TeacherVisit: 教師探索が局面の一手に与えた訪問数を保持する",
  "フィールド": {
    "move": "USI表記の指し手",
    "visits": "探索での訪問数。0の手は確率へ寄与しない"
  }
}
*/
struct TeacherVisit {
    std::string move;
    std::uint64_t visits = 0;
};

/*
{
  "責務": "TeacherObservation: 1回の教師探索の結果を局面単位で保持する",
  "フィールド": {
    "position_key": "局面を識別する空でない文字列（SFEN等）",
    "visits": "各候補手の訪問数",
    "confidence": "この観測の信頼度。0以上1以下の有限値"
  }
}
*/
struct TeacherObservation {
    std::string position_key;
    std::vector<TeacherVisit> visits;
    double confidence = 1.0;
};

/*
{
  "責務": "TeacherTargetPolicy: 訪問数から教師分布を作る時の温度と除外条件を指定する",
  "フィールド": {
    "temperature": "温度。0より大きい有限値。1で訪問数の比率、小さいほど最善手へ集中する",
    "min_total_visits": "局面の生の訪問数合計がこの値未満なら教師に使わない",
    "min_confidence": "この値未満の信頼度の観測を集計から除く。0以上1以下"
  }
}
*/
struct TeacherTargetPolicy {
    double temperature = 1.0;
    std::uint64_t min_total_visits = 1;
    double min_confidence = 0.0;
};

/*
{
  "責務": "SoftTarget: 局面ごとに集計した教師の方策分布（soft target）を保持する",
  "フィールド": {
    "position_key": "局面識別子",
    "moves": "USI表記の指し手。昇順に並ぶ",
    "probabilities": "movesと同じ順の確率。合計は1",
    "weight": "信頼度で重み付けした訪問数の合計。学習時の重みに使う"
  }
}
*/
struct SoftTarget {
    std::string position_key;
    std::vector<std::string> moves;
    std::vector<double> probabilities;
    double weight = 0.0;
};

/*
{
  "責務": "build_teacher_targets: 教師探索の観測を局面単位に集計し、温度付きのsoft targetへ変換する",
  "処理": [
    "1: 観測と方針の値（有限性・範囲・空文字）を検証する",
    "2: 信頼度が閾値未満の観測を除き、残りを局面と指し手ごとに信頼度つき訪問数で合計する",
    "3: 生の訪問数合計が閾値未満の局面を除く",
    "4: 訪問数を温度付きの指数で重み付けし、正規化して確率にする",
    "5: 局面と指し手を昇順に並べて返す"
  ],
  "引数": {
    "observations": "教師探索の観測一覧。同一局面の観測は合算される",
    "policy": "温度と除外条件"
  },
  "戻り値": "局面識別子の昇順に並んだSoftTarget一覧。除外後に候補が無い局面は含まない",
  "エラー": "値が不正な観測・方針はstd::invalid_argument。観測を変更しない",
  "副作用": "なし"
}
*/
[[nodiscard]] std::vector<SoftTarget> build_teacher_targets(std::span<const TeacherObservation> observations,
                                                            const TeacherTargetPolicy& policy = {});

/*
{
  "責務": "DistillationResult: 生徒の方策の損失と、その勾配（logitsに対する）を保持する",
  "フィールド": {
    "loss": "教師分布に対する交差エントロピー（自然対数）",
    "gradient": "生徒のlogitsに対する勾配 p_i * sum(t) - t_i"
  }
}
*/
struct DistillationResult {
    double loss = 0.0;
    std::vector<double> gradient;
};

/*
{
  "責務": "distill_policy_loss: 生徒のlogitsと教師分布の交差エントロピーと勾配を計算する（蒸留の損失）",
  "処理": [
    "1: 両配列の長さ、有限性、教師分布の非負と合計1（許容誤差1e-6）を検証する",
    "2: logitsを最大値で平行移動してsoftmaxとlog-softmaxを数値安定に計算する",
    "3: 教師分布との交差エントロピーと勾配を求める"
  ],
  "引数": {
    "student_logits": "生徒方策の未正規化対数値",
    "teacher_probabilities": "教師のsoft target（同じ手の順）"
  },
  "戻り値": "損失と勾配",
  "エラー": "長さ不一致・非有限値・教師分布の不正はstd::invalid_argument",
  "副作用": "なし"
}
*/
[[nodiscard]] DistillationResult distill_policy_loss(std::span<const double> student_logits,
                                                     std::span<const double> teacher_probabilities);

/*
{
  "責務": "top1_agrees: 生徒の最善手と教師の最善手が一致するかを判定する",
  "処理": [
    "1: 両配列の長さを検証する",
    "2: 各配列の最大要素のindexを先頭優先で求める",
    "3: 一致を返す"
  ],
  "引数": {
    "student_logits": "生徒方策の対数値",
    "teacher_probabilities": "教師のsoft target"
  },
  "戻り値": "最善手が一致すればtrue",
  "エラー": "長さ不一致や空配列はstd::invalid_argument",
  "副作用": "なし"
}
*/
[[nodiscard]] bool top1_agrees(std::span<const double> student_logits, std::span<const double> teacher_probabilities);

/*
{
  "責務": "DistillationExample: 生徒1局面分の蒸留入力（logits・教師分布・重み）を保持する",
  "フィールド": {
    "student_logits": "生徒の対数値",
    "teacher_probabilities": "教師分布",
    "weight": "この局面の重み。0以上の有限値"
  }
}
*/
struct DistillationExample {
    std::vector<double> student_logits;
    std::vector<double> teacher_probabilities;
    double weight = 1.0;
};

/*
{
  "責務": "DistillationBatchSummary: 重み付きの平均損失と最善手一致率を保持する",
  "フィールド": {
    "mean_loss": "重み付き平均の交差エントロピー",
    "top1_agreement": "重み付きの最善手一致率。0以上1以下",
    "total_weight": "重みの合計"
  }
}
*/
struct DistillationBatchSummary {
    double mean_loss = 0.0;
    double top1_agreement = 0.0;
    double total_weight = 0.0;
};

/*
{
  "責務": "summarize_distillation: 複数局面の蒸留損失と一致率を重み付きで集計する",
  "処理": [
    "1: 各例をdistill_policy_lossとtop1_agreesで評価する",
    "2: 重みで加重平均する。重みの合計が0なら平均は0とする"
  ],
  "引数": {
    "examples": "蒸留入力の一覧"
  },
  "戻り値": "加重平均の集計",
  "エラー": "各例の不正はdistill_policy_lossと同じくstd::invalid_argument。重みが負・非有限ならstd::invalid_argument",
  "副作用": "なし"
}
*/
[[nodiscard]] DistillationBatchSummary summarize_distillation(std::span<const DistillationExample> examples);

/*
{
  "責務": "CycleConfig: 循環学習の停止条件と教師データ集計の設定を保持する",
  "フィールド": {
    "max_rounds": "最大の循環数。1以上",
    "min_new_targets": "1循環で必要な最低の新規教師局面数。これ未満の循環は停滞とみなす",
    "min_agreement_gain": "最善手一致率の最良値からの必要な改善量。0以上",
    "patience": "連続して停滞した循環数がこの値に達したら停止。1以上",
    "agreement_goal": "一致率がこの値以上になったら停止。0以上1以下",
    "target_policy": "教師分布の集計方針"
  }
}
*/
struct CycleConfig {
    std::uint32_t max_rounds = 1;
    std::size_t min_new_targets = 1;
    double min_agreement_gain = 0.0;
    std::uint32_t patience = 1;
    double agreement_goal = 1.0;
    TeacherTargetPolicy target_policy;
};

/*
{
  "責務": "CycleState: 循環学習の進行状況（完了数・停滞数・最良の一致率）を保持する",
  "フィールド": {
    "completed_rounds": "完了した循環数",
    "stalled_rounds": "連続して停滞した循環数",
    "best_agreement": "これまでの最良の最善手一致率。未評価ならempty"
  }
}
*/
struct CycleState {
    std::uint32_t completed_rounds = 0;
    std::uint32_t stalled_rounds = 0;
    std::optional<double> best_agreement;
};

/*
{
  "責務": "RoundReport: 1循環の結果（新規教師局面数と生徒の一致率）を保持する",
  "フィールド": {
    "new_targets": "この循環で得た教師局面数",
    "agreement": "生徒と教師の最善手一致率。0以上1以下"
  }
}
*/
struct RoundReport {
    std::size_t new_targets = 0;
    double agreement = 0.0;
};

/*
{
  "責務": "CycleAction: 循環学習の次の行動（継続または停止理由）を表す",
  "値": {
    "continue_round": "次の循環を行う",
    "stop_max_rounds": "最大循環数に達したため停止",
    "stop_goal_reached": "一致率が目標に達したため停止",
    "stop_stalled": "停滞が忍耐値に達したため停止"
  }
}
*/
enum class CycleAction : std::uint8_t { continue_round, stop_max_rounds, stop_goal_reached, stop_stalled };

/*
{
  "責務": "decide_next_action: 現在の進行状況から次に行う行動を決める",
  "処理": [
    "1: 完了数が最大循環数以上なら stop_max_rounds を返す",
    "2: 最良の一致率が目標以上なら stop_goal_reached を返す",
    "3: 停滞数が忍耐値以上なら stop_stalled を返す",
    "4: それ以外は continue_round を返す"
  ],
  "引数": {
    "state": "現在の進行状況",
    "config": "停止条件"
  },
  "戻り値": "次の行動",
  "エラー": "config.max_rounds・patienceが0ならstd::invalid_argument",
  "副作用": "なし"
}
*/
[[nodiscard]] CycleAction decide_next_action(const CycleState& state, const CycleConfig& config);

/*
{
  "責務": "record_round: 1循環の結果を進行状況へ反映し、改善か停滞かを判定する",
  "処理": [
    "1: 完了数を1増やす",
    "2: 最良値は一致率が大きい方へ常に更新する",
    "3: 新規教師局面数が最低数以上で、かつ最良値より min_agreement_gain 以上高い一致率なら停滞数を0にする",
    "4: それ以外は停滞数を1増やす"
  ],
  "引数": {
    "state": "更新前の進行状況",
    "report": "今回の循環の結果",
    "config": "停滞判定の設定"
  },
  "戻り値": "更新後の進行状況",
  "エラー": "一致率が[0,1]外や非有限ならstd::invalid_argument",
  "副作用": "なし（引数は値渡しで変更しない）"
}
*/
[[nodiscard]] CycleState record_round(CycleState state, const RoundReport& report, const CycleConfig& config);

/*
{
  "責務": "TeacherDataSource: 現在の生徒を guide として教師探索を行い観測を返す口（Core局面への接続は未接続。#233 の依存）",
  "処理": "collect は現在の進行状況に応じて教師探索を行い、TeacherObservation の一覧を返す",
  "引数": "state: 現在の進行状況",
  "戻り値": "教師探索の観測一覧",
  "エラー": "実装側の探索失敗は例外として伝える",
  "副作用": "探索と（実装による）局面評価を行う"
}
*/
class TeacherDataSource {
  public:
    TeacherDataSource() = default;
    TeacherDataSource(const TeacherDataSource&) = delete;
    TeacherDataSource& operator=(const TeacherDataSource&) = delete;
    virtual ~TeacherDataSource() = default;

    [[nodiscard]] virtual std::vector<TeacherObservation> collect(const CycleState& state) = 0;
};

/*
{
  "責務": "StudentTrainer: soft targetで生徒を蒸留学習し、一致率を返す口（学習の実行は未接続。#233 の依存）",
  "処理": "train_and_evaluate は targets で生徒を更新し、評価局面での最善手一致率を返す",
  "引数": "targets: 今回の循環の教師分布。state: 進行状況",
  "戻り値": "生徒と教師の最善手一致率（0以上1以下）",
  "エラー": "実装側の学習失敗は例外として伝える",
  "副作用": "生徒のパラメータとcheckpointを更新する（実装による）"
}
*/
class StudentTrainer {
  public:
    StudentTrainer() = default;
    StudentTrainer(const StudentTrainer&) = delete;
    StudentTrainer& operator=(const StudentTrainer&) = delete;
    virtual ~StudentTrainer() = default;

    [[nodiscard]] virtual double train_and_evaluate(std::span<const SoftTarget> targets, const CycleState& state) = 0;
};

/*
{
  "責務": "ExpertIterationResult: 循環学習の終了時の進行状況・停止理由・各循環の結果を保持する",
  "フィールド": {
    "final_state": "終了時の進行状況",
    "stop_reason": "停止理由（continue_round以外）",
    "rounds": "各循環の結果"
  }
}
*/
struct ExpertIterationResult {
    CycleState final_state;
    CycleAction stop_reason = CycleAction::stop_max_rounds;
    std::vector<RoundReport> rounds;
};

/*
{
  "責務": "run_expert_iteration: 教師データ収集・soft target集計・生徒の蒸留を停止条件まで循環させる",
  "処理": [
    "1: 設定を検証する",
    "2: decide_next_action が continue_round の間、次を繰り返す",
    "3: source.collect で観測を得て build_teacher_targets で集計する",
    "4: trainer.train_and_evaluate で生徒を蒸留し一致率を得る",
    "5: record_round で進行状況を更新し、RoundReport を記録する",
    "6: 停止時の理由と進行状況を返す"
  ],
  "引数": {
    "source": "教師データの口（未接続の実装を注入する）",
    "trainer": "生徒の学習と評価の口（未接続の実装を注入する）",
    "config": "停止条件と集計方針"
  },
  "戻り値": "終了時の進行状況と停止理由、各循環の結果",
  "エラー": "設定不正はstd::invalid_argument。口の例外は変換せず伝える",
  "副作用": "sourceとtrainerを呼び出す。それ以外の外部状態は変更しない"
}
*/
[[nodiscard]] ExpertIterationResult run_expert_iteration(TeacherDataSource& source, StudentTrainer& trainer,
                                                         const CycleConfig& config);

} // namespace kadoka::expert_iteration
