#pragma once

// 系統別の学習器の本体（表形式の重み）と、学習テンプレートRegistryへの登録。Issue #211。
// 更新の式は learning_updates.hpp と layer_update_contract.hpp だけを使う。
// 仕様と選んだ案は doc/training/TRAINER_CONTRACT_V1.md の「決定した仕様（#211）」を参照する。

#include "kadoka/ai_technique/learning_family.hpp"
#include "kadoka/training/training_template_registry.hpp"

#include <cstdint>
#include <iosfwd>
#include <map>
#include <string>
#include <vector>

namespace kadoka::shogi::training {

using ::kadoka::ai_technique::LearningFamily;

/*
{
  "責務": { "LearnerRecord": "学習データの1手。指された手（action）と教師値（target）を別々に持つ" },
  "フィールド": {
    "episode": "対局などの単位の識別子。同じ値の連続する行を1つの系列とする",
    "state": "局面のキー（例: SFEN）",
    "action": "指された手。教師値としては使わない",
    "reward": "この手の報酬",
    "target": "教師値（teacher target）。self_play では系列の先頭行の値を先手視点の結果とする",
    "source_strength": "出所の強さ [0, 1]",
    "confidence": "確からしさ [0, 1]",
    "actions": "この局面の合法手。方策・Q の系統で使う",
    "teacher_logits": "蒸留の教師の論理値（actions と同じ順序）"
  }
}
*/
struct LearnerRecord {
    std::string episode{};
    std::string state{};
    std::string action{};
    double reward{0.0};
    double target{0.0};
    double source_strength{0.0};
    double confidence{0.0};
    std::vector<std::string> actions{};
    std::vector<double> teacher_logits{};
};

/*
{
  "責務": { "LearnerModel": "学習結果（表形式の重み）と、再開に必要な設定" },
  "フィールド": {
    "family": "学習の系統",
    "parameters": "ハイパーパラメータ（テンプレートの名前と値）",
    "dataset_version": "最後に学習した dataset の版",
    "seed": "乱数の種",
    "epochs_done": "これまでに終えた周回数",
    "draws": "これまでに消費した乱数の数（アンサンブルの再開に使う）",
    "values": "局面ごとの評価値（Raw の単一の学習器）",
    "members": "局面ごとの構成要素の評価値（Integrated。ensemble だけ）",
    "logits": "局面・手ごとの方策の論理値",
    "q_values": "局面・手ごとの行動価値"
  }
}
*/
struct LearnerModel {
    LearningFamily family{LearningFamily::value};
    std::map<std::string, double> parameters{};
    std::string dataset_version{};
    std::uint64_t seed{0};
    std::uint64_t epochs_done{0};
    std::uint64_t draws{0};
    std::map<std::string, double> values{};
    std::map<std::string, std::vector<double>> members{};
    std::map<std::string, std::map<std::string, double>> logits{};
    std::map<std::string, std::map<std::string, double>> q_values{};
};

/*
{
  "責務": { "LearnerReport": "学習1回分の結果" },
  "フィールド": {
    "records": "データの行数",
    "updates": "行を更新に使った回数（行数 × 周回数）",
    "metrics": "学習後の診断値（value_mse、policy_nll、q_mse、total_loss のうち該当するもの）"
  }
}
*/
struct LearnerReport {
    std::uint64_t records{0};
    std::uint64_t updates{0};
    std::map<std::string, double> metrics{};
};

/*
{
  "責務": { "learner_template_id": "系統から学習テンプレートの識別子を作る" },
  "引数": { "family": "学習の系統" },
  "戻り値": { "id": "\"learner_\" と系統名をつないだ文字列" }
}
*/
[[nodiscard]] std::string learner_template_id(LearningFamily family);

/*
{
  "責務": { "learner_training_template": "系統の学習テンプレート（ハイパーパラメータの範囲と既定値）を作る" },
  "引数": { "family": "学習の系統" },
  "戻り値": { "template": "版1の学習テンプレート" },
  "エラー": { "std::invalid_argument": "未知の系統" }
}
*/
[[nodiscard]] TrainingTemplate learner_training_template(LearningFamily family);

/*
{
  "責務": { "register_learner_training_templates": "全系統の学習テンプレートを registry へ登録する" },
  "引数": { "registry": "登録先" },
  "戻り値": { "void": "なし" },
  "エラー": { "TrainingTemplateRegistryError": "同じ識別子と版が登録済み（登録先は変更しない）" }
}
*/
void register_learner_training_templates(TrainingTemplateRegistry& registry);

/*
{
  "責務": { "make_learner_model": "テンプレートの既定値と指定値から、未学習のモデルを作る" },
  "引数": { "family": "学習の系統", "overrides": "既定値を置き換える値", "seed": "乱数の種" },
  "戻り値": { "model": "重みが空のモデル" },
  "エラー": { "std::invalid_argument": "未知の名前、範囲外、整数の項目に小数" }
}
*/
[[nodiscard]] LearnerModel make_learner_model(LearningFamily family, const std::map<std::string, double>& overrides,
                                              std::uint64_t seed);

/*
{
  "責務": { "read_learner_records": "タブ区切り9列の学習データを読む" },
  "引数": { "in": "入力。空行と # で始まる行は読み飛ばす" },
  "戻り値": { "records": "行の列" },
  "エラー": { "std::invalid_argument": "列数・数値・重みの範囲の違反、系列が分断されている、行が無い" }
}
*/
[[nodiscard]] std::vector<LearnerRecord> read_learner_records(std::istream& in);

/*
{
  "責務": { "synthetic_learner_records": "全系統で使える小さな合成データを返す" },
  "引数": {},
  "戻り値": { "records": "固定の4系列・各3手" }
}
*/
[[nodiscard]] std::vector<LearnerRecord> synthetic_learner_records();

/*
{
  "責務": { "train_learner": "系統の更新式で、parameters の epochs 回だけ学習する" },
  "引数": { "model": "学習するモデル（更新する）", "records": "学習データ", "dataset_version": "dataset の版" },
  "戻り値": { "report": "行数・更新回数・診断値" },
  "副作用": { "model": "重みと周回数を更新する。失敗時は変更しない" },
  "エラー": { "std::invalid_argument": "データが空、版が空、系統に必要な列が無い" }
}
*/
LearnerReport train_learner(LearnerModel& model, const std::vector<LearnerRecord>& records,
                            const std::string& dataset_version);

/*
{
  "責務": { "TuningResult": "学習データから選んだ調整値と、その検証の結果" },
  "フィールド": {
    "values": "選んだ値。呼び出し側が指定した名前は含めない",
    "validation_episodes": "検証に使った系列の数（各系列は1回ずつ検証に使う）。0 は系列が1つだけで、学習データを代用したことを表す",
    "validation_score": "選んだ値の検証損失（小さいほど良い）"
  }
}
*/
struct TuningResult {
    std::map<std::string, double> values{};
    std::uint64_t validation_episodes{0};
    double validation_score{0.0};
};

/*
{
  "責務": { "tune_parameters": "指定されていない調整対象の値を、学習データから検証損失が最小になる値として選ぶ" },
  "処理": [
    "系列を K 折に分ける（K は系列数と 4 の小さい方。系列が1つだけなら学習データで代用する）",
    "学習率を先に、続けて各調整対象を、既定値と対数の目盛り（または2の累乗、確率は0.1刻み）で評価する",
    "対数の目盛りでは最良の値の前後に √10 倍と 1/√10 倍を追加で評価する",
    "各折は学習用で学習し、検証用の診断値（value_mse、policy_nll、q_mse の和）の平均で比べる。同点は先に評価した値"
  ],
  "引数": {
    "family": "学習の系統",
    "fixed": "呼び出し側が指定した値（調整しない）",
    "records": "学習データ",
    "seed": "乱数の種（学習と検証で同じ種を使う）"
  },
  "戻り値": { "result": "選んだ値と検証の結果" },
  "エラー": { "std::invalid_argument": "データが空、列が足りない" }
}
*/
[[nodiscard]] TuningResult tune_parameters(LearningFamily family, const std::map<std::string, double>& fixed,
                                           const std::vector<LearnerRecord>& records, std::uint64_t seed);

/*
{
  "責務": { "content_dataset_version": "学習データの内容から dataset の版を作る（同じ内容なら同じ版）" },
  "処理": ["各行の全フィールドを固定の書式の文字列にし、FNV-1a 64bit のハッシュを取る"],
  "引数": { "records": "学習データ" },
  "戻り値": { "version": "\"records-\" と16桁の16進数" }
}
*/
[[nodiscard]] std::string content_dataset_version(const std::vector<LearnerRecord>& records);

/*
{
  "責務": { "save_learner_model": "モデルをテキストで書き出す" },
  "引数": { "model": "モデル", "out": "出力先" },
  "戻り値": { "void": "なし" },
  "エラー": { "std::runtime_error": "書き出しに失敗した" }
}
*/
void save_learner_model(const LearnerModel& model, std::ostream& out);

/*
{
  "責務": { "load_learner_model": "save_learner_model の出力を読み戻す" },
  "引数": { "in": "入力" },
  "戻り値": { "model": "読み戻したモデル" },
  "エラー": { "std::runtime_error": "見出し・行の形式が違う、末尾の end が無い" }
}
*/
[[nodiscard]] LearnerModel load_learner_model(std::istream& in);

} // namespace kadoka::shogi::training
