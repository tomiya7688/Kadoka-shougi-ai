#pragma once

#include "kadoka/engine.hpp"
#include "kadoka/sequential_accept/sequential_accept.hpp"

#include <atomic>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>

namespace kadoka::shogi::sequential_accept {

/* Registry 上の識別子。#322 の公式 AI の純粋基準（pure_sequential_accept_reject_v1）として固定する。 */
inline constexpr std::string_view kSequentialRegistryId = "pure_sequential_accept_reject_v1";

/*
{
  "責務": { "SequentialDecision": "Core 局面での 1 手の決定結果と、その質問の記録を保持する" },
  "フィールド": {
    "result": "Engine と同じ形の探索結果。best_move は必ず合法手（規定の fallback を含む）",
    "trace": "逐次受理の停止理由と質問の記録"
  }
}
*/
struct SequentialDecision {
    SearchResult result{};
    SequentialTrace trace{};
};

/*
{
  "責務": { "decide_sequential_move": "Core の合法手を正準順に並べ、逐次 YES/NO で 1 手を決める" },
  "処理": [
    "根が終端なら指さずに終える（info に terminal を書く）",
    "合法手を正準順（移動元・移動先・成り・駒打ちの順）に並べ、先頭を規定の fallback として確保する",
    "受理判定器は、1 手指した後の局面を Core の終端判定・千日手判定で調べ、相手の最善応手後の駒得を評価値にする",
    "sequential_accept::run_sequential_accept で質問し、最初の YES の手を指す",
    "YES が無い停止では fallback（正準順の先頭）を指し、YES として数えない"
  ],
  "引数": {
    "position": "探索対象の局面",
    "limits": "node_limit は質問数の上限、time_limit は時間上限。depth_limit は使わない",
    "history": "実対局の局面履歴。空なら千日手の判定を省く。末尾は position と一致する",
    "config": "順序・閾値・上限の設定",
    "cancel": "中断旗。立っていれば次の質問の前に止まる"
  },
  "戻り値": { "decision": "選んだ手、評価値、停止理由、質問の記録" },
  "副作用": { "なし": "局面・履歴・中断旗を読むだけ" },
  "補足": [
    "合法手・終端・千日手は Core だけを使う（#322）",
    "時間切れ・中断・質問上限でも合法手を返す"
  ]
}
*/
[[nodiscard]] SequentialDecision decide_sequential_move(const Position& position, const SearchLimits& limits,
                                                        std::span<const Position> history,
                                                        const SequentialConfig& config,
                                                        const std::atomic<bool>& cancel);

/*
{
  "責務": { "measure_order_sensitivity": "同じ局面群で 2 つの順序が選ぶ手の食い違いの割合を測る（順序依存性の測定）" },
  "処理": [
    "各局面で、順序 a と順序 b のそれぞれの設定で decide_sequential_move を呼ぶ",
    "best_move が異なった局面の数を、局面数で割る"
  ],
  "引数": {
    "positions": "測定する局面の列",
    "base": "順序以外の設定",
    "first": "順序 a",
    "second": "順序 b",
    "limits": "探索の上限"
  },
  "戻り値": { "rate": "食い違った局面の割合 [0,1]。局面が無ければ 0" }
}
*/
[[nodiscard]] double measure_order_sensitivity(std::span<const Position> positions, const SequentialConfig& base,
                                               CandidateOrder first, CandidateOrder second, const SearchLimits& limits);

/*
{
  "責務": { "SequentialAcceptEngine": "逐次 YES/NO で手を選ぶ名前付き Engine。Core の合法手・終端・千日手だけを使う" },
  "処理": [
    "search(局面, 上限) は履歴なしで decide_sequential_move を呼ぶ",
    "search(要求) は履歴を検証してから decide_sequential_move を呼ぶ",
    "中断旗が立つと、次の質問の前に止まり fallback の合法手を返す"
  ],
  "フィールド": { "config_": "順序・閾値・上限の設定", "cancel_": "中断旗（別スレッドから立てられる）" },
  "補足": [
    "探索の状態は呼び出しごとに作り直すため、同じ入力なら同じ結果になる",
    "depth_limit は使わない"
  ]
}
*/
class SequentialAcceptEngine final : public Engine {
  public:
    /*
    {
      "責務": { "SequentialAcceptEngine": "設定を受けて Engine を作る" },
      "引数": { "config": "順序・閾値・上限の設定。既定値は #322 の初期値" }
    }
    */
    explicit SequentialAcceptEngine(SequentialConfig config = {});

    /*
    {
      "責務": { "name": "Registry ID と同じ個体名を返す" },
      "戻り値": { "name": "pure_sequential_accept_reject_v1" }
    }
    */
    [[nodiscard]] std::string name() const override;

    /*
    {
      "責務": { "search": "履歴なしで逐次 YES/NO により手を選ぶ" },
      "引数": { "position": "探索対象の局面", "limits": "探索の上限" },
      "戻り値": { "result": "best_move は合法手。info に停止理由と質問数を書く" }
    }
    */
    [[nodiscard]] SearchResult search(const Position& position, const SearchLimits& limits) override;

    using Engine::search;

    /*
    {
      "責務": { "history_aware": "千日手の判定に履歴を使うため true を返す" },
      "戻り値": { "aware": "true" }
    }
    */
    [[nodiscard]] bool history_aware() const override;

    /*
    {
      "責務": { "search": "履歴つきの探索要求を処理する。千日手の判定に実対局の履歴を使う" },
      "引数": { "request": "局面・上限・履歴。履歴の末尾は局面と一致すること" },
      "戻り値": { "result": "探索結果" },
      "エラー": { "std::invalid_argument": "履歴が空、または末尾が局面と一致しない" }
    }
    */
    [[nodiscard]] SearchResult search(const SearchRequest& request) override;

    /*
    {
      "責務": { "request_cancel": "実行中または次の探索へ中断を要求する" },
      "副作用": { "cancel_": "true になる。clear_cancel を呼ぶまで質問は打ち切られる" }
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
    SequentialConfig config_;
    std::atomic<bool> cancel_{false};
};

} /* namespace kadoka::shogi::sequential_accept */
