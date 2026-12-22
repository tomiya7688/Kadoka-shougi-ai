#pragma once

#include "kadoka/engine.hpp"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace kadoka::shogi::egoguitar {

/*
{
  "責務": { "EgoGuitarConfig": "エゴギターマシーンの探索規則と既定値を保持する。リーグ世代による自動調整の数値は apply_tuning（tuning.hpp）で差し替える（#312）" },
  "フィールド": {
    "seed": "Gumbel ノイズと rollout の乱数の種。同じ入力・seed なら同じ手を返す（#312 の再現性）",
    "budget": "node_limit が無いときの simulation 総数の上限（#312 の初期値 64。10〜256 の比較は後続）",
    "initial_candidates": "根で Gumbel 選抜に残す候補数の上限（#312 の初期値 16）",
    "rollout_cap": "1 回の rollout の打ち切り手数（#312 の初期値 64）",
    "score_scale_cp": "静的評価値（cp）を [-1,1] へ写す除数（#312 の初期値 1000）",
    "c_visit": "completed Q のスケール式 (c_visit + max_visits) * c_scale の c_visit（Gumbel 論文の既定値 50）",
    "c_scale": "completed Q のスケール式の c_scale（Gumbel 論文の既定値 1.0）"
  },
  "補足": ["既定値は固定。自動調整の対象は initial_candidates・rollout_cap・c_visit・c_scale の 4 つで、apply_tuning が反映する（#312）"]
}
*/
struct EgoGuitarConfig {
    std::uint64_t seed{1};
    std::uint64_t budget{64};
    std::size_t initial_candidates{16};
    std::uint32_t rollout_cap{64};
    std::int32_t score_scale_cp{1000};
    double c_visit{50.0};
    double c_scale{1.0};
};

/*
{
  "責務": { "GumbelArmStats": "根の 1 手について、Gumbel ノイズ・事前 logit・試行回数・報酬の合計・最終スコアを保持する" },
  "フィールド": {
    "move": "根の合法手",
    "prior_logit": "事前分布の logit。呼び出し側が渡さない場合は 0（一様）",
    "gumbel": "seed から決まる Gumbel ノイズ",
    "candidate": "Gumbel 選抜で候補に入ったかどうか。false の手は simulation を受けない",
    "visits": "この手に割り当てた完了済み simulation の回数",
    "reward_sum": "完了した simulation の根視点報酬 [-1,1] の合計",
    "score": "最終判定に使うスコア。gumbel + prior_logit + sigma(completed Q) で求める"
  }
}
*/
struct GumbelArmStats {
    Move move{};
    double prior_logit{0.0};
    double gumbel{0.0};
    bool candidate{false};
    std::uint64_t visits{0};
    double reward_sum{0.0};
    double score{0.0};
};

/*
{
  "責務": { "GumbelOutcome": "1 回の根探索の結果と、根の各手の内訳（検証と説明に使う）を保持する" },
  "フィールド": {
    "result": "Engine へ返す探索結果",
    "arms": "根の合法手ごとの内訳。合法手の列挙順と一致する",
    "phases": "Sequential Halving の実行した round 数",
    "stop": "停止理由（completed・budget_exhausted・single_candidate・time_limit・cancel・terminal・no_legal_moves のいずれか）"
  }
}
*/
struct GumbelOutcome {
    SearchResult result{};
    std::vector<GumbelArmStats> arms;
    unsigned phases{0};
    std::string stop;
};

/*
{
  "責務": { "run_gumbel_root": "根の合法手を Gumbel 選抜と Sequential Halving で絞り、残った手の中から最終の手を選ぶ探索本体" },
  "処理": [
    "根が終端、または合法手が無ければ指さずに理由を返す",
    "seed から各合法手の Gumbel ノイズを作り、logit + gumbel が大きい順に initial_candidates 個を候補にする",
    "候補が 1 個なら simulation せずにその手を返す",
    "残り予算を round ごとに残り候補へ均等配分し、各 simulation は履歴つき rollout の根視点報酬とする",
    "round の終わりに score の高い半分（切り上げ）を残す。残りが 1 個になるか予算が尽きるまで繰り返す",
    "各 simulation の前に中断旗と時間上限を確かめ、立っていれば停止して、その時点の最良の候補を返す",
    "score は gumbel + prior_logit + sigma(completed Q)。未試行の手の Q は試行済みの平均で補う。同点は先頭の手"
  ],
  "引数": {
    "position": "探索対象の局面",
    "history": "実対局の局面履歴。末尾は position と一致すること",
    "limits": "time_limit は時間上限、node_limit は simulation 総数の上限（無ければ config.budget）",
    "config": "固定の探索規則と既定値",
    "cancel": "中断旗",
    "prior_logits": "根の合法手の順に並ぶ事前 logit。空なら全て 0（一様）。空でなければ合法手数と同じ長さで有限値であること"
  },
  "戻り値": { "outcome": "探索結果、根手ごとの内訳、round 数、停止理由" },
  "副作用": { "なし": "局面・履歴は変更しない。乱数は呼び出しごとに seed から作り直す" },
  "エラー": {
    "std::invalid_argument": "履歴が空、末尾が局面と不一致、initial_candidates が 0、score_scale_cp が 1 未満、c_scale が正でない、prior_logits の長さ不一致や非有限値"
  },
  "補足": ["終局・千日手は Core の判定を使い、独自の判定を作らない"]
}
*/
[[nodiscard]] GumbelOutcome run_gumbel_root(const Position& position, std::span<const Position> history,
                                            const SearchLimits& limits, const EgoGuitarConfig& config,
                                            const std::atomic<bool>& cancel, std::span<const double> prior_logits = {});

/*
{
  "責務": { "EgoGuitarMachineEngine": "Gumbel 根選抜と Sequential Halving による少量探索の名前付き Engine（エゴギターマシーン、#312）" },
  "処理": [
    "探索本体 run_gumbel_root へ局面・上限・履歴・中断旗を渡す",
    "木は作らず、合法手は Core の列挙だけを使う"
  ],
  "フィールド": { "config_": "固定の探索規則", "cancel_": "中断要求の旗（別スレッドから立てられる）" },
  "補足": ["事前分布は未接続のため一様（#312 の NN prior は後続）。リーグ調整の数値は設定として受け取るだけで、この個体は学習しない"]
}
*/
class EgoGuitarMachineEngine final : public Engine {
  public:
    /*
    {
      "責務": { "EgoGuitarMachineEngine": "設定を受けて Engine を作る" },
      "引数": { "config": "固定の探索規則" },
      "エラー": { "std::invalid_argument": "config の値が不正（run_gumbel_root と同じ条件）" }
    }
    */
    explicit EgoGuitarMachineEngine(EgoGuitarConfig config = {});

    /*
    {
      "責務": { "name": "Registry ID と同じ個体名を返す" },
      "戻り値": { "name": "ego_guitar_machine" }
    }
    */
    [[nodiscard]] std::string name() const override;

    /*
    {
      "責務": { "search": "履歴なしの探索。局面だけを履歴とみなして探索本体へ渡す" },
      "引数": { "position": "探索対象の局面", "limits": "探索の上限" },
      "戻り値": { "result": "探索結果。info に停止理由を書く" }
    }
    */
    [[nodiscard]] SearchResult search(const Position& position, const SearchLimits& limits) override;

    using Engine::search;

    /*
    {
      "責務": { "history_aware": "履歴つき探索を実装しているため true を返す" },
      "戻り値": { "aware": "true" }
    }
    */
    [[nodiscard]] bool history_aware() const override;

    /*
    {
      "責務": { "search": "履歴つきの探索要求を処理する。rollout の千日手判定に実対局の履歴を渡す" },
      "引数": { "request": "局面・上限・履歴。履歴の末尾は局面と一致すること" },
      "戻り値": { "result": "探索結果" },
      "エラー": { "std::invalid_argument": "履歴が空、または末尾が局面と一致しない" }
    }
    */
    [[nodiscard]] SearchResult search(const SearchRequest& request) override;

    /*
    {
      "責務": { "request_cancel": "実行中または次の探索へ中断を要求する" },
      "副作用": { "cancel_": "true になる。clear_cancel を呼ぶまで探索は打ち切られる" }
    }
    */
    void request_cancel() noexcept;

    /*
    {
      "責務": { "clear_cancel": "中断要求を取り消す" },
      "副作用": { "cancel_": "false になる" }
    }
    */
    void clear_cancel() noexcept;

    /*
    {
      "責務": { "cancel_requested": "中断要求が立っているかを返す" },
      "戻り値": { "requested": "旗が立っていれば true" }
    }
    */
    [[nodiscard]] bool cancel_requested() const noexcept;

  private:
    EgoGuitarConfig config_;
    std::atomic<bool> cancel_{false};
};

} // namespace kadoka::shogi::egoguitar
