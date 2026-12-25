#pragma once

#include "kadoka/cem/cross_entropy.hpp"
#include "kadoka/engine.hpp"
#include "kadoka/terminal.hpp"

#include <atomic>
#include <cstdint>
#include <span>
#include <string>

namespace kadoka::shogi::cem {

/*
{
  "責務": { "CemEngineConfig": "交差エントロピー法の個体の予算・固定深さ・分布の設定を保持する" },
  "フィールド": {
    "default_node_limit": "node_limit が無いときの minimax ノード数の上限（暫定 preset、#487）",
    "minimax_depth": "各候補手を評価する固定深さ（暫定 preset、#487）",
    "distribution": "交差エントロピー法の標本数・精鋭率・平滑化・探索下限・反復上限・乱数の種（暫定 preset、#487）"
  },
  "補足": [
    "評価器は alpha_beta::MaterialEvaluator に固定する（対照群と同じ評価器、#487）",
    "暫定 preset の値は search_config_hash に入るため、変えると個体 ID が変わる（#487）"
  ]
}
*/
struct CemEngineConfig {
    std::uint64_t default_node_limit{1000};
    int minimax_depth{2};
    CrossEntropyConfig distribution{};
};

/*
{
  "責務": { "CrossEntropyMethodEngine": "候補手の分布から交差エントロピー法で根手を選び、固定深さ minimax で評価して最良の合法手を返す Core 向けの Engine" },
  "処理": [
    "合法手を Core で列挙し、先頭を fallback として確保する",
    "候補手を分布から引き、未評価の候補だけ履歴つき minimax で評価する",
    "精鋭の頻度で分布を更新し、予算・時間・中断・反復上限で止める",
    "評価値が最大の手を返す。評価が 1 つも無ければ fallback を返す"
  ],
  "フィールド": { "config_": "予算と分布の設定", "cancel_": "中断要求の旗（別スレッドから立てられる）" },
  "補足": [
    "合法手と終局は Core の判定だけを使い、独自の合法手生成をしない",
    "探索中の状態は呼び出しごとに作り直すため、同じ入力なら同じ結果になる",
    "depth_limit は使わない（#487）。千日手は履歴つき探索で minimax 内も Core の adjudicate_repetition で判定する（#487）",
    "中断は request_cancel で立てた旗を各評価の前と minimax の各ノードで確かめる（#486・#488 と同じ形）"
  ]
}
*/
class CrossEntropyMethodEngine final : public Engine {
  public:
    /*
    {
      "責務": { "CrossEntropyMethodEngine": "設定を受けて Engine を作る" },
      "引数": { "config": "予算と分布の設定。既定値は暫定 preset（#487）" },
      "エラー": { "std::invalid_argument": "minimax_depth が 1 未満、default_node_limit が 0、または分布の設定が無効なとき" }
    }
    */
    explicit CrossEntropyMethodEngine(CemEngineConfig config = {});

    /*
    {
      "責務": { "name": "Registry ID と同じ個体名を返す" },
      "戻り値": { "name": "pure_cross_entropy_method" }
    }
    */
    [[nodiscard]] std::string name() const override;

    /*
    {
      "責務": { "search": "交差エントロピー法で候補手を評価し、評価値最大の合法手を返す" },
      "引数": {
        "position": "探索対象の局面",
        "limits": "time_limit は時間上限、node_limit は minimax ノード数の上限。depth_limit は使わない"
      },
      "戻り値": {
        "result": "best_move は合法手。nodes は使った minimax ノード数。score_cp は評価値。info は統計と停止理由"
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
      "責務": { "search": "履歴つきの探索要求を処理する。minimax の千日手判定に実対局の履歴を使う" },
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

    CemEngineConfig config_;
    std::atomic<bool> cancel_{false};
};

} // namespace kadoka::shogi::cem
