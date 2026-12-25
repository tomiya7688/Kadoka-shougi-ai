#pragma once

// {
//   責務: [賢者メリースライムの最小Engine骨格。評価・事前確率の部品を交換可能なI/Fで受け、候補を統合し、randomizer=0の決定論経路を提供する],
//   依存: [kadoka_shogi_core（Engine/Position）] [kadoka_shogi_alpha_beta（Evaluator）] [kadoka_shogi_score_fusion] [kadoka_shogi_move_selector] [kadoka_shogi_opening_provider]
// }

#include "kadoka/ai_package/inference_stop_policy.hpp"
#include "kadoka/alpha_beta/alpha_beta_search.hpp"
#include "kadoka/confidence/confidence_scorer.hpp"
#include "kadoka/engine.hpp"
#include "kadoka/move_selector/move_selector.hpp"
#include "kadoka/opening/opening_provider.hpp"
#include "kadoka/score_fusion/score_fusion.hpp"

#include <atomic>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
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
//   [inference_limit: 候補の評価試行数の上限（1以上。無効はnullopt）] [confidence_stop: 確信度停止の設定（無効はnullopt）。確信度は既定scorerの版で計算し、設定hashに含める]
//   [補足: 定跡の接続先（set_opening_book）は設定ではなく部品として別に与える]
// }
struct MerrySlimeConfig {
    int depth = 2;
    std::int64_t node_limit_per_candidate = 20000;
    double randomizer = 0.0;
    double near_best_threshold = 0.3;
    std::uint64_t seed = 1;
    DeterminismLevel determinism = DeterminismLevel::Logical;
    std::string calibration_version = "v1";
    std::optional<std::uint64_t> inference_limit{};
    std::optional<shogi::ai_package::ConfidenceStopConfig> confidence_stop{};
};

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

/*
{
  "責務": { "MerrySlimeTelemetry": "直近の探索の記録（停止理由・設定hash・randomizer発動の有無・千日手の規則裁定の件数）を保持する" },
  "フィールド": {
    "stop_reason": "停止理由（complete・time_limit・inference_limit・confidence・cancel・no_legal_moves）",
    "config_hash": "設定と部品名から作る16進hash",
    "candidates": "統合できた候補数",
    "randomized": "randomizerが最高点以外を選んだか",
    "selected_probability_pool": "同等候補集合の大きさ",
    "rule_decided": "履歴上の千日手の規則で値が固定された候補数（部品を呼ばない）",
    "provider_failures": "部品（RootScorer・PriorProvider・定跡）が例外を投げ、欠損として扱った回数（#16・#74）",
    "opening_used": "定跡の手を採用して探索を省いたか（#74）"
  },
  "補足": [
    "rule_decided は履歴つき探索（search(const SearchRequest&)）でだけ増える",
    "履歴なしの search(position, limits) では常に 0"
  ]
}
*/
struct MerrySlimeTelemetry {
    std::string stop_reason;
    std::string config_hash;
    std::size_t candidates = 0;
    bool randomized = false;
    std::size_t selected_probability_pool = 0;
    std::size_t rule_decided = 0;
    // 部品の例外で欠損扱いになった回数（Issue #16）。
    std::size_t provider_failures = 0;
    // 定跡の手を採用して探索を省いたか（Issue #74）。
    bool opening_used = false;
};

/*
{
  "責務": { "MerrySlimeEngine": "部品を統合して根候補を選ぶEngine。randomizer は最終選択層だけに置き、千日手の規則値は統合より優先する" },
  "処理": [
    "合法手を列挙する",
    "各候補を履歴上の千日手の規則で裁定し、該当すれば固定値を使う",
    "それ以外の候補を Scorer と Prior で評価し統合する",
    "randomizer=0 なら最高点（同点は先頭）、>0 なら同等集合内だけで確率選択する"
  ],
  "フィールド": {
    "config_": "探索予算・randomizer・決定論の設定",
    "confidence_scorer_": "確信度の既定scorer（版を設定hashに含める）",
    "scorers_": "評価部品の列",
    "priors_": "prior部品の列",
    "fusion_": "統合方式（WeightedFusion）",
    "cancel_": "外部からの中断旗",
    "telemetry_": "直近の探索の記録"
  },
  "補足": [
    "履歴つき探索は根だけを規則で裁定する。探索木の内部（alpha-beta の子ノード）の千日手は後続段階で扱う"
  ]
}
*/
class MerrySlimeEngine final : public shogi::Engine {
  public:
    // {
    //   責務: [MerrySlimeEngine: 設定と部品を受けて作る],
    //   引数: [config: 設定] [scorers: 評価部品（1つ以上）] [priors: prior部品（空でもよい）],
    //   戻り値: [engine: 作ったEngine],
    //   エラー: [std::invalid_argument: 設定が範囲外（推論回数上限0・確信度の閾値や連続回数の範囲外を含む）・scorersが空・部品がnullの場合]
    // }
    MerrySlimeEngine(MerrySlimeConfig config, std::vector<std::shared_ptr<const RootScorer>> scorers,
                     std::vector<std::shared_ptr<const PriorProvider>> priors = {});

    // {
    //   責務: [name: Engine名を返す],
    //   戻り値: [name: "merry_slime"]
    // }
    [[nodiscard]] std::string name() const override;

    using shogi::Engine::search;

    /*
    {
      "責務": { "search": "履歴つき探索の要求を受け、根の千日手を規則で裁定しながら1手を選ぶ（#217 の接続）" },
      "処理": [
        "履歴が空なら std::invalid_argument を投げる",
        "履歴の末尾が探索対象の局面と一致しなければ std::invalid_argument を投げる",
        "一致すれば履歴を読み取り専用で search_impl へ渡す"
      ],
      "引数": { "request": "探索対象の局面・制限・履歴（読み取り専用）" },
      "戻り値": { "result": "選んだ手と統合スコア" },
      "副作用": "telemetry を更新する。履歴は書き換えない",
      "エラー": {
        "std::invalid_argument": "履歴が空、または履歴の末尾が探索対象の局面と一致しない"
      },
      "補足": ["千日手の裁定は既存の adjudicate_repetition で行い、判定規則を複製しない"]
    }
    */
    [[nodiscard]] shogi::SearchResult search(const shogi::SearchRequest& request) override;

    /*
    {
      "責務": { "history_aware": "履歴つき探索 search(const SearchRequest&) で履歴を使うかを返す" },
      "戻り値": { "aware": "履歴を使うため true" },
      "補足": ["根の千日手を規則で裁定する。探索木内部は対象外"]
    }
    */
    [[nodiscard]] bool history_aware() const override;

    /*
    {
      "責務": { "search": "SearchLimits を受けて根候補から1手を選ぶ（履歴なし。千日手の裁定は行わない）" },
      "処理": [
        "履歴なしで search_impl を呼ぶ",
        "search_impl は合法手が無ければ Resign、予算を設定と小さい方に上書きし、候補を停止方針付きで統合して選ぶ"
      ],
      "引数": {
        "position": "探索対象の局面",
        "limits": "時間・ノード・深さの上限"
      },
      "戻り値": { "result": "選んだ手と統合スコア（cp相当×100の整数）" },
      "副作用": "telemetry を更新する。randomizer>0 のときだけ乱数を使い、乱数は呼び出しごとに seed から作り直す",
      "補足": ["履歴を渡さないため、千日手の規則値は使われない（rule_decided は 0）"]
    }
    */
    [[nodiscard]] shogi::SearchResult search(const shogi::Position& position,
                                             const shogi::SearchLimits& limits) override;

    // {
    //   責務: [set_opening_book: 定跡の供給源を接続する（nullptrで切り離す）。定跡の手が合法かつ千日手の規則値を持たないときに、探索より先に採用する],
    //   処理: [1: 供給源を保持する] [2: 以後の探索で定跡を先に問い合わせる] [3: 定跡が無い・不正なら通常の探索へ戻す],
    //   引数: [book: 定跡の供給源（寿命は共有ポインタが保証する。nullptrなら接続なし）],
    //   戻り値: [],
    //   副作用: [供給源と選択器を差し替える。設定hashが変わる],
    //   補足: [局面の識別子は Position::to_sfen() の全文（手数を含む）。定跡データも同じ形式で登録する（Issue #74）。選択器は決定的な ArgmaxSelector（信頼度×重みが最大の手。同点は先頭）で、乱数を使わないため再現性を損なわない]
    // }
    void set_opening_book(std::shared_ptr<const opening::OpeningProvider> book);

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
    //   責務: [config_hash: 設定と部品名・版から決まる16進hashを返す],
    //   戻り値: [hash: 同じ設定・部品なら同じ文字列]
    // }
    [[nodiscard]] std::string config_hash() const;

    // {
    //   責務: [telemetry: 直近のsearchの記録を返す],
    //   戻り値: [telemetry: 記録の写し]
    // }
    [[nodiscard]] MerrySlimeTelemetry telemetry() const;

  private:
    /*
    {
      "責務": { "search_impl": "探索の本体。履歴が空なら千日手の裁定を行わず、あれば根の候補ごとに規則で裁定する" },
      "処理": [
        "合法手が無ければ Resign を返す",
        "定跡が接続されていれば、定跡の手が合法で千日手の規則値を持たない時だけ採用し、探索を省く（Issue #74）",
        "予算（深さ・ノード）を設定と要求の小さい方にする",
        "候補ごとに中断旗・停止方針を確かめる",
        "候補の着手後が千日手の4回目なら規則値（引き分けは0、連続王手の反則負け・勝ちは固定値）を使い、部品は呼ばない",
        "それ以外は部品で評価して統合し、選択層で選ぶ",
        "1つも評価できなければ合法手の決定的先頭を返す"
      ],
      "引数": {
        "position": "探索対象の局面",
        "limits": "時間・ノード・深さの上限",
        "history": "探索対象を末尾とする履歴（空でもよい）。読み取りのみ"
      },
      "戻り値": { "result": "選んだ手と統合スコア（cp相当×100の整数）" },
      "副作用": "telemetry を更新する。乱数は randomizer>0 のときだけ使う",
      "補足": ["規則値は統合より優先する（学習評価より常に優先）"]
    }
    */
    shogi::SearchResult search_impl(const shogi::Position& position, const shogi::SearchLimits& limits,
                                    std::span<const shogi::Position> history);

    MerrySlimeConfig config_;
    confidence::DefaultConfidenceScorer confidence_scorer_;
    std::vector<std::shared_ptr<const RootScorer>> scorers_;
    std::vector<std::shared_ptr<const PriorProvider>> priors_;
    score_fusion::WeightedFusion fusion_;
    // 定跡の供給源（未接続ならnullptr）。Issue #74。
    std::shared_ptr<const opening::OpeningProvider> opening_book_;
    // 定跡の候補を選ぶ決定的な選択器（Issue #74）。
    move_selector::ArgmaxSelector opening_selector_;
    std::atomic<bool> cancel_{false};
    MerrySlimeTelemetry telemetry_;
};

} // namespace kadoka::merry_slime
