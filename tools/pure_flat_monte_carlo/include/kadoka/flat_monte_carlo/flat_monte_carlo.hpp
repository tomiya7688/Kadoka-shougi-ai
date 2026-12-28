#pragma once

#include "kadoka/engine.hpp"
#include "kadoka/repetition.hpp"
#include "kadoka/terminal.hpp"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace kadoka::shogi::flat_monte_carlo {

/*
{
  "責務": { "FlatMonteCarloConfig": "Flat Monte Carlo 個体の予算・rollout 方策・評価換算の設定を保持する" },
  "フィールド": {
    "seed": "rollout の着手選択に使う乱数の種。同じ局面・予算・seed なら同じ手を返す（暫定 preset、#475）",
    "trials": "node_limit が無いときの rollout 総数の上限。根手へ round-robin で配る（暫定 preset、#475）",
    "rollout_cap": "1 回の rollout の打ち切り手数。上限に達したら固定の静的評価値を使う（暫定 preset、#475）",
    "score_scale_cp": "静的評価値（cp）を [-1,1] へ写すときの除数。範囲外は ±1 に丸める（暫定 preset、#475）"
  },
  "補足": ["既定値は Issue #475 の実装仕様 v1（rollout_cap=128、trials=256）に合わせる"]
}
*/
struct FlatMonteCarloConfig {
    std::uint64_t seed{1};
    std::uint64_t trials{256};
    std::uint32_t rollout_cap{128};
    std::int32_t score_scale_cp{1000};
};

/*
{
  "責務": { "FlatMonteCarloArmStats": "根の 1 手について、試行回数・報酬の合計・静的 fallback 値を保持する" },
  "フィールド": {
    "move": "根の合法手",
    "visits": "この手に割り当てた rollout の完了回数（中断された rollout は含まない）",
    "reward_sum": "完了した rollout の根視点報酬 [-1,1] の合計",
    "static_value": "未試行時に使う静的 fallback 値（根視点、[-1,1]）"
  }
}
*/
struct FlatMonteCarloArmStats {
    Move move{};
    std::uint64_t visits{0};
    double reward_sum{0.0};
    double static_value{0.0};
};

/*
{
  "責務": { "FlatMonteCarloOutcome": "1 回の探索の結果と、根の各手の内訳（試行均等性と符号の検証に使う）を保持する" },
  "フィールド": {
    "result": "Engine へ返す探索結果",
    "arms": "根の合法手ごとの内訳。合法手の列挙順と一致する",
    "stop": "停止理由（node_limit・time_limit・cancel・terminal・no_legal_moves のいずれか）"
  }
}
*/
struct FlatMonteCarloOutcome {
    SearchResult result{};
    std::vector<FlatMonteCarloArmStats> arms;
    std::string stop;
};

/*
{
  "責務": { "terminal_root_reward": "Core の終端判定を、根の手番から見た報酬 [-1,1] に変換する" },
  "処理": [
    "勝者が根の手番なら +1、勝者が相手なら -1",
    "敗者が根の手番なら -1、敗者が相手なら +1",
    "勝敗が無い場合は引分として 0 を返す"
  ],
  "引数": {
    "terminal": "Core の終端判定結果（先後の絶対値で表す）",
    "root": "根局面の手番"
  },
  "戻り値": { "reward": "根の手番から見た報酬。[-1,1]" },
  "補足": ["勝者と敗者の符号を反転すると報酬も符号が反転する（単体試験で確かめる）"]
}
*/
[[nodiscard]] double terminal_root_reward(const TerminalPositionResult& terminal, Color root);

/*
{
  "責務": { "repetition_root_reward": "Core の千日手判定を、根の手番から見た報酬 [-1,1] に変換する" },
  "処理": [
    "通常の千日手（Draw）は引分として 0",
    "先手の連続王手の反則なら、先手が根ならば -1、後手が根ならば +1",
    "後手の連続王手の反則なら、後手が根ならば -1、先手が根ならば +1"
  ],
  "引数": {
    "status": "Core の千日手判定の結果",
    "root": "根局面の手番"
  },
  "戻り値": { "reward": "根の手番から見た報酬。None（千日手でない）の場合は 0 を返す" },
  "補足": ["千日手は Core の判定だけを使い、独自の千日手判定を作らない（#475）"]
}
*/
[[nodiscard]] double repetition_root_reward(RepetitionStatus status, Color root);

/*
{
  "責務": { "static_root_value": "固定の駒価値評価（MaterialEvaluator）を根視点の [-1,1] へ写す" },
  "処理": [
    "手番側視点の評価値を、根視点へ符号を合わせる",
    "scale_cp で割り、[-1,1] の範囲に丸める"
  ],
  "引数": {
    "position": "評価する局面",
    "root": "根局面の手番",
    "scale_cp": "換算の除数（正の値であること）"
  },
  "戻り値": { "value": "根視点の固定評価値。[-1,1]" },
  "副作用": { "なし": "局面は変更しない" },
  "エラー": { "std::invalid_argument": "scale_cp が 1 未満" }
}
*/
[[nodiscard]] double static_root_value(const Position& position, Color root, std::int32_t scale_cp);

/*
{
  "責務": { "run_flat_monte_carlo": "根の合法手に rollout を round-robin で均等に配り、平均報酬が最大の手を選ぶ探索本体" },
  "処理": [
    "根が終端なら指さずに終える。合法手が無ければ同様に終える",
    "各根手の静的 fallback 値を求め、最初の fallback 手として確保する",
    "試行 t を根手 t mod n へ割り当て、履歴つき rollout を行って合計と回数を更新する",
    "各試行の前と rollout の各手の前に中断旗と時間上限を確かめる。中断された rollout の結果は捨てる",
    "平均（回数 1 以上）または静的 fallback 値（未試行）が最大の手を返す。同点は先頭の手"
  ],
  "引数": {
    "position": "探索対象の局面",
    "history": "実対局の局面履歴。末尾は position と一致すること",
    "limits": "time_limit は時間上限、node_limit は rollout 総数の上限（無ければ config.trials）。depth_limit は使わない",
    "config": "個体の予算と乱数の設定",
    "cancel": "中断旗",
    "token": "呼び出しごとの取消 token（#498）。省略時は取り消されない"
  },
  "戻り値": { "outcome": "探索結果と根手ごとの内訳と停止理由" },
  "副作用": { "なし": "局面・履歴は変更しない。乱数は呼び出しごとに seed から作り直す" },
  "エラー": { "std::invalid_argument": "履歴が空、末尾が局面と不一致、または config.score_scale_cp が 1 未満" }
}
*/
[[nodiscard]] FlatMonteCarloOutcome run_flat_monte_carlo(const Position& position, std::span<const Position> history,
                                                         const SearchLimits& limits, const FlatMonteCarloConfig& config,
                                                         const std::atomic<bool>& cancel,
                                                         const CancelToken& token = {});

/*
{
  "責務": { "FlatMonteCarloEngine": "根の各手に rollout を均等配分し、平均結果が最大の手を指す名前なしの Engine" },
  "処理": [
    "合法手は Core の列挙だけを使い、独自の合法手生成をしない",
    "木を作らず、試行ごとに履歴から rollout を行い、結果を根手ごとに集計する",
    "node_limit か time_limit で止め、完了した評価のうち平均最大の合法手を返す"
  ],
  "フィールド": { "config_": "予算と乱数の設定", "cancel_": "中断要求の旗（別スレッドから立てられる）" },
  "補足": [
    "探索中の状態は呼び出しごとに作り直すため、同じ入力なら同じ結果になる（#475）",
    "depth_limit は使わない。千日手は履歴つき探索で rollout 内も Core の adjudicate_repetition で判定する",
    "中断は request_cancel で立てた旗と request.cancel を各試行の前と rollout の各手の前に確かめる"
  ]
}
*/
class FlatMonteCarloEngine final : public Engine {
  public:
    /*
    {
      "責務": { "FlatMonteCarloEngine": "設定を受けて Engine を作る" },
      "引数": { "config": "予算と乱数の設定。既定値は Issue #475 の暫定 preset" },
      "エラー": { "std::invalid_argument": "score_scale_cp が 1 未満" }
    }
    */
    explicit FlatMonteCarloEngine(FlatMonteCarloConfig config = {});

    /*
    {
      "責務": { "name": "Registry ID と同じ個体名を返す" },
      "戻り値": { "name": "pure_flat_monte_carlo" }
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
      "責務": { "cancel_aware": "request.cancel を確認して中断するため true を返す" },
      "戻り値": { "aware": "true" }
    }
    */
    [[nodiscard]] bool cancel_aware() const override;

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
    FlatMonteCarloConfig config_;
    std::atomic<bool> cancel_{false};
};

} // namespace kadoka::shogi::flat_monte_carlo
