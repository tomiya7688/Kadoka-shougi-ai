#pragma once

/* {"責務": "与えられた 1 手の予算を soft / hard deadline に分け、信頼度で打ち切る時間管理と、評価関数型AIの Engine を提供する（Issue #206）",
    "依存": "[alpha_beta] [handcrafted_evaluator] [search_confidence] [best_manifest] [model_registry]",
    "補足": "残り時間と時間切れの裁定は Runtime（MatchClock）が担当し、ここは時計を持たない"} */

#include "kadoka/best/participant_registry.hpp"
#include "kadoka/engine.hpp"
#include "kadoka/handcrafted/handcrafted_evaluator.hpp"
#include "kadoka/model_registry/model_registry.hpp"
#include "kadoka/search_confidence/search_confidence.hpp"

#include <atomic>

namespace kadoka::search_time {

/* {"責務": "時間の使い方を選ぶ",
    "フィールド": "[FixedPerMove: hard まで読む] [ComplexityOnly: 複雑度で決めた soft で止める] [ConfidenceAware: soft 以後、信頼度が高ければ止め、低ければ hard まで読む]"} */
enum class TimeMode { FixedPerMove, ComplexityOnly, ConfidenceAware };

/* {"責務": "時間管理の設定を保持する",
    "フィールド": "[mode: 使い方] [safety_margin_ms: hard から引く余裕] [soft_fraction: hard に対する soft の割合] [confidence_threshold: 早く返す信頼度] [minimum_observations: 信頼度で止めるのに必要な完了深さの数]",
    "補足": "既定値は対局による調整前の仮の値（Issue #206）"} */
struct TimeConfig {
    TimeMode mode = TimeMode::ConfidenceAware;
    std::int64_t safety_margin_ms = 10;
    double soft_fraction = 0.35;
    double confidence_threshold = 0.65;
    std::size_t minimum_observations = 3;
};

/* {"責務": "1 手の予算を保持する", "フィールド": "[soft_ms: 条件が良ければ返せる時刻] [hard_ms: 超えてはいけない時刻]"} */
struct TimeBudget {
    std::int64_t soft_ms = 1;
    std::int64_t hard_ms = 1;
};

/* {"責務": "合法手数・王手・取る手の数から、探索せずに局面の複雑度を求める",
    "引数": "[position: 局面]", "戻り値": "0.5 から 1.5 の soft 予算の倍率"} */
[[nodiscard]] double position_complexity(const shogi::Position& position);

/* {"責務": "1 手の時間上限と複雑度から soft / hard を決める",
    "処理": "[1: 上限から safety margin を引いて hard にする] [2: hard × 割合 × 複雑度を soft にする（hard 以下）]",
    "引数": "[time_limit_ms: 上限] [complexity: 倍率] [config: 設定]", "戻り値": "どちらも 1 以上の予算"} */
[[nodiscard]] TimeBudget make_budget(std::int64_t time_limit_ms, double complexity, const TimeConfig& config);

/* {"責務": "評価関数型AIの探索・置換表・静止探索・時間管理の設定を保持する",
    "フィールド": "[time: 時間管理] [confidence: 信頼度の設定] [weights: 評価の重み] [tt_entries: 置換表の要素数] [quiescence_depth: 静止探索の最大手数] [default_depth: 制限が何も無い時の深さ] [time_check_interval: 時刻確認のノード間隔]",
    "補足": "数値の既定値は仮の値（Issue #206）"} */
struct EngineConfig {
    TimeConfig time{};
    search_confidence::SearchConfidenceConfig confidence{};
    handcrafted::Weights weights{};
    std::size_t tt_entries = 1U << 16U;
    int quiescence_depth = 4;
    unsigned default_depth = 4;
    std::int64_t time_check_interval = 1;
};

/* {"責務": "直前の探索の telemetry を保持する",
    "フィールド": "[result: 探索結果（最善手・次点・PV・根の候補・ノード数・深さ）] [confidence: 信頼度と成分] [budget: 予算（時間制限なしは空）] [complexity: 複雑度] [elapsed_ms: 経過] [nps: 毎秒ノード数] [changed_after_soft: soft 以後に最善手が変わった] [stop_reason: soft_confident / soft_complexity / hard_deadline / node_limit / depth_limit / mate_proven / external_stop / single_reply / no_legal_moves]"} */
struct SearchReport {
    alpha_beta::SearchResult result{};
    std::optional<search_confidence::SearchConfidenceResult> confidence{};
    std::optional<TimeBudget> budget{};
    double complexity = 1.0;
    std::int64_t elapsed_ms = 0;
    std::uint64_t nps = 0;
    bool changed_after_soft = false;
    std::string stop_reason{};
};

/* {"責務": "手作り評価・強化探索・信頼度つき時間管理を組み合わせた評価関数型AI",
    "フィールド": "[config_: 設定] [evaluator_: 手作り評価] [report_: 直前の telemetry] [stop_: 外部停止の要求]",
    "補足": "学習済みモデルは読み込まない"} */
class EvaluationFunctionEngine final : public shogi::Engine {
  public:
    /* {"責務": "設定から Engine を作る", "引数": "[config: 設定]", "戻り値": "Engine"} */
    explicit EvaluationFunctionEngine(EngineConfig config = {});
    /* {"責務": "表示名を返す", "引数": "なし", "戻り値": "名前"} */
    [[nodiscard]] std::string name() const override;
    /* {"責務": "履歴を使うことを示す", "引数": "なし", "戻り値": "常に true"} */
    [[nodiscard]] bool history_aware() const override {
        return true;
    }
    /* {"責務": "履歴なしで探索する（千日手は判定しない）", "引数": "[position: 局面] [limits: 制限]", "戻り値": "結果（合法手が無ければ投了）"} */
    [[nodiscard]] shogi::SearchResult search(const shogi::Position& position,
                                             const shogi::SearchLimits& limits) override;
    /* {"責務": "履歴つきで探索し、千日手と連続王手を読みに含める", "引数": "[request: 局面・制限・履歴]", "戻り値": "結果",
        "エラー": "履歴が空か末尾が局面と一致しなければ invalid_argument"} */
    [[nodiscard]] shogi::SearchResult search(const shogi::SearchRequest& request) override;
    /* {"責務": "実行中または次の探索の停止を要求する（別スレッドから呼べる。探索の終了時に解除する）", "引数": "なし", "戻り値": "なし"} */
    void request_stop() {
        stop_ = true;
    }
    /* {"責務": "直前の探索の telemetry を返す", "引数": "なし", "戻り値": "telemetry の参照"} */
    [[nodiscard]] const SearchReport& last_report() const {
        return report_;
    }

  private:
    /* {"責務": "探索と時間管理を実行して report_ を作る", "引数": "[position: 局面] [limits: 制限] [history: 履歴（空可）]", "戻り値": "共通の探索結果"} */
    shogi::SearchResult run(const shogi::Position& position, const shogi::SearchLimits& limits,
                            std::vector<shogi::Position> history);

    EngineConfig config_;
    handcrafted::HandcraftedEvaluator evaluator_;
    SearchReport report_{};
    std::atomic<bool> stop_{false};
};

/* {"責務": "設定の hash を持つ競技個体を作り、共通 Participant Registry へ登録する",
    "引数": "[registry: 登録先] [config: 設定]", "戻り値": "登録した個体", "エラー": "重複は invalid_argument"} */
best::Participant register_participant(best::ParticipantRegistry& registry, const EngineConfig& config);

/* {"責務": "手作り評価の重みを、同梱モデルとして Model Registry へ登録する",
    "引数": "[registry: 登録先] [weights: 重み]", "戻り値": "登録した manifest", "副作用": "registry のディレクトリへ書く"} */
model_registry::ModelManifest register_model(model_registry::LocalModelRegistry& registry,
                                             const handcrafted::Weights& weights);

} // namespace kadoka::search_time
