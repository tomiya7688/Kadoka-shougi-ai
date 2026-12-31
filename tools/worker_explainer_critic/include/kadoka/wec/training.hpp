#pragma once

/* {
  "責務": "敵対的な学習ループ、反証の評価、受理ヘッドの蒸留、#323向けの集計を提供する（Issue #332）",
  "依存": "worker_explainer_critic.hpp と標準ライブラリのみ。重みの更新と棋力の測定は接続口（学習基盤・対局評価）"
} */

#include "kadoka/wec/worker_explainer_critic.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace kadoka::wec {

/* {
  "責務": "KnownRefutation: 判定の正解が分かっている審理の入力（Critic の学習と評価に使う）",
  "フィールド": { "proposal": "提案", "explanation": "説明", "checks": "検証結果", "flawed": "反証されるべきなら true" }
} */
struct KnownRefutation {
    Proposal proposal;
    Explanation explanation;
    std::vector<ClaimCheck> checks;
    bool flawed = true;
};

/* {
  "責務": "CriticScore: 既知の反証に対する Critic の混同行列",
  "フィールド": { "true_positive": "欠陥を指摘できた数", "false_positive": "欠陥が無いのに指摘した数", "false_negative": "見逃した数", "true_negative": "正しく通した数" }
} */
struct CriticScore {
    std::size_t true_positive = 0;
    std::size_t false_positive = 0;
    std::size_t false_negative = 0;
    std::size_t true_negative = 0;

    /* {
      "責務": "precision: 指摘のうち正しい割合",
      "引数": {},
      "戻り値": "割合。指摘が無ければ 0",
      "副作用": "なし",
      "エラー": "なし"
    } */
    [[nodiscard]] double precision() const;

    /* {
      "責務": "recall: 欠陥のうち指摘できた割合",
      "引数": {},
      "戻り値": "割合。欠陥が無ければ 0",
      "副作用": "なし",
      "エラー": "なし"
    } */
    [[nodiscard]] double recall() const;
};

/* {
  "責務": "evaluate_critic: 既知の反証で Critic を採点する（説明と手の欠陥はどちらも指摘と数える）",
  "引数": { "critic": "対象", "cases": "既知の反証" },
  "戻り値": "混同行列",
  "副作用": "Critic に依存する",
  "エラー": "Critic が送出する例外"
} */
CriticScore evaluate_critic(CriticPolicy& critic, const std::vector<KnownRefutation>& cases);

/* {
  "責務": "TrainingPhase: 1回に1役割だけを更新する学習段階（他の役割は凍結し、共適応を抑える）",
  "値": "CriticKnownRefutations / ExplainerVersusCritic / WorkerRejectionAware"
} */
enum class TrainingPhase { CriticKnownRefutations, ExplainerVersusCritic, WorkerRejectionAware };

/* {
  "責務": "Participants: 現在の3役割と checkpoint 識別子",
  "フィールド": { "worker": "Worker", "explainer": "Explainer", "critic": "Critic", "checkpoint_ids": "識別子" }
} */
struct Participants {
    std::shared_ptr<WorkerPolicy> worker;
    std::shared_ptr<ExplainerPolicy> explainer;
    std::shared_ptr<CriticPolicy> critic;
    std::vector<std::string> checkpoint_ids;
};

/* {
  "責務": "DebateTrainer: 重みを持つ学習基盤への接続口（実体は学習基盤の Issue に依存し未接続）",
  "処理": "現在の役割を渡し、集めた失敗データで1役割を更新し、Critic を凍結複製する"
} */
class DebateTrainer {
  public:
    /* {
      "責務": "~DebateTrainer: 派生クラスを安全に破棄する",
      "副作用": "なし"
    } */
    virtual ~DebateTrainer() = default;

    /* {
      "責務": "current: 現在の3役割を返す",
      "引数": {},
      "戻り値": "役割",
      "副作用": "なし"
    } */
    [[nodiscard]] virtual Participants current() = 0;

    /* {
      "責務": "train: 指定段階の役割だけを更新する",
      "引数": { "phase": "段階", "records": "討論の失敗データ", "cases": "既知の反証" },
      "戻り値": "なし",
      "副作用": "重みを更新する"
    } */
    virtual void train(TrainingPhase phase, const std::vector<RoundRecord>& records,
                       const std::vector<KnownRefutation>& cases) = 0;

    /* {
      "責務": "freeze_critic: 現在の Critic の以後変化しない複製を返す",
      "引数": {},
      "戻り値": "凍結した Critic",
      "副作用": "なし"
    } */
    [[nodiscard]] virtual std::shared_ptr<CriticPolicy> freeze_critic() = 0;
};

/* {
  "責務": "StrengthEvaluator: 棋力の差を測る接続口（対局評価基盤に依存し未接続）"
} */
class StrengthEvaluator {
  public:
    /* {
      "責務": "~StrengthEvaluator: 派生クラスを安全に破棄する",
      "副作用": "なし"
    } */
    virtual ~StrengthEvaluator() = default;

    /* {
      "責務": "strength_delta: 直近の昇格版に対する候補の棋力差を返す",
      "引数": { "candidate": "候補" },
      "戻り値": "差（正なら向上）。測れなければ nullopt",
      "副作用": "実体に依存する"
    } */
    [[nodiscard]] virtual std::optional<double> strength_delta(const Participants& candidate) = 0;
};

/* {
  "責務": "TrainingPosition: 学習または評価に使う局面",
  "フィールド": { "position_key": "局面", "legal_moves": "合法手" }
} */
struct TrainingPosition {
    std::string position_key;
    std::vector<std::string> legal_moves;
};

/* {
  "責務": "TrainingData: 学習用と、学習に使わない評価用の入力",
  "フィールド": { "positions": "学習局面", "known": "学習用の既知の反証", "eval_positions": "評価局面", "eval_known": "評価用の既知の反証" }
} */
struct TrainingData {
    std::vector<TrainingPosition> positions;
    std::vector<KnownRefutation> known;
    std::vector<TrainingPosition> eval_positions;
    std::vector<KnownRefutation> eval_known;
};

/* {
  "責務": "GenerationReport: 1世代の結果",
  "フィールド": {
    "generation": "世代番号", "records": "集めた回数", "historical_debates": "過去世代の Critic と行った討論数",
    "held_out_critic": "昇格評価に使った識別子（無ければ空）", "held_out_move_reject_rate": "held-out の下で提案の手が反証された割合",
    "critic_score": "評価用の反証に対する現 Critic の成績", "promoted": "昇格したか"
  }
} */
struct GenerationReport {
    std::uint64_t generation = 0;
    std::size_t records = 0;
    std::size_t historical_debates = 0;
    std::string held_out_critic;
    double held_out_move_reject_rate = 0.0;
    CriticScore critic_score;
    bool promoted = false;
};

/* {
  "責務": "AdversarialTrainingLoop: 反証学習・説明対反証・Worker学習・凍結・held-out 昇格判定を1世代ずつ進める",
  "処理": "討論の相手は現 Critic と過去世代（held-out 以外）を交互に使う。昇格の評価は世代間で比べられるよう同じ held-out を使い、棋力差が正で、held-out の手の反証率と評価用の再現率が直近の昇格版より悪化しない場合だけ",
  "フィールド": { "pool_": "Critic の snapshot", "trainer_": "学習の接続口", "strength_": "棋力評価（nullptr なら昇格しない）", "verifier_": "検証道具", "config_": "討論の上限", "memory_": "学習中の反例記憶", "generation_": "完了した世代数", "best_move_reject_rate_": "昇格版の反証率", "best_recall_": "昇格版の再現率" }
} */
class AdversarialTrainingLoop {
  public:
    /* {
      "責務": "AdversarialTrainingLoop: ループを作る（参照先は呼び出し側が生存させる）",
      "引数": { "config": "討論の上限", "pool": "Critic 一覧（held-out は呼び出し側が登録する）", "trainer": "学習の接続口", "verifier": "検証道具", "strength": "棋力評価（nullptr 可）" },
      "戻り値": "ループ",
      "エラー": "std::invalid_argument: verifier が空の場合"
    } */
    AdversarialTrainingLoop(DebateConfig config, CriticPool& pool, DebateTrainer& trainer,
                            std::shared_ptr<ClaimVerifier> verifier, StrengthEvaluator* strength);

    /* {
      "責務": "run_generation: 1世代を実行する",
      "引数": { "data": "学習と評価の入力" },
      "戻り値": "世代の結果",
      "副作用": "学習の接続口を呼び、凍結 Critic を pool へ critic-gen-N として追加し、反例記憶を更新する",
      "エラー": "std::invalid_argument: 評価局面が学習局面と重なる、または役割が空の場合"
    } */
    GenerationReport run_generation(const TrainingData& data);

    /* {
      "責務": "memory: 学習中にたまった反例記憶を返す",
      "引数": {},
      "戻り値": "反例記憶",
      "副作用": "なし",
      "エラー": "なし"
    } */
    [[nodiscard]] const CounterexampleMemory& memory() const;

  private:
    DebateConfig config_;
    CriticPool& pool_;
    DebateTrainer& trainer_;
    std::shared_ptr<ClaimVerifier> verifier_;
    StrengthEvaluator* strength_;
    CounterexampleMemory memory_;
    std::uint64_t generation_ = 0;
    std::optional<double> best_move_reject_rate_;
    double best_recall_ = 0.0;
};

/* {
  "責務": "kAcceptanceFeatureCount: 受理ヘッドの特徴量の数",
  "値": 5
} */
inline constexpr std::size_t kAcceptanceFeatureCount = 5;

/* {
  "責務": "AcceptanceHead: full debate の採否を、検証と審理を呼ばずに近似する安価なロジスティック回帰（蒸留先）",
  "フィールド": { "weights_": "重み" }
} */
class AcceptanceHead {
  public:
    /* {
      "責務": "features: 提案と説明だけから特徴量を作る",
      "引数": { "proposal": "提案", "explanation": "説明" },
      "戻り値": "バイアス、tanh(評価値)、信頼度、必須claimの割合、申告された不明点の割合",
      "副作用": "なし",
      "エラー": "なし"
    } */
    [[nodiscard]] static std::array<double, kAcceptanceFeatureCount> features(const Proposal& proposal,
                                                                              const Explanation& explanation);

    /* {
      "責務": "fit: 討論の記録を教師（Accept かつ説明可能なら 1）として勾配降下で学習する",
      "引数": { "records": "教師の記録", "epochs": "周回数", "learning_rate": "学習率" },
      "戻り値": "なし",
      "副作用": "重みを更新する（記録の順に決定的）",
      "エラー": "std::invalid_argument: 記録が空、または学習率が正でない場合"
    } */
    void fit(const std::vector<RoundRecord>& records, std::size_t epochs, double learning_rate);

    /* {
      "責務": "predict: 受理される確率を返す",
      "引数": { "proposal": "提案", "explanation": "説明" },
      "戻り値": "0以上1以下",
      "副作用": "なし",
      "エラー": "なし"
    } */
    [[nodiscard]] double predict(const Proposal& proposal, const Explanation& explanation) const;

    /* {
      "責務": "agreement: full debate の採否との一致率（distilled-vs-full の差は 1 からの残り）",
      "引数": { "records": "比較する記録" },
      "戻り値": "一致率。記録が無ければ 0",
      "副作用": "なし",
      "エラー": "なし"
    } */
    [[nodiscard]] double agreement(const std::vector<RoundRecord>& records) const;

  private:
    std::array<double, kAcceptanceFeatureCount> weights_{};
};

/* {
  "責務": "DebateMetrics: 複数の討論記録の集計（#323 の漏斗と率）",
  "フィールド": { "decisions": "討論数", "proposals": "提案数", "first_pass_accepted": "初回通過数", "worker_rejects": "Worker差し戻し", "explanation_rejects": "説明差し戻し", "move_rejects": "手差し戻し", "critic_refutations": "反証数", "corrections": "訂正後の採用", "rounds": "審理回数", "compute_units": "計算単位", "deadline_rejects": "期限切れ", "checkpoint_ids": "現れた識別子" }
} */
struct DebateMetrics {
    std::size_t decisions = 0;
    std::size_t proposals = 0;
    std::size_t first_pass_accepted = 0;
    std::size_t worker_rejects = 0;
    std::size_t explanation_rejects = 0;
    std::size_t move_rejects = 0;
    std::size_t critic_refutations = 0;
    std::size_t corrections = 0;
    std::size_t rounds = 0;
    std::uint64_t compute_units = 0;
    std::size_t deadline_rejects = 0;
    std::set<std::string> checkpoint_ids;
};

/* {
  "責務": "aggregate_traces: 討論記録を合算する",
  "引数": { "traces": "記録" },
  "戻り値": "集計",
  "副作用": "なし",
  "エラー": "なし"
} */
DebateMetrics aggregate_traces(const std::vector<DebateTrace>& traces);

/* {
  "責務": "metrics_to_json: 集計を #323 向けの JSON にする（checkpoint 識別子は含めず個数だけを出す。識別子は trace_to_json が持つ）",
  "引数": { "metrics": "集計" },
  "戻り値": "件数と first_pass_rate・correction_rate・compute_per_decision を持つ JSON",
  "副作用": "なし",
  "エラー": "なし"
} */
std::string metrics_to_json(const DebateMetrics& metrics);

} // namespace kadoka::wec
