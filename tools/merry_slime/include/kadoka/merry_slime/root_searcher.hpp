#pragma once

// {
//   責務: [根の候補をまとめて返す探索器の境界 RootSearcher と、RootScorer の列をその境界に合わせるアダプタを提供する（Issue #16）],
//   依存: [kadoka_shogi_core（Position/SearchLimits）] [merry_slime_engine（RootScorer）] [stop_gate]
// }

#include "kadoka/merry_slime/merry_slime_engine.hpp"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace kadoka::merry_slime {

// {
//   責務: [RootSearchStatus: 根の探索が最後まで終わったかを区別する],
//   フィールド: [Complete: 反復が完了した] [Aborted: 中断旗・時間上限・ノード上限で止まった]
// }
enum class RootSearchStatus : std::uint8_t { Complete, Aborted };

// {
//   責務: [RootBound: 根の候補の値の境界種別を表す],
//   フィールド: [Exact: 厳密値] [Lower: 下界] [Upper: 上界] [Estimate: 推定値],
//   補足: [Lower・Upper の値は点推定として扱わない]
// }
enum class RootBound : std::uint8_t { Exact, Lower, Upper, Estimate };

// {
//   責務: [RootCandidate: 根の候補手1つの評価結果を保持する],
//   フィールド: [move: 根の合法手] [input: 根の手番視点の値・scale・weight・confidence] [bound: 境界種別]
//   [completed_depth: 完了した深さ] [nodes: この手の探索ノード数（分からなければnullopt）] [pv: 先頭が move の読み筋]
// }
struct RootCandidate {
    shogi::Move move;
    score_fusion::FusionInput input;
    RootBound bound = RootBound::Estimate;
    int completed_depth = 0;
    std::optional<std::uint64_t> nodes{};
    std::vector<shogi::Move> pv;
};

// {
//   責務: [RootSearchRequest: RootSearcher への入力をまとめる（参照先は呼び出しの間だけ有効であればよい）],
//   フィールド: [position: 根の局面] [limits: 時間・ノード・深さの上限] [history: 読み取り専用の履歴（空でもよい）]
//   [moves: 根の合法手（Coreの生成順、重複なし）] [cancel: 中断旗（nullptrなら中断旗なし）]
// }
struct RootSearchRequest {
    const shogi::Position& position;
    shogi::SearchLimits limits{};
    std::span<const shogi::Position> history{};
    std::span<const shogi::Move> moves{};
    const std::atomic<bool>* cancel = nullptr;
};

// {
//   責務: [RootSearchResult: RootSearcher の出力をまとめる],
//   フィールド: [status: 完了か中断か] [candidates: 根の候補。Aborted では最後に完了した反復の分だけ（無ければ空）]
//   [nodes: 探索ノード数（分からなければnullopt）] [provider_failures: 部品の例外を欠損として扱った回数]
// }
struct RootSearchResult {
    RootSearchStatus status = RootSearchStatus::Complete;
    std::vector<RootCandidate> candidates;
    std::optional<std::uint64_t> nodes{};
    std::size_t provider_failures = 0;
};

// {
//   責務: [RootSearcher: 根の候補をまとめて返す、交換可能な探索器のI/F（MultiPVの境界）],
//   処理: [1: 入力の合法手だけを重複なく候補にする] [2: 値の無い手は返さず欠損にする] [3: 中断した反復の値は混ぜない],
//   補足: [合法性と千日手の規則はCoreが正本で、根の規則値はEngine側が探索器より優先する。停止理由の記録はEngine側が持つ]
// }
class RootSearcher {
  public:
    // {
    //   責務: [~RootSearcher: 派生クラスを基底ポインタ経由で安全に破棄する],
    //   副作用: [なし]
    // }
    virtual ~RootSearcher() = default;

    // {
    //   責務: [name: 部品名と版を返す（設定hashに含める）],
    //   戻り値: [name: 部品名]
    // }
    [[nodiscard]] virtual std::string name() const = 0;

    // {
    //   責務: [search: 根の候補をまとめて評価する],
    //   引数: [request: 局面・上限・履歴・根の合法手・中断旗],
    //   戻り値: [result: 状態・候補・ノード数],
    //   副作用: [実装の内部状態（置換表など）を更新してよい。入力は変更しない]
    // }
    [[nodiscard]] virtual RootSearchResult search(const RootSearchRequest& request) = 0;
};

// {
//   責務: [ScorerRootSearcher: RootScorer の列を手ごとに順に呼ぶ、RootSearcher の最初の実装（アダプタ）],
//   フィールド: [scorers_: 評価部品の列] [depth_: 既定の探索深さ] [node_limit_: 候補ごとの既定ノード上限]
//   [clock_: 時間上限の判定に使う単調増加のミリ秒時計],
//   補足: [反復は1回だけのため、途中で中断すると候補は空になる。PriorProvider と千日手の規則値は扱わない]
// }
class ScorerRootSearcher final : public RootSearcher {
  public:
    // {
    //   責務: [ScorerRootSearcher: 部品と予算を受けて作る],
    //   引数: [scorers: 評価部品（1つ以上）] [depth: 探索深さ（1以上）] [node_limit_per_candidate: 候補ごとのノード上限（1以上）]
    //   [clock: 単調増加するミリ秒の時計],
    //   戻り値: [searcher: 作った探索器],
    //   エラー: [std::invalid_argument: scorersが空・部品がnull・予算が1未満の場合]
    // }
    ScorerRootSearcher(std::vector<std::shared_ptr<const RootScorer>> scorers, int depth,
                       std::int64_t node_limit_per_candidate,
                       shogi::ai_package::MillisecondClock clock = shogi::ai_package::steady_millisecond_clock());

    // {
    //   責務: [name: アダプタの版と内側の部品名を返す],
    //   戻り値: [name: "root_scorer_adapter_v1(部品名,...)"]
    // }
    [[nodiscard]] std::string name() const override;

    // {
    //   責務: [search: 入力順に各手を全部品で評価して候補にする],
    //   処理: [1: 深さとノード上限を設定と要求の小さい方にする] [2: 手ごとに中断旗と時間上限を確かめ、止まれば候補を空にしてAbortedを返す]
    //   [3: 部品の例外は欠損にして数える] [4: 値を返した部品が1つならその入力をそのまま使う]
    //   [5: 2つ以上なら加重平均し、値=平均・scale=1・weight=有効重みの合計・confidence=1 にする（後段の加重平均の結果は変わらない）]
    //   [6: 値の無い手は候補にしない],
    //   引数: [request: 入力。history は使わない],
    //   戻り値: [result: 境界はEstimate、完了深さは指定した深さ、PVは根の手だけ、ノード数はnullopt],
    //   副作用: [時計を読む],
    //   エラー: [std::invalid_argument: 部品の入力値が統合の範囲外の場合（2部品以上の統合時）]
    // }
    [[nodiscard]] RootSearchResult search(const RootSearchRequest& request) override;

  private:
    std::vector<std::shared_ptr<const RootScorer>> scorers_;
    int depth_;
    std::int64_t node_limit_;
    shogi::ai_package::MillisecondClock clock_;
};

// {
//   責務: [AlphaBetaRootSearcher: αβ探索 v2 の MultiPV で根の全候補を読み筋つきで返す RootSearcher],
//   フィールド: [evaluator_: 葉の評価関数（参照）] [options_: 深さ・ノード上限（全候補の合計）・手法の切り替え]
//   [scale_: cp相当へ正規化する除数] [weight_: 統合の重み],
//   補足: [履歴があれば探索木の内部も千日手・連続王手を裁定する。全候補の正確な値を求めるので根の枝刈りは効かない]
// }
class AlphaBetaRootSearcher final : public RootSearcher {
  public:
    // {
    //   責務: [AlphaBetaRootSearcher: 評価関数と探索の設定を受けて作る],
    //   引数: [evaluator: 評価関数（寿命は呼び出し側が保証）] [options: 探索の設定（multi_pv と cancel は search で上書きする）]
    //   [scale: 正の有限値] [weight: 0以上の有限値],
    //   戻り値: [searcher: 作った探索器],
    //   エラー: [std::invalid_argument: scale・weightが範囲外の場合]
    // }
    AlphaBetaRootSearcher(const alpha_beta::Evaluator& evaluator, alpha_beta::SearchOptions options,
                          double scale = 100.0, double weight = 1.0);

    // {
    //   責務: [name: 版と有効な手法を返す],
    //   戻り値: [name: "alpha_beta_root_v2(pvs=0or1,qs=手数)"]
    // }
    [[nodiscard]] std::string name() const override;

    // {
    //   責務: [search: 入力の合法手を1回の反復深化でまとめて評価する],
    //   処理: [1: 深さ・ノード・時間の上限を設定と要求の小さい方にする] [2: 履歴があれば履歴つきで探索する]
    //   [3: 最後に完了した反復の候補のうち、入力の合法手にあるものを返す] [4: 打ち切りなら Aborted にする],
    //   引数: [request: 入力（中断旗は探索中も確かめる）],
    //   戻り値: [result: 境界はExact、評価値の降順、PVは読み筋、ノード数は全体],
    //   副作用: [時計を読む],
    //   エラー: [std::invalid_argument: 上限が0以下、または履歴の末尾が局面と一致しない場合]
    // }
    [[nodiscard]] RootSearchResult search(const RootSearchRequest& request) override;

  private:
    const alpha_beta::Evaluator& evaluator_;
    alpha_beta::SearchOptions options_;
    double scale_;
    double weight_;
};

} // namespace kadoka::merry_slime
