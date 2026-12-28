#pragma once

#include "kadoka/best/participant_registry.hpp"
#include "kadoka/dormant/dormant_library.hpp"
#include "kadoka/engine.hpp"
#include "kadoka/position.hpp"
#include "kadoka/pure_cma_es/cma_training.hpp"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

/*
{
  "責務": { "dormant_ai": "冬眠する図書館の学習核を将棋へつなぐ（特徴・教師・データ recipe・モデル版・Engine・競技個体・比較と測定）" },
  "補足": ["対局と League の実行は kadoka::pure_cma_es の共通の関数を再利用し、重複して作らない（Issue #557）"]
}
*/
namespace kadoka::dormant {

// Registry 上の識別子（名称はユーザー確定前の提案。#557）
inline constexpr std::string_view kDormantRegistryId = "dormant_library_cl";
// 特徴の並びと意味の版。変えたら必ず版を上げる（#557）
inline constexpr std::string_view kShogiFeatureSchemaId = "dormant_library.features.v1";
// モデル保存形式の版（#557）
inline constexpr std::string_view kModelFormatId = "kadoka.dormant_library.model.v1";
// 盤上の生駒7・成駒6・持ち駒7の差と、玉安全差1（#557）
inline constexpr std::size_t kShogiFeatureCount = 21;
// 教師値・予測値 1.0 に対応するセンチポーン（飛車1枚。#557）
inline constexpr double kCentipawnScale = 1000.0;

/*
{
  "責務": { "shogi_features": "局面の特徴量を手番側の視点で返す" },
  "処理": [
    "盤上の生駒・成駒と持ち駒の枚数差（手番側 − 相手側）を駒種ごとに数えて 4 で割る",
    "玉安全差（KingSafetyEvaluator − MaterialEvaluator）を 100 で割って末尾に置く"
  ],
  "引数": { "position": "評価する局面（変更しない）" },
  "戻り値": { "features": "kShogiFeatureCount 個の特徴量" }
}
*/
[[nodiscard]] std::vector<double> shogi_features(const shogi::Position& position);

/*
{
  "責務": { "TeacherKind": "教師値を作る Core の評価関数の種類（相手・戦型の違いの代わり）を表す" }
}
*/
enum class TeacherKind { material, king_safety };

/*
{
  "責務": { "GenerationRecipe": "1世代ぶんの独立データ（外部棋譜を使わない）の作り方を保持する" },
  "フィールド": {
    "generation": "世代番号（1以上、昇順）",
    "seed": "無作為対局の乱数の種",
    "train_positions・holdout_positions": "学習用と holdout の局面数。既定 200・50",
    "min_plies・max_plies": "開始局面から無作為に指す手数の範囲",
    "start_sfen": "戦型を表す開始局面。空なら平手初期局面",
    "teacher": "教師の評価関数",
    "teacher_depth": "教師の αβ 探索の深さ（1以上）"
  }
}
*/
struct GenerationRecipe {
    std::uint32_t generation = 1;
    std::uint64_t seed = 1;             // 既定値（#557）
    std::size_t train_positions = 200;  // 既定値（#557）
    std::size_t holdout_positions = 50; // 既定値（#557）
    unsigned min_plies = 4;             // 既定値（#557）
    unsigned max_plies = 40;            // 既定値（#557）
    std::string start_sfen{};
    TeacherKind teacher = TeacherKind::material;
    int teacher_depth = 1; // 既定値（#557）
};

/*
{
  "責務": { "GenerationData": "1世代の学習例と holdout を保持する" },
  "フィールド": { "train": "学習例", "holdout": "学習例と同じ局面を含まない評価用の例" }
}
*/
struct GenerationData {
    std::vector<Sample> train{};
    std::vector<Sample> holdout{};
};

/*
{
  "責務": { "make_generation_data": "recipe から決定的に学習例と holdout を作る" },
  "処理": [
    "開始局面から無作為な合法手を指して局面を作り、盤面・手番・持ち駒が同じ局面は1回だけ使う",
    "教師の αβ 探索の評価値を kCentipawnScale で割り、±3 に収めて教師値にする",
    "先に holdout を作り、残りを学習例にする"
  ],
  "引数": { "recipe": "データの作り方" },
  "戻り値": { "data": "学習例と holdout" },
  "エラー": { "std::invalid_argument": "件数0・手数の範囲・深さ・世代番号・SFEN が不正、または必要な数の局面を作れない場合" }
}
*/
[[nodiscard]] GenerationData make_generation_data(const GenerationRecipe& recipe);

/*
{
  "責務": { "serialize_recipes": "データ recipe 全体を記録・照合用の版付きテキストにする" },
  "引数": { "recipes": "世代順の recipe" },
  "戻り値": { "text": "kadoka.dormant_library.recipe.v1 の本文" }
}
*/
[[nodiscard]] std::string serialize_recipes(const std::vector<GenerationRecipe>& recipes);

/*
{
  "責務": { "Variant": "固有手法の除去 ablation の種類を表す" },
  "フィールド": {
    "full": "所有・再生・蒸留をすべて使う",
    "no_isolation": "重みを所有しない",
    "no_distill": "蒸留の重みを 0 にする",
    "no_replay": "再生しない（蒸留は再生標本にだけ掛かるため同時に無効）",
    "pure": "3手法すべてを外した逐次学習（#473 pure_continual_learning の接続までの代わり）"
  }
}
*/
enum class Variant { full, no_isolation, no_distill, no_replay, pure };

/*
{
  "責務": { "variant_name": "ablation の種類を保存・表示用の名前にする" },
  "引数": { "variant": "種類" },
  "戻り値": { "name": "固定の名前" }
}
*/
[[nodiscard]] std::string_view variant_name(Variant variant) noexcept;

/*
{
  "責務": { "DormantModel": "対局中に固定して使うモデルと、その版・設定を保持する" },
  "フィールド": {
    "variant": "学習に使った ablation の種類",
    "config": "学習設定",
    "generations": "学習した世代数",
    "recipe_hash": "データ recipe の sha256",
    "weights": "kShogiFeatureCount 個の重みと末尾の切片",
    "owner": "各重みの所有世代（0 は未所有）"
  }
}
*/
struct DormantModel {
    Variant variant = Variant::full;
    DormantConfig config{};
    std::uint32_t generations = 0;
    std::string recipe_hash{};
    std::vector<double> weights{};
    std::vector<std::uint32_t> owner{};
};

/*
{
  "責務": { "serialize_model": "モデルを版付きテキストにする" },
  "処理": ["ヘッダ行と key=value の行を固定順で書く。実数は17桁で書く"],
  "引数": { "model": "保存するモデル" },
  "戻り値": { "text": "モデルの本文" }
}
*/
[[nodiscard]] std::string serialize_model(const DormantModel& model);

/*
{
  "責務": { "deserialize_model": "版と特徴 schema を確かめてモデルを読み戻す" },
  "引数": { "text": "serialize_model の本文" },
  "戻り値": { "model": "復元したモデル" },
  "エラー": { "std::invalid_argument": "版・schema の不一致、項目の欠落、値の形式や個数の不正" }
}
*/
[[nodiscard]] DormantModel deserialize_model(const std::string& text);

/*
{
  "責務": { "TrainingReport": "世代順の学習の結果と忘却量・計算量・メモリを保持する" },
  "フィールド": {
    "model": "学習後の固定モデル",
    "holdout_mse": "[i][j] は世代 i の学習後の、世代 j（j<=i）の holdout の平均二乗誤差",
    "forgetting": "世代 j の学習直後から最後までの holdout 誤差の増分（正なら忘却）",
    "update_steps": "勾配更新の回数（同予算の確認に使う）",
    "replay_bytes": "再生に使う標本の概算バイト数。再生しない種類は 0"
  }
}
*/
struct TrainingReport {
    DormantModel model{};
    std::vector<std::vector<double>> holdout_mse{};
    std::vector<double> forgetting{};
    std::uint64_t update_steps = 0;
    std::size_t replay_bytes = 0;
};

/*
{
  "責務": { "train_generations": "recipe の世代順に学習し、ablation の種類ごとに同じ更新回数で比べられる結果を返す" },
  "処理": [
    "各世代で未所有の重みの 1/4（切り上げない）を所有させる。no_isolation と pure は所有させない",
    "再生しない種類は、再生がある種類と更新回数が同じになるように新例を (1+replay_batch_size) 回繰り返す（最初の世代は除く）",
    "各世代の学習後に、それまでの全 holdout の誤差を測る"
  ],
  "引数": {
    "config": "学習設定。dimension は kShogiFeatureCount に置き換える",
    "recipes": "世代順の recipe（1件以上）",
    "variant": "ablation の種類"
  },
  "戻り値": { "report": "モデル・誤差・忘却量・更新回数・メモリ" },
  "エラー": { "std::invalid_argument": "設定や recipe が不正、または重みが発散した場合" }
}
*/
[[nodiscard]] TrainingReport train_generations(DormantConfig config, const std::vector<GenerationRecipe>& recipes,
                                               Variant variant);

/*
{
  "責務": { "DormantEngine": "固定したモデルを評価関数にして αβ 探索で指す Engine" },
  "処理": [
    "合法手の先頭を fallback として確保してから、深さ1から反復深化する",
    "深さ・ノード・時間の上限と中断要求で止め、完了した深さの最善手を返す"
  ],
  "フィールド": { "model_": "対局中は変更しないモデルの写し", "cancel_": "中断要求の旗" }
}
*/
class DormantEngine final : public shogi::Engine {
  public:
    /*
    {
      "責務": { "DormantEngine": "モデルを写して Engine を作る" },
      "引数": { "model": "重みの個数が kShogiFeatureCount+1 で有限なモデル" },
      "エラー": { "std::invalid_argument": "重みの個数や値が不正な場合" }
    }
    */
    explicit DormantEngine(DormantModel model);

    /*
    {
      "責務": { "name": "Engine の名前を返す" },
      "戻り値": { "name": "kDormantRegistryId" }
    }
    */
    [[nodiscard]] std::string name() const override;

    /*
    {
      "責務": { "search": "上限内の最善手を返す" },
      "処理": ["中断・上限・深さ1の未完了の場合は合法手の先頭を返し、停止理由を info に書く"],
      "引数": { "position": "探索する局面", "limits": "深さ・ノード・時間の上限。省略時は深さ2・ノード100000" },
      "戻り値": { "result": "着手・評価値・ノード数・深さ・停止理由" },
      "エラー": { "std::invalid_argument": "上限が0の場合" }
    }
    */
    [[nodiscard]] shogi::SearchResult search(const shogi::Position& position,
                                             const shogi::SearchLimits& limits) override;

    /*
    {
      "責務": { "request_cancel": "別スレッドから探索の中断を要求する" }
    }
    */
    void request_cancel() noexcept;

    /*
    {
      "責務": { "clear_cancel": "中断要求を取り下げる" }
    }
    */
    void clear_cancel() noexcept;

  private:
    DormantModel model_;
    std::atomic<bool> cancel_{false};
};

/*
{
  "責務": { "make_dormant_participant": "モデルを Registry へ登録できる競技個体にする（正式参加は別承認）" },
  "処理": ["モデル本文と予算から設定 hash を作り、experimental の個体 ID を生成する"],
  "引数": { "model": "固定モデル", "budget": "対局の予算" },
  "戻り値": { "participant": "競技個体" }
}
*/
[[nodiscard]] best::Participant make_dormant_participant(const DormantModel& model,
                                                         const pure_cma_es::MatchBudget& budget);

/*
{
  "責務": { "MeasureConfig": "先後交換の対局測定の設定を保持する" },
  "フィールド": {
    "seed": "開始局面の種", "pairs": "先後ペア数", "opening_plies": "開始局面の無作為手数",
    "budget": "双方に与える同一の予算"
  }
}
*/
struct MeasureConfig {
    std::uint64_t seed = 1;     // 既定値（#557）
    unsigned pairs = 4;         // 既定値（#557）
    unsigned opening_plies = 6; // 既定値（#557）
    pure_cma_es::MatchBudget budget{};
};

/*
{
  "責務": { "Measurement": "1相手に対する棋力と速度の測定結果を保持する" },
  "フィールド": {
    "stats": "subject 側の勝敗の集計", "moves": "subject の探索回数",
    "mean_ms・p95_ms": "subject の1手の時間", "nodes": "subject の探索ノード数の合計"
  }
}
*/
struct Measurement {
    pure_cma_es::PairedMatchStats stats{};
    std::uint64_t moves = 0;
    double mean_ms = 0.0;
    double p95_ms = 0.0;
    std::uint64_t nodes = 0;
};

/*
{
  "責務": { "measure_against": "subject を相手と先後を入れ替えて同じ予算で対戦させ、棋力と速度を測る" },
  "引数": {
    "subject": "測る Engine",
    "opponent": "相手（純粋版・未見相手。#473 の pure_continual_learning は Engine としてここへ渡す）",
    "config": "測定の設定"
  },
  "戻り値": { "measurement": "集計と時間・ノード数" },
  "エラー": { "std::invalid_argument": "予算かペア数が 0 の場合" }
}
*/
[[nodiscard]] Measurement measure_against(shogi::Engine& subject, shogi::Engine& opponent, const MeasureConfig& config);

/*
{
  "責務": { "default_recipes": "相手と戦型が変わる3世代の既定の recipe を返す" },
  "戻り値": { "recipes": "平手・駒得教師、平手・玉安全教師、角交換後の局面・駒得教師の3件" }
}
*/
[[nodiscard]] std::vector<GenerationRecipe> default_recipes();

} // namespace kadoka::dormant
