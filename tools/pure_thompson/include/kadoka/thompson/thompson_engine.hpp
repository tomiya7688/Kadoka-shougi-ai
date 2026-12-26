#pragma once

#include "kadoka/engine.hpp"
#include "kadoka/terminal.hpp"

#include <atomic>
#include <cstdint>
#include <span>
#include <string>

namespace kadoka::shogi::thompson {

/*
{
  "責務": { "ThompsonEngineConfig": "Thompson Sampling 個体の予算と乱数の設定を保持する" },
  "フィールド": {
    "seed": "乱数の種。同じ局面・予算・seed なら同じ手を返す（暫定 preset、#488）",
    "default_node_limit": "node_limit が無いときの rollout 数の上限（暫定 preset、#488）",
    "max_rollout_plies": "1 回の rollout の打ち切り手数。超えたら引分として 0.5 を返す（暫定 preset、#488）",
    "score_scale_cp": "事後平均 0.5 からの差を評価値 cp へ写す倍率（暫定 preset、#488）",
    "bernoulli_update": "true なら rollout の報酬を勝敗サンプルで更新する厳密 Bernoulli 版。false なら分数更新（既定、近似、#488）"
  },
  "補足": ["暫定 preset の値は設定と一緒に記録する（#488）", "bernoulli_update は search_config_hash に入る（#488）"]
}
*/
struct ThompsonEngineConfig {
    std::uint64_t seed{1};
    std::uint64_t default_node_limit{1000};
    std::uint32_t max_rollout_plies{200};
    std::int32_t score_scale_cp{1000};
    bool bernoulli_update{false};
};

/*
{
  "責務": { "root_reward": "終端の判定を、根の手番から見た報酬 [0,1] に変換する" },
  "処理": [
    "勝者が根の手番なら 1、敗者が根の手番なら 0 を返す",
    "勝者が相手なら 0、敗者が相手なら 1 を返す",
    "勝敗が無い引分と未確定は 0.5 を返す"
  ],
  "引数": {
    "terminal": "Core の終端判定結果（絶対の先後で表す）",
    "root": "根局面の手番（探索を始める側）"
  },
  "戻り値": { "reward": "根の手番から見た報酬。[0,1]" },
  "補足": [
    "勝者と敗者の符号を反転すると報酬は 1 - r になる（単体試験で確かめる）",
    "先後の絶対値で判定し、rollout 中の手番交代に影響されない"
  ]
}
*/
[[nodiscard]] double root_reward(const TerminalPositionResult& terminal, Color root);

/*
{
  "責務": { "ThompsonSamplingEngine": "候補手の Beta 事後分布に従い rollout を割り当てて、事後平均が最大の手を指す Core 向けの Engine" },
  "処理": [
    "合法手を Core で列挙し、終端なら指さずに終える",
    "候補ごとに Thompson sampling で rollout を割り当て、報酬で事後分布を更新する",
    "node_limit か time_limit で止め、試行済みの候補のうち事後平均が最大の手を返す"
  ],
  "フィールド": { "config_": "予算と乱数の設定", "cancel_": "中断要求の旗（別スレッドから立てられる）" },
  "補足": [
    "合法手と終局は Core の判定だけを使い、独自の合法手生成をしない",
    "探索中の状態は呼び出しごとに作り直すため、同じ入力なら同じ結果になる",
    "depth_limit は使わない（#488）。千日手は履歴つき探索で rollout 内も Core の adjudicate_repetition で判定する（#488）",
    "中断は request_cancel で立てた旗を各試行の前と rollout の各手の前に確かめる（#486 と同じ形）"
  ]
}
*/
class ThompsonSamplingEngine final : public Engine {
  public:
    /*
    {
      "責務": { "ThompsonSamplingEngine": "設定を受けて Engine を作る" },
      "引数": { "config": "予算と乱数の設定。既定値は暫定 preset（#488）" }
    }
    */
    explicit ThompsonSamplingEngine(ThompsonEngineConfig config = {});

    /*
    {
      "責務": { "name": "Registry ID と同じ個体名を返す" },
      "戻り値": { "name": "pure_thompson_sampling" }
    }
    */
    [[nodiscard]] std::string name() const override;

    /*
    {
      "責務": { "search": "Thompson sampling で候補手を評価し、事後平均が最大の合法手を返す" },
      "処理": [
        "根の終端判定が終端なら、指さずに理由を info へ書く",
        "合法手を列挙し、先頭を fallback として最初から確保する",
        "試行ごとに node_limit と time_limit を確かめ、候補を選んで rollout を行い報酬で更新する",
        "試行済みの候補のうち事後平均が最大の手を返す。無ければ fallback を返す"
      ],
      "引数": {
        "position": "探索対象の局面",
        "limits": "time_limit は時間上限、node_limit は rollout 数の上限。depth_limit は使わない"
      },
      "戻り値": {
        "result": "best_move は合法手。nodes は実行した rollout 数。score_cp は事後平均から換算した評価値。info は停止理由"
      },
      "副作用": { "状態": "なし。探索器の内部状態は残さない" },
      "補足": ["合法手が無い局面では best_move を既定値のままにする"]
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
      "責務": { "search": "履歴つきの探索要求を処理する。rollout の千日手判定に実対局の履歴を使う" },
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
    /*
    {
      "責務": { "search_with_history": "履歴を受け取る探索本体。両方の search から呼ばれる" },
      "引数": { "position": "探索対象の局面", "limits": "探索の上限", "history": "局面履歴。末尾は position" },
      "戻り値": { "result": "探索結果" }
    }
    */
    [[nodiscard]] SearchResult search_with_history(const Position& position, const SearchLimits& limits,
                                                   std::span<const Position> history);

    ThompsonEngineConfig config_;
    std::atomic<bool> cancel_{false};
};

} // namespace kadoka::shogi::thompson
