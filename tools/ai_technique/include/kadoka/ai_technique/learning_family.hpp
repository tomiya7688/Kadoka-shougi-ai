#pragma once

// 学習ファミリ（TD・Policy・Value・Offline RL・Distillation など）を Issue #205 の共通 Trainer 契約へ載せる層。Issue #211。
// 観測された手（Experience::move）は教師にせず、教師値（Experience::outcome）だけを学習に使う。
// 教師の強さ・確からしさ・付け替え履歴・出所は TeacherAnnotation に残し、重み付き学習で使えるようにする。
// 既定値の根拠と退けた案は doc/training/TRAINER_CONTRACT_V1.md の「#211 の決定」を参照する。

#include "kadoka/ai_technique/contract.hpp"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iomanip>
#include <istream>
#include <map>
#include <optional>
#include <ostream>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace kadoka::ai_technique {

/*
{
  "責務": { "LearningFamily": "学習の系統を表す。Issue #211 の対象一覧に対応する" },
  "値": {
    "td": "1 手先の時間差学習（TD(0)）",
    "n_step_td": "n 手先までの時間差学習",
    "td_lambda": "TD(lambda)。複数の手先の重み付き和",
    "policy": "方策（手の確率）の学習",
    "value": "局面評価（期待値）の学習",
    "q": "手ごとの行動価値の学習",
    "policy_value": "方策と評価の同時学習",
    "offline_rl": "オフライン強化学習（advantage 重み付きを含む）",
    "self_play": "自己対局から学習する系統（リーグを含む）",
    "distillation": "教師モデルの出力を教師値にする蒸留",
    "multi_task": "複数課題・カリキュラムの学習",
    "ensemble": "複数学習器の合議による学習"
  },
  "補足": ["curriculum は multi_task に含める（#211 の対象一覧を 12 系統に畳んだ #211 仮の決定）"]
}
*/
enum class LearningFamily : std::uint8_t {
    td,
    n_step_td,
    td_lambda,
    policy,
    value,
    q,
    policy_value,
    offline_rl,
    self_play,
    distillation,
    multi_task,
    ensemble,
};

/*
{
  "責務": { "kLearningFamilies": "全ての学習の系統を列挙した配列。名前からの逆引きと試験に使う" }
}
*/
inline constexpr LearningFamily kLearningFamilies[] = {
    LearningFamily::td,           LearningFamily::n_step_td,  LearningFamily::td_lambda,
    LearningFamily::policy,       LearningFamily::value,      LearningFamily::q,
    LearningFamily::policy_value, LearningFamily::offline_rl, LearningFamily::self_play,
    LearningFamily::distillation, LearningFamily::multi_task, LearningFamily::ensemble,
};

/*
{
  "責務": { "learning_family_name": "学習の系統を manifest や記録で使う英小文字の名前へ変換する" },
  "処理": ["LearningFamily の値ごとに固定の名前を返す", "列挙に無い値は std::invalid_argument を投げる"],
  "引数": { "family": "変換する学習の系統" },
  "戻り値": { "name": "学習の系統の名前（例: \"n_step_td\"）" },
  "エラー": { "std::invalid_argument": "列挙に無い値" }
}
*/
inline std::string_view learning_family_name(LearningFamily family) {
    switch (family) {
    case LearningFamily::td:
        return "td";
    case LearningFamily::n_step_td:
        return "n_step_td";
    case LearningFamily::td_lambda:
        return "td_lambda";
    case LearningFamily::policy:
        return "policy";
    case LearningFamily::value:
        return "value";
    case LearningFamily::q:
        return "q";
    case LearningFamily::policy_value:
        return "policy_value";
    case LearningFamily::offline_rl:
        return "offline_rl";
    case LearningFamily::self_play:
        return "self_play";
    case LearningFamily::distillation:
        return "distillation";
    case LearningFamily::multi_task:
        return "multi_task";
    case LearningFamily::ensemble:
        return "ensemble";
    }
    throw std::invalid_argument("unknown learning family");
}

/*
{
  "責務": { "learning_family_from_name": "学習の系統の名前から列挙値を求める" },
  "処理": ["kLearningFamilies を順に、learning_family_name と一致するものを探す"],
  "引数": { "name": "学習の系統の名前" },
  "戻り値": { "family": "一致した系統。無ければ empty" }
}
*/
inline std::optional<LearningFamily> learning_family_from_name(std::string_view name) {
    for (const LearningFamily family : kLearningFamilies) {
        if (learning_family_name(family) == name) {
            return family;
        }
    }
    return std::nullopt;
}

/*
{
  "責務": { "TeacherAnnotation": "教師値に付く出所と信頼の情報を表す。学習器は教師値をこの情報とともに扱う" },
  "フィールド": {
    "source_strength": "教師の出所の強さ。[0, 1]。既定 0.5（#211 仮）",
    "confidence": "教師値の確からしさ。[0, 1]。既定 0.5（#211 仮）",
    "relabel_history": "付け替えの履歴。各要素は空でない文字列（付け替えの理由や版の記録）",
    "source_id": "教師の出所の識別子（dataset の版や教師モデルの id）。空は不可"
  },
  "補足": [
    "既定値は中立の 0.5（#211 仮）。1.0 は未検証の教師を全面的に信じるため退けた。0.0 は学習に一切使われないため退けた",
    "source_id は既定で空にし、呼び出し側が必ず付けるようにする（出所の付け忘れを検査で拒否する）"
  ]
}
*/
struct TeacherAnnotation {
    double source_strength{0.5}; // #211 仮
    double confidence{0.5};      // #211 仮
    std::vector<std::string> relabel_history{};
    std::string source_id{};
};

/*
{
  "責務": { "validate_teacher_annotation": "教師の付加情報が契約の範囲内かを検査する" },
  "処理": [
    "source_strength と confidence が有限かつ [0, 1] であることを確かめる",
    "relabel_history の各要素が空でないことを確かめる",
    "source_id が空でないことを確かめる"
  ],
  "引数": { "annotation": "検査する教師の付加情報" },
  "戻り値": { "なし": "検査を通れば何もしない" },
  "エラー": { "std::invalid_argument": "範囲外の値、空の付け替え履歴要素、空の source_id" }
}
*/
inline void validate_teacher_annotation(const TeacherAnnotation& annotation) {
    const double values[] = {annotation.source_strength, annotation.confidence};
    for (const double value : values) {
        if (!std::isfinite(value) || value < 0.0 || value > 1.0) {
            throw std::invalid_argument("source_strength and confidence must be finite and within [0, 1]");
        }
    }
    for (const auto& entry : annotation.relabel_history) {
        if (entry.empty()) {
            throw std::invalid_argument("relabel_history must not contain empty entries");
        }
    }
    if (annotation.source_id.empty()) {
        throw std::invalid_argument("source_id must not be empty");
    }
}

/*
{
  "責務": { "teacher_weight": "教師値の損失の重みを求める。重み付き学習の器が使う（reference trainer は使わない）" },
  "処理": ["source_strength と confidence の積を返す。両方が [0, 1] なので結果も [0, 1]"],
  "引数": { "annotation": "検査済みの教師の付加情報" },
  "戻り値": { "weight": "[0, 1] の重み" },
  "補足": ["積は #211 仮の決定。加重の形は重み付き学習の Issue で見直す"]
}
*/
inline double teacher_weight(const TeacherAnnotation& annotation) {
    return annotation.source_strength * annotation.confidence;
}

/*
{
  "責務": { "LearningRecord": "学習1件の記録。観測された手（experience.move）と教師値（experience.outcome）を分けて持つ" },
  "フィールド": {
    "experience": "#205 の経験。move は観測された手で教師にしない。outcome は教師値で、学習と検証に必須",
    "annotation": "教師値の出所と信頼の情報"
  },
  "補足": ["教師値が無い（outcome が empty）記録は学習にも検証にも使えないため拒否する"]
}
*/
template <class Move> struct LearningRecord {
    Experience<Move> experience{};
    TeacherAnnotation annotation{};
};

/*
{
  "責務": { "LearningFamilyConfig": "学習の系統と共通の学習設定、dataset の版を束ねる" },
  "フィールド": {
    "family": "学習の系統",
    "training": "#205 の学習設定（混合比率と種）",
    "dataset_version": "学習に使う dataset の版。空は不可"
  }
}
*/
struct LearningFamilyConfig {
    LearningFamily family{LearningFamily::value};
    TrainingConfig training{};
    std::string dataset_version{};
};

/*
{
  "責務": { "validate_learning_family_config": "学習の系統の設定が契約の範囲内かを検査する" },
  "処理": [
    "family が列挙の範囲内であることを確かめる",
    "training を validate_training_config で検査する",
    "dataset_version が空でないことを確かめる"
  ],
  "引数": { "config": "検査する学習の系統の設定" },
  "戻り値": { "なし": "検査を通れば何もしない" },
  "エラー": { "std::invalid_argument": "列挙の範囲外、比率の違反、空の dataset_version" }
}
*/
inline void validate_learning_family_config(const LearningFamilyConfig& config) {
    (void)learning_family_name(config.family);
    validate_training_config(config.training);
    if (config.dataset_version.empty()) {
        throw std::invalid_argument("dataset_version must not be empty");
    }
}

/*
{
  "責務": { "validate_learning_records": "学習記録の教師値と教師の付加情報が契約の範囲内かを検査する" },
  "処理": [
    "各記録の outcome が有ることを確かめる",
    "各記録の annotation を validate_teacher_annotation で検査する"
  ],
  "引数": { "records": "検査する学習記録の列" },
  "戻り値": { "なし": "検査を通れば何もしない" },
  "エラー": { "std::invalid_argument": "教師値が無い記録、または付加情報の違反" }
}
*/
template <class Move> inline void validate_learning_records(std::span<const LearningRecord<Move>> records) {
    for (const auto& record : records) {
        if (!record.experience.outcome.has_value()) {
            throw std::invalid_argument("teacher target (outcome) is required for every learning record");
        }
        validate_teacher_annotation(record.annotation);
    }
}

/*
{
  "責務": { "weighted_mean_outcome": "教師の付加情報から求めた重みで教師値を平均する。重み付き学習の基礎式（#211 仮）" },
  "処理": [
    "records が空でないことを確かめる",
    "records を validate_learning_records で検査する",
    "各記録の重み teacher_weight(annotation) を求め、重みの総和と重み付きの和を積み上げる",
    "重みの総和が正であることを確かめる",
    "重み付きの和を重みの総和で割った値を返す"
  ],
  "引数": { "records": "学習記録の列" },
  "戻り値": { "mean": "重み付きの教師値の平均 sum(w * outcome) / sum(w)" },
  "エラー": { "std::invalid_argument": "空の列、教師値や付加情報の違反、重みの総和が 0 以下" },
  "補足": [
    "観測された手（move）は使わない",
    "重みの形（source_strength と confidence の積）は #211 仮。損失の形を含めて重み付き学習の器の Issue で見直す",
    "学習器（checkpoint を持つ Trainer）としての接続は未実装（依存: 系統ごとの学習器の Issue）"
  ]
}
*/
template <class Move> inline double weighted_mean_outcome(std::span<const LearningRecord<Move>> records) {
    if (records.empty()) {
        throw std::invalid_argument("weighted mean requires at least one record");
    }
    validate_learning_records(records);
    double weight_sum = 0.0;
    double weighted_sum = 0.0;
    for (const auto& record : records) {
        const double weight = teacher_weight(record.annotation);
        weight_sum += weight;
        weighted_sum += weight * *record.experience.outcome;
    }
    if (!(weight_sum > 0.0)) {
        throw std::invalid_argument("total teacher weight must be positive");
    }
    return weighted_sum / weight_sum;
}

/*
{
  "責務": { "MeanOutcomeTrainer": "教師値の平均を学ぶ軽量な reference Trainer。TrainerLike を満たす" },
  "処理": {
    "train": "train 用の経験の教師値（outcome）の平均を保存する。損失は学習データの平均二乗誤差",
    "evaluate": "heldout の経験について、保存した平均と教師値の平均二乗誤差を返す（状態は変えない）",
    "save_checkpoint": "平均と件数を 1 行の文字列で書く",
    "load_checkpoint": "書かれた平均と件数を読み、形式が違えば拒否する"
  },
  "補足": [
    "観測された手（move）は見ない。手を変えても結果は変わらない（試験で確かめる）",
    "seed と confidence、source_strength は使わない（重み付き学習の器の Issue で扱う）",
    "checkpoint の形式は 'kadoka-mean-outcome-v1' の見出しに続けて平均と件数"
  ]
}
*/
class MeanOutcomeTrainer {
  public:
    /*
    {
      "責務": { "train": "train 用の経験の教師値の平均を求めて保存する" },
      "処理": [
        "config を validate_training_config で検査する",
        "各経験の split が train であり outcome があることを確かめる",
        "outcome の平均と平均二乗誤差を求める",
        "平均と件数を保存して TrainReport を返す"
      ],
      "引数": { "batch": "train 用の経験の列", "config": "学習の設定（種は使わない）" },
      "戻り値": { "report": "件数・更新数 1・学習データの平均二乗誤差・checkpoint の識別子" },
      "エラー": { "std::invalid_argument": "空の batch、train 以外の経験、outcome が無い経験、比率の違反" },
      "副作用": { "this": "平均と件数が更新される" }
    }
    */
    template <class Move> TrainReport train(std::span<const Experience<Move>> batch, const TrainingConfig& config) {
        validate_training_config(config);
        if (batch.empty()) {
            throw std::invalid_argument("train batch must not be empty");
        }
        double sum = 0.0;
        for (const auto& experience : batch) {
            if (experience.split != Split::train || !experience.outcome.has_value()) {
                throw std::invalid_argument("train accepts only train experiences with an outcome");
            }
            sum += *experience.outcome;
        }
        const double mean = sum / static_cast<double>(batch.size());
        double squared = 0.0;
        for (const auto& experience : batch) {
            const double diff = *experience.outcome - mean;
            squared += diff * diff;
        }
        mean_ = mean;
        samples_ = static_cast<std::uint64_t>(batch.size());
        trained_ = true;
        return TrainReport{samples_, 1, squared / static_cast<double>(batch.size()), std::string(kCheckpointId)};
    }

    /*
    {
      "責務": { "evaluate": "heldout の教師値について保存した平均との平均二乗誤差を返す" },
      "処理": [
        "学習済みであることを確かめる",
        "各経験の split が heldout で outcome があることを確かめる",
        "平均二乗誤差を 'mse' の指標として返す"
      ],
      "引数": { "batch": "heldout の経験の列" },
      "戻り値": { "metrics": "{\"mse\": 平均二乗誤差}" },
      "エラー": { "std::invalid_argument": "空の batch、heldout 以外の経験、outcome が無い経験", "std::logic_error": "未学習" },
      "副作用": { "なし": "状態は変えない" }
    }
    */
    template <class Move> Metrics evaluate(std::span<const Experience<Move>> batch) const {
        if (!trained_) {
            throw std::logic_error("evaluate requires a trained MeanOutcomeTrainer");
        }
        if (batch.empty()) {
            throw std::invalid_argument("evaluate batch must not be empty");
        }
        double squared = 0.0;
        for (const auto& experience : batch) {
            if (experience.split != Split::heldout || !experience.outcome.has_value()) {
                throw std::invalid_argument("evaluate accepts only heldout experiences with an outcome");
            }
            const double diff = *experience.outcome - mean_;
            squared += diff * diff;
        }
        return Metrics{{"mse", squared / static_cast<double>(batch.size())}};
    }

    /*
    {
      "責務": { "save_checkpoint": "学習済みの平均と件数を stream へ書く" },
      "処理": [
        "学習済みであることを確かめる",
        "見出し・平均（17 桁）・件数を 1 行ずつ書き、出力の精度を元に戻す"
      ],
      "引数": { "out": "書き込み先の stream" },
      "戻り値": { "なし": "書けば何もしない" },
      "エラー": { "std::logic_error": "未学習" },
      "副作用": { "out": "文字列が書かれる" }
    }
    */
    void save_checkpoint(std::ostream& out) const {
        if (!trained_) {
            throw std::logic_error("save_checkpoint requires a trained MeanOutcomeTrainer");
        }
        const auto old_precision = out.precision(17);
        out << kCheckpointHeader << '\n' << mean_ << ' ' << samples_ << '\n';
        out.precision(old_precision);
    }

    /*
    {
      "責務": { "load_checkpoint": "stream から平均と件数を読み、学習済みの状態に戻す" },
      "処理": [
        "見出しが kadoka-mean-outcome-v1 であることを確かめる",
        "平均が有限で、件数が 1 以上であることを確かめる",
        "平均と件数を置き換える"
      ],
      "引数": { "in": "読み込み元の stream" },
      "戻り値": { "なし": "読めば状態を置き換える" },
      "エラー": { "std::runtime_error": "見出しの違い、読めない値、範囲外の値" },
      "副作用": { "this": "平均と件数が置き換わる" }
    }
    */
    void load_checkpoint(std::istream& in) {
        std::string header;
        if (!std::getline(in, header) || header != kCheckpointHeader) {
            throw std::runtime_error("checkpoint header does not match kadoka-mean-outcome-v1");
        }
        double mean = 0.0;
        std::uint64_t samples = 0;
        if (!(in >> mean >> samples)) {
            throw std::runtime_error("checkpoint body cannot be read");
        }
        if (!std::isfinite(mean) || samples == 0) {
            throw std::runtime_error("checkpoint values are out of range");
        }
        mean_ = mean;
        samples_ = samples;
        trained_ = true;
    }

  private:
    /*
    {
      "責務": { "kCheckpointHeader": "checkpoint の見出し。形式が違えば読み込みを拒否する" }
    }
    */
    static constexpr std::string_view kCheckpointHeader = "kadoka-mean-outcome-v1";
    /*
    {
      "責務": { "kCheckpointId": "TrainReport に入れる checkpoint の識別子" }
    }
    */
    static constexpr std::string_view kCheckpointId = "mean-outcome@v1";

    double mean_{0.0};
    std::uint64_t samples_{0};
    bool trained_{false};
};

/*
{
  "責務": { "checked_learning_train": "学習記録を検査し、学習の系統の設定とともに Trainer::train へ渡す" },
  "処理": [
    "config を validate_learning_family_config で検査する",
    "records を validate_learning_records で検査する",
    "記録の experience を並べた batch を作る",
    "checked_train(trainer, batch, config.training) を呼んで結果を返す"
  ],
  "引数": {
    "trainer": "学習を行う Trainer（TrainerLike を満たす）",
    "family": "学習の系統の設定",
    "records": "学習用の記録の列"
  },
  "戻り値": { "report": "Trainer::train の結果" },
  "エラー": { "std::invalid_argument": "設定の違反、教師値の無い記録、heldout の混入など（checked_train の規則）" },
  "副作用": { "trainer": "Trainer の状態が学習により更新される" }
}
*/
template <class T, class Move>
    requires TrainerLike<T, Move>
TrainReport checked_learning_train(T& trainer, const LearningFamilyConfig& family,
                                   std::span<const LearningRecord<Move>> records) {
    validate_learning_family_config(family);
    validate_learning_records(records);
    std::vector<Experience<Move>> batch;
    batch.reserve(records.size());
    for (const auto& record : records) {
        batch.push_back(record.experience);
    }
    return checked_train(trainer, std::span<const Experience<Move>>(batch), family.training);
}

/*
{
  "責務": { "checked_learning_evaluate": "検証用の学習記録を検査し、Trainer::evaluate へ渡す" },
  "処理": [
    "records を validate_learning_records で検査する",
    "記録の experience を並べた batch を作る",
    "checked_evaluate(trainer, batch) を呼んで結果を返す"
  ],
  "引数": {
    "trainer": "評価を行う Trainer（TrainerLike を満たす）",
    "records": "検証用の記録の列"
  },
  "戻り値": { "metrics": "Trainer::evaluate の結果" },
  "エラー": { "std::invalid_argument": "教師値の無い記録、付加情報の違反、train の混入（checked_evaluate の規則）" },
  "副作用": { "なし": "Trainer の状態は変えない（実装の規則）" }
}
*/
template <class T, class Move>
    requires TrainerLike<T, Move>
Metrics checked_learning_evaluate(T& trainer, std::span<const LearningRecord<Move>> records) {
    validate_learning_records(records);
    std::vector<Experience<Move>> batch;
    batch.reserve(records.size());
    for (const auto& record : records) {
        batch.push_back(record.experience);
    }
    return checked_evaluate(trainer, std::span<const Experience<Move>>(batch));
}

} // namespace kadoka::ai_technique
