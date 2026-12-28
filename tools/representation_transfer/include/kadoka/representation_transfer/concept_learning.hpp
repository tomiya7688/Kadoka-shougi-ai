#pragma once

/*
{
  "責務": { "concept_learning": "共有latentとゲーム別headの小型表現学習と、転移の効果（悪化を含む）の測定と記録を提供する" },
  "依存": ["concept_transfer.hpp", "標準ライブラリ"],
  "補足": ["ゲーム固有の特徴抽出と実データの供給は呼び出し側の責務（未接続 #258）"]
}
*/

#include "kadoka/representation_transfer/concept_transfer.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <iosfwd>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace kadoka::representation_transfer {

/*
{
  "責務": { "kFeatureCount": "全ゲーム共通の入力特徴の長さ", "kLatentCount": "共有latentの長さ" },
  "補足": ["どちらも仮の値で、実データの特徴を接続するときに見直す（#258）"]
}
*/
inline constexpr std::size_t kFeatureCount = 16; // 仮の値 #258
inline constexpr std::size_t kLatentCount = 8;   // 仮の値 #258

/*
{ "責務": { "FeatureVector": "ゲームごとの局面と行動を共通の長さに写した入力特徴" } }
*/
using FeatureVector = std::array<double, kFeatureCount>;

/*
{ "責務": { "LatentVector": "共有encoderが出力する表現" } }
*/
using LatentVector = std::array<double, kLatentCount>;

/*
{
  "責務": { "TrainingSample": "学習と評価の1件を表す" },
  "フィールド": {
    "features": "有限値の入力特徴",
    "value": "ゲーム固有headの教師値（有限値）",
    "concepts": "概念の教師分布。無ければ概念の損失を使わない"
  }
}
*/
struct TrainingSample {
    FeatureVector features{};
    double value = 0.0;
    std::optional<ConceptWeights> concepts;
};

/*
{
  "責務": { "TransferMethod": "Issue #258の方法候補を列挙する" },
  "補足": ["全手法は共有latent＋ゲーム別headを土台にし、追加する損失だけが異なる"]
}
*/
enum class TransferMethod { SharedLatentHeads, AuxiliaryHead, Contrastive, Distillation };

/*
{
  "責務": { "method_id": "手法の安定した識別子を返す" },
  "引数": { "method": "対象の手法" },
  "戻り値": { "id": "識別子。範囲外はunknown" }
}
*/
[[nodiscard]] std::string_view method_id(TransferMethod method);

/*
{
  "責務": { "TrainingConfig": "学習の設定を保持する" },
  "補足": ["数値はすべて仮の値（#258）"]
}
*/
struct TrainingConfig {
    std::size_t epochs = 100;         // 仮の値 #258
    double learning_rate = 0.05;      // 仮の値 #258
    double concept_weight = 0.3;      // 仮の値 #258
    double contrastive_weight = 0.1;  // 仮の値 #258
    double contrastive_margin = 1.0;  // 仮の値 #258
    double positive_similarity = 0.5; // 仮の値 #258
    double distillation_weight = 0.3; // 仮の値 #258
};

/*
{
  "責務": { "ConceptModel": "共有encoder、共有の概念head、ゲーム別のvalue headを持つ小型モデル" },
  "フィールド": {
    "encoder_": "全ゲーム共通の線形層（tanh活性）",
    "concept_head_": "latentから概念分布を出す共通head",
    "game_heads_": "ゲーム名ごとのvalue head（末尾はバイアス）"
  },
  "補足": ["乱数は自前で生成するため、同じseedと入力なら同じ結果になる"]
}
*/
class ConceptModel {
  public:
    /*
    {
      "責務": { "ConceptModel": "seedから共有層の重みを初期化する" },
      "引数": { "seed": "初期化の種" }
    }
    */
    explicit ConceptModel(std::uint64_t seed);

    /*
    {
      "責務": { "encode": "入力特徴を共有latentへ写す" },
      "引数": { "features": "入力特徴" },
      "戻り値": { "latent": "共有表現" }
    }
    */
    [[nodiscard]] LatentVector encode(const FeatureVector& features) const;

    /*
    {
      "責務": { "predict_concepts": "共通headで概念分布を推定する" },
      "引数": { "features": "入力特徴" },
      "戻り値": { "concepts": "総和1の概念分布" }
    }
    */
    [[nodiscard]] ConceptWeights predict_concepts(const FeatureVector& features) const;

    /*
    {
      "責務": { "predict_value": "ゲーム別headで値を推定する" },
      "引数": { "game": "ゲーム名", "features": "入力特徴" },
      "戻り値": { "value": "推定値" },
      "エラー": { "invalid_argument": "未学習のゲーム" }
    }
    */
    [[nodiscard]] double predict_value(std::string_view game, const FeatureVector& features) const;

    /*
    {
      "責務": { "train": "1ゲーム分のサンプルで確率的勾配降下の学習を行う" },
      "処理": [
        "入力と設定を検証する",
        "value損失と、手法に応じた概念・蒸留の損失で更新する",
        "Contrastiveでは隣り合う2件のlatentを概念の類似度に応じて近づけるか離す"
      ],
      "引数": {
        "game": "ゲーム名",
        "samples": "学習データ",
        "method": "手法",
        "config": "設定",
        "teacher": "蒸留の教師。Distillation以外では無視し、nullptrなら蒸留しない"
      },
      "副作用": { "モデル": "共有層とゲーム別headを更新する" },
      "エラー": { "invalid_argument": "空のゲーム名や入力、非有限値、不正な設定" }
    }
    */
    void train(const std::string& game, std::span<const TrainingSample> samples, TransferMethod method,
               const TrainingConfig& config, const ConceptModel* teacher = nullptr);

    /*
    {
      "責務": { "evaluate": "valueの平均二乗誤差を返す" },
      "引数": { "game": "ゲーム名", "samples": "評価データ" },
      "戻り値": { "loss": "平均二乗誤差" },
      "エラー": { "invalid_argument": "空の評価データや未学習のゲーム" }
    }
    */
    [[nodiscard]] double evaluate(std::string_view game, std::span<const TrainingSample> samples) const;

  private:
    std::array<std::array<double, kFeatureCount>, kLatentCount> encoder_{};
    std::array<std::array<double, kLatentCount>, kConceptCount> concept_head_{};
    std::map<std::string, std::array<double, kLatentCount + 1>, std::less<>> game_heads_;
};

/*
{ "責務": { "TransferOutcome": "転移の判定（改善・差なし・悪化）を表す" } }
*/
enum class TransferOutcome { Positive, Neutral, Negative };

/*
{
  "責務": { "TransferRecord": "1回の転移比較の正式な記録を保持する" },
  "フィールド": {
    "source_game": "転移元", "target_game": "転移先", "method": "手法",
    "baseline_loss": "転移なしの平均損失", "transfer_loss": "転移ありの平均損失",
    "margin": "差なしとみなす幅", "seed_count": "比較したseed数",
    "negative_seed_count": "悪化したseed数", "outcome": "平均損失の差による判定"
  }
}
*/
struct TransferRecord {
    std::string source_game;
    std::string target_game;
    TransferMethod method = TransferMethod::SharedLatentHeads;
    double baseline_loss = 0.0;
    double transfer_loss = 0.0;
    double margin = 0.0;
    std::size_t seed_count = 0;
    std::size_t negative_seed_count = 0;
    TransferOutcome outcome = TransferOutcome::Neutral;
};

/*
{
  "責務": { "classify_transfer": "転移あり・なしの損失差から判定する" },
  "引数": { "baseline_loss": "転移なし", "transfer_loss": "転移あり", "margin": "差なしとみなす幅" },
  "戻り値": { "outcome": "差がmarginを超えて増えればNegative、超えて減ればPositive" },
  "エラー": { "invalid_argument": "非有限値や負のmargin" }
}
*/
[[nodiscard]] TransferOutcome classify_transfer(double baseline_loss, double transfer_loss, double margin);

/*
{
  "責務": { "TransferExperiment": "転移比較の入力を保持する" },
  "補足": ["target_trainとtarget_evalは呼び出し側で分割しておく"]
}
*/
struct TransferExperiment {
    std::string source_game;
    std::string target_game;
    std::vector<TrainingSample> source_train;
    std::vector<TrainingSample> target_train;
    std::vector<TrainingSample> target_eval;
    std::vector<std::uint64_t> seeds;
    TrainingConfig config;
    double margin = 0.01; // 仮の値 #258
};

/*
{
  "責務": { "run_transfer_experiment": "同じseed・データ・設定で、転移元の事前学習の有無だけを変えて比べる" },
  "処理": ["seedごとに転移なしと転移ありを学習する", "転移先の評価損失を平均して判定する"],
  "引数": { "experiment": "入力", "method": "手法" },
  "戻り値": { "record": "比較の記録" },
  "エラー": { "invalid_argument": "seedや学習データが空、同じゲーム同士、学習の発散" }
}
*/
[[nodiscard]] TransferRecord run_transfer_experiment(const TransferExperiment& experiment, TransferMethod method);

/*
{
  "責務": { "write_transfer_record": "記録をJSONの1行として書く" },
  "処理": ["改善や差なしも含め、判定に関係なく全件を書けるようにする"],
  "引数": { "out": "追記先", "record": "記録" },
  "副作用": { "out": "1行追加する" },
  "エラー": { "runtime_error": "書き込み失敗" }
}
*/
void write_transfer_record(std::ostream& out, const TransferRecord& record);

/*
{
  "責務": { "make_default_concept_mapping": "5ゲームの行動分類を概念重みへ写す初期の対応表を作る" },
  "戻り値": { "table": "初期の対応表" },
  "補足": ["重みは手作業の仮の値。行動分類キーを実際の着手へ割り当てる処理は未接続 #258"]
}
*/
[[nodiscard]] ConceptMappingTable make_default_concept_mapping();

} // namespace kadoka::representation_transfer
