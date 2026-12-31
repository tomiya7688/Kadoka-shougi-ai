#pragma once

// {
//   責務: [賢者メリースライムの最小Engine骨格。評価・事前確率の部品を交換可能なI/Fで受け、候補を統合し、randomizer=0の決定論経路を提供する],
//   依存: [kadoka_shogi_core（Engine/Position）] [kadoka_shogi_alpha_beta（Evaluator）] [kadoka_shogi_score_fusion] [kadoka_shogi_move_selector]
// }

#include "kadoka/ai_package/inference_stop_policy.hpp"
#include "kadoka/alpha_beta/alpha_beta_search.hpp"
#include "kadoka/dataset/dataset_registry.hpp"
#include "kadoka/engine.hpp"
#include "kadoka/merry_slime/confidence_estimator.hpp"
#include "kadoka/score_fusion/score_fusion.hpp"

#include <atomic>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace kadoka::merry_slime {

// {
//   責務: [DeterminismLevel: 決定論のレベルを区別する],
//   フィールド: [Logical: 同一build・同一thread数・同一設定で同一結果。時間上限は有効] [Strict: 時間・外部要因に依存しない検証用。時間上限を無視する]
// }
enum class DeterminismLevel : std::uint8_t { Logical, Strict };

// {
//   責務: [MerrySlimeConfig: Engineの探索予算・randomizer・決定論の設定を保持する],
//   フィールド: [depth: 候補ごとの探索深さ（1以上）] [node_limit_per_candidate: 候補ごとのノード上限（1以上）]
//   [randomizer: 同等候補内で散らす確率（0以上1以下。0は完全決定論）] [near_best_threshold: 同等とみなす統合スコア差（0以上の有限値）]
//   [seed: randomizerの乱数seed（対局/Participant設定から注入）] [determinism: 決定論レベル] [calibration_version: 統合方式の版（設定hashに含める）]
//   [policy_version: ML policyの版（none は未接続）] [value_version: ML/NNUE valueの版（none は未接続）]
//   [opening_version: 定跡データの版（none は未接続）] [search_params_version: 探索パラメータの版]
//   [confidence: 決定の確信度の閾値（版は ConfidenceEstimator が持つ）]
//   各版は独立に設定hashへ入り、重み更新と探索パラメータ変更を同じ版として混ぜない
// }
struct MerrySlimeConfig {
    int depth = 2;
    std::int64_t node_limit_per_candidate = 20000;
    double randomizer = 0.0;
    double near_best_threshold = 0.3;
    std::uint64_t seed = 1;
    DeterminismLevel determinism = DeterminismLevel::Logical;
    std::string calibration_version = "v1";
    std::string policy_version = "none";
    std::string value_version = "none";
    std::string opening_version = "none";
    std::string search_params_version = "v1";
    ConfidenceConfig confidence{};
};

// {
//   責務: [to_stop_policy_config: SearchLimitsの時間上限をInferenceStopPolicyの時間停止設定へ写す],
//   処理: [1: 時間上限が無ければ nullopt を返す（外部cancelだけで止まる inf 相当）] [2: 負の上限は0として扱う] [3: 時間停止だけを有効にした設定を返す],
//   引数: [limits: 探索の上限],
//   戻り値: [config: 時間停止だけを有効にした設定。時間上限が無ければ nullopt],
//   副作用: [なし]
// }
[[nodiscard]] std::optional<shogi::ai_package::StopPolicyConfig>
to_stop_policy_config(const shogi::SearchLimits& limits);

// {
//   責務: [RootScorer: 根の候補手1つを評価して統合入力（値・scale・weight・confidence）にする交換可能な部品のI/F],
//   処理: [1: 局面と候補手を受ける] [2: 値が無ければ value を空にした入力を返す],
//   補足: [HandcraftedEvaluator・ValueEvaluator（ML/NNUE）・SearchCore の差替え口。ML/NNUE実体は未実装（#16 後続段階）]
// }
class RootScorer {
  public:
    // {
    //   責務: [~RootScorer: 派生クラスを基底ポインタ経由で安全に破棄する],
    //   副作用: [なし]
    // }
    virtual ~RootScorer() = default;

    // {
    //   責務: [name: 部品名と版を返す（設定hashに含める）],
    //   戻り値: [name: 部品名]
    // }
    [[nodiscard]] virtual std::string name() const = 0;

    // {
    //   責務: [score: 候補手を評価して統合入力にする],
    //   引数: [position: 根の局面] [move: 評価する合法手] [depth: 探索深さ] [node_limit: ノード上限],
    //   戻り値: [input: 統合入力。scaleでcp相当へ正規化される。評価できなければ value が空],
    //   副作用: [なし]
    // }
    [[nodiscard]] virtual score_fusion::FusionInput score(const shogi::Position& position, const shogi::Move& move,
                                                          int depth, std::int64_t node_limit) const = 0;
};

// {
//   責務: [PriorProvider: 定跡・ML policy由来の候補prior（root候補制御）を返すI/F],
//   処理: [1: 局面を受ける] [2: 候補手ごとのprior入力を返す],
//   補足: [OpeningProvider・PolicyProvider の差替え口。実体は未実装（#16 後続段階）。priorが無い手は統合に加わらない]
// }
class PriorProvider {
  public:
    // {
    //   責務: [~PriorProvider: 派生クラスを基底ポインタ経由で安全に破棄する],
    //   副作用: [なし]
    // }
    virtual ~PriorProvider() = default;

    // {
    //   責務: [name: 部品名と版を返す（設定hashに含める）],
    //   戻り値: [name: 部品名]
    // }
    [[nodiscard]] virtual std::string name() const = 0;

    // {
    //   責務: [prior: 候補手のprior入力を返す],
    //   引数: [position: 根の局面] [move: 候補手],
    //   戻り値: [input: prior入力。この手に事前情報が無ければ value が空],
    //   副作用: [なし]
    // }
    [[nodiscard]] virtual score_fusion::FusionInput prior(const shogi::Position& position,
                                                          const shogi::Move& move) const = 0;
};

// {
//   責務: [AlphaBetaScorer: 既存のEvaluatorとAlphaBetaSearchで候補を評価するRootScorer（HandcraftedEvaluator相当）],
//   フィールド: [evaluator_: 葉の評価関数（参照）] [scale_: cp相当へ正規化する除数] [weight_: 統合の重み]
// }
class AlphaBetaScorer final : public RootScorer {
  public:
    // {
    //   責務: [AlphaBetaScorer: 評価関数・scale・重みを指定して作る],
    //   引数: [evaluator: 評価関数（寿命は呼び出し側が保証）] [scale: 正の有限値] [weight: 0以上の有限値],
    //   戻り値: [scorer: 作った部品],
    //   エラー: [std::invalid_argument: scale・weightが範囲外の場合]
    // }
    AlphaBetaScorer(const alpha_beta::Evaluator& evaluator, double scale, double weight);

    // {
    //   責務: [name: 部品名を返す],
    //   戻り値: [name: "alpha_beta_scorer"]
    // }
    [[nodiscard]] std::string name() const override;

    // {
    //   責務: [score: 着手後の局面を探索し、根視点の値を統合入力にする],
    //   処理: [1: 相手に合法手が無ければ詰みとする] [2: 子局面を指定深さで探索する] [3: 深さに届かなければ value を空にする],
    //   引数: [position: 根の局面] [move: 候補手] [depth: 子局面の探索深さの上限] [node_limit: ノード上限],
    //   戻り値: [input: 根視点の値とscale・weightを持つ入力],
    //   副作用: [なし]
    // }
    [[nodiscard]] score_fusion::FusionInput score(const shogi::Position& position, const shogi::Move& move, int depth,
                                                  std::int64_t node_limit) const override;

  private:
    const alpha_beta::Evaluator& evaluator_;
    double scale_;
    double weight_;
};

// {
//   責務: [MerrySlimeTelemetry: 直近の探索の記録（停止理由・設定hash・randomizer発動の有無）を保持する],
//   フィールド: [stop_reason: 停止理由（complete・time_limit・cancel・no_legal_moves）] [config_hash: 設定と部品名から作るSHA-256（64桁）]
//   [candidates: 評価した候補数] [randomized: randomizerが最高点以外を選んだか] [selected_probability_pool: 同等候補集合の大きさ]
// }
struct MerrySlimeTelemetry {
    std::string stop_reason;
    std::string config_hash;
    std::size_t candidates = 0;
    bool randomized = false;
    std::size_t selected_probability_pool = 0;
};

// {
//   責務: [MerrySlimeEngine: 部品を統合して根候補を選ぶEngine。randomizerは最終選択層だけに置く],
//   処理: [1: 合法手を列挙する] [2: 各候補をScorerとPriorで評価し統合する] [3: randomizer=0なら最高点（同点は先頭）、>0なら同等集合内だけで確率選択],
//   フィールド: [config_] [scorers_] [priors_] [fusion_] [cancel_] [telemetry_]
// }
class MerrySlimeEngine final : public shogi::Engine {
  public:
    // {
    //   責務: [MerrySlimeEngine: 設定と部品を受けて作る],
    //   引数: [config: 設定] [scorers: 評価部品（1つ以上）] [priors: prior部品（空でもよい）],
    //   戻り値: [engine: 作ったEngine],
    //   エラー: [std::invalid_argument: 設定が範囲外・scorersが空・部品がnullの場合]
    // }
    MerrySlimeEngine(MerrySlimeConfig config, std::vector<std::shared_ptr<const RootScorer>> scorers,
                     std::vector<std::shared_ptr<const PriorProvider>> priors = {});

    // {
    //   責務: [name: Engine名を返す],
    //   戻り値: [name: "merry_slime"]
    // }
    [[nodiscard]] std::string name() const override;

    // {
    //   責務: [search: SearchLimitsを受けて根候補から1手を選ぶ],
    //   処理: [1: 合法手が無ければ Resign を返す] [2: depth_limit・node_limit を設定の予算に上書きする（小さい方）]
    //   [3: 候補ごとに中断旗と時間上限を確かめる（Strict では時間上限を無視する）] [4: 統合し selector で選ぶ] [5: 打ち切りで1つも評価できなければ合法手の決定的先頭],
    //   引数: [position: 探索対象] [limits: 時間・ノード・深さの上限],
    //   戻り値: [result: 選んだ手と統合スコア（cp相当×100の整数）],
    //   副作用: [telemetry を更新する。randomizer>0 のときだけ乱数を使い、乱数は呼び出しごとに seed から作り直す]
    // }
    [[nodiscard]] shogi::SearchResult search(const shogi::Position& position,
                                             const shogi::SearchLimits& limits) override;

    // {
    //   責務: [request_cancel: 外部から探索の中断を要求する（infでも必ず受け付ける経路）],
    //   副作用: [中断旗を立てる]
    // }
    void request_cancel() noexcept;

    // {
    //   責務: [clear_cancel: 中断旗を下ろす],
    //   副作用: [中断旗を下ろす]
    // }
    void clear_cancel() noexcept;

    // {
    //   責務: [config_hash: 設定と部品名・版から決まるSHA-256（小文字64桁）を返す],
    //   戻り値: [hash: 同じ設定・部品なら同じ文字列]
    // }
    [[nodiscard]] std::string config_hash() const;

    // {
    //   責務: [telemetry: 直近のsearchの記録を返す],
    //   戻り値: [telemetry: 記録の写し]
    // }
    [[nodiscard]] MerrySlimeTelemetry telemetry() const;

  private:
    MerrySlimeConfig config_;
    ConfidenceEstimator confidence_;
    std::vector<std::shared_ptr<const RootScorer>> scorers_;
    std::vector<std::shared_ptr<const PriorProvider>> priors_;
    score_fusion::WeightedFusion fusion_;
    std::atomic<bool> cancel_{false};
    MerrySlimeTelemetry telemetry_;
};

// {
//   責務: [make_dataset_provenance: 探索由来データの出自（生成元・設定hash）をDatasetMetadataの項目へ写す],
//   処理: [1: 生成元のモデル名に merry_slime を入れる] [2: 生成元の版と search_config_hash に engine の config_hash を入れる] [3: 対戦相手の項目を引数から入れる],
//   引数: [engine: 生成元のEngine] [dataset_id: データの識別子] [opponent_model_id: 対戦相手（無ければ空）] [opponent_model_version: 対戦相手の版],
//   戻り値: [metadata: 出自の項目だけ埋めた写し。role・created_at・licenseは呼び出し側が決める],
//   副作用: [なし]
// }
[[nodiscard]] dataset::DatasetMetadata make_dataset_provenance(const MerrySlimeEngine& engine,
                                                               const std::string& dataset_id,
                                                               const std::string& opponent_model_id,
                                                               const std::string& opponent_model_version);

} // namespace kadoka::merry_slime
