#pragma once

/*
{
  "責務": "迷宮の入口の探索器。安全な根手の中から、相手にとって読みづらく自分には読みやすい局面を作る手を選ぶ（Issue #326）"
}
*/

#include "kadoka/engine.hpp"
#include "kadoka/maze/maze_complexity.hpp"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <unordered_map>

namespace kadoka::maze {

/*
{
  "責務": { "MazeOptions": "迷宮の入口の探索の設定を保持する" },
  "フィールド": {
    "variant": "変種（公式版または純粋版）",
    "minimax_depth": "根手の評価に使う固定深さ（search の depth_limit があればそれを使う。暫定値 #326）",
    "default_node_limit": "search の node_limit が無い時の探索ノード数の上限（暫定値 #326）",
    "memory_capacity": "Maze Memory に保持する子局面の上限（超えたら全て捨てる。暫定値 #326）",
    "reply_tolerance_cp": "相手の有力応手とみなす、最善の応手からの評価の下げ幅（cp。暫定値 #326）",
    "safety": "安全帯と勝ち帯の閾値",
    "weights": "複雑性の線形モデルの重み"
  },
  "補足": ["既定値は暫定の設定（#326）。変えた時は個体の設定 hash も変える"]
}
*/
struct MazeOptions {
    MazeVariant variant = MazeVariant::Official;
    int minimax_depth = 2;
    std::int64_t default_node_limit = 200000;
    std::size_t memory_capacity = 4096;
    int reply_tolerance_cp = 150;
    SafetyConfig safety{};
    PredictorWeights weights{};
};

/*
{
  "責務": { "ChildAnalysis": "子局面1つを相手の側から分析した結果（Maze Memory の値）を保持する" },
  "フィールド": {
    "replies": "相手の合法応手数",
    "plausible": "相手の有力応手数",
    "tactical": "相手の応手に含まれる駒取り・王手の数",
    "reply_stddev": "相手の有力応手の評価の標準偏差（cp）"
  }
}
*/
struct ChildAnalysis {
    std::uint32_t replies = 0;
    std::uint32_t plausible = 0;
    std::uint32_t tactical = 0;
    double reply_stddev = 0.0;
};

/*
{
  "責務": { "MazeTelemetry": "直近の1回の探索で使った自分と相手の計算量、キャッシュ、停止理由を保持する" },
  "フィールド": {
    "self_nodes": "探索全体で自分が使ったノード数",
    "analysis_nodes": "迷宮の分析（相手の応手の評価）で自分が使ったノード数（自分の余計な計算の推定）",
    "opponent_cost_proxy": "選んだ根手の後の相手の合法応手数（相手の余計な計算の推定）",
    "cache_lookups": "Maze Memory を引いた回数",
    "cache_hits": "Maze Memory が分析済みだった回数",
    "budget": "局面の予算",
    "compute_exchange_rate": "相手の余計な計算を自分の余計な計算で割った値。自分の余計な計算が0なら空",
    "stop": "停止理由（completed・budget_exhausted・cancelled・single_candidate・no_legal_moves）",
    "self_elapsed_ms": "探索全体の自分の実時間（ミリ秒。計測のみで、手の選択には使わない）"
  }
}
*/
struct MazeTelemetry {
    std::uint64_t self_nodes = 0;
    std::uint64_t analysis_nodes = 0;
    std::uint64_t opponent_cost_proxy = 0;
    std::uint64_t cache_lookups = 0;
    std::uint64_t cache_hits = 0;
    MazeBudget budget = MazeBudget::Equal;
    std::optional<double> compute_exchange_rate{};
    std::string stop = "none";
    double self_elapsed_ms = 0.0;
};

/*
{
  "責務": { "MazeMemory": "分析済みの子局面を保持し、同じ局面の再分析を避ける（Maze Memory）" },
  "処理": [
    "局面の盤面・持ち駒・手番から手数を除いた鍵で保存と検索をする",
    "上限に達したら全て捨てる（暫定の単純な方式。#326）"
  ],
  "フィールド": { "capacity_": "保持できる件数の上限", "entries_": "鍵から分析結果への対応" },
  "補足": ["探索器の状態であり、対局をまたいで共有しない（単独の探索器ごとに持つ）"]
}
*/
class MazeMemory {
  public:
    /*
    {}
    */
    explicit MazeMemory(std::size_t capacity);

    /*
    {}
    */
    [[nodiscard]] std::optional<ChildAnalysis> find(const std::string& key) const;

    /*
    {}
    */
    void store(const std::string& key, const ChildAnalysis& analysis);

    /*
    {}
    */
    [[nodiscard]] std::size_t size() const noexcept;

  private:
    std::size_t capacity_;
    std::unordered_map<std::string, ChildAnalysis> entries_;
};

/*
{
  "責務": { "MazeEntranceEngine": "迷宮の入口の探索をCoreのEngineとして動かす。合法手・終局・千日手はCoreに従い、独自の合法手生成をしない" },
  "処理": [
    "合法手を生成し、無ければ詰みの評価を返し、1つならそれを返す",
    "各根手を固定深さのminimaxで評価し、別手法（1段浅い探索・1手読み）との不一致を数える",
    "各根手の後の相手の応手を分析し、有力応手・戦術・評価の揺れを求める（Maze Memory を使う）",
    "安全帯と勝ち帯の中で、変種の目的を最大にする根手を選ぶ",
    "中断・時間切れ・予算切れの時は、それまでに評価できた根手の最善を返す（合法fallback）"
  ],
  "フィールド": {
    "options_": "探索の設定（構築時に固定）",
    "memory_": "Maze Memory",
    "telemetry_": "直近の探索の計量",
    "cancel_": "中断要求の旗（request_cancel で立つ）"
  },
  "補足": [
    "評価器は alpha_beta::MaterialEvaluator に固定する",
    "相手の協力を前提にしない。手番側の視点のスコアを返す",
    "千日手は根の子局面に対して Core の adjudicate_repetition で判定する（履歴つき探索の時）"
  ]
}
*/
class MazeEntranceEngine final : public shogi::Engine {
  public:
    using shogi::Engine::search;

    /*
    {}
    */
    explicit MazeEntranceEngine(MazeOptions options = {});

    /*
    {}
    */
    [[nodiscard]] std::string name() const override;

    /*
    {}
    */
    [[nodiscard]] shogi::SearchResult search(const shogi::Position& position,
                                             const shogi::SearchLimits& limits) override;

    /*
    {}
    */
    [[nodiscard]] bool history_aware() const override;

    /*
    {}
    */
    [[nodiscard]] shogi::SearchResult search(const shogi::SearchRequest& request) override;

    /*
    {}
    */
    void request_cancel() noexcept;

    /*
    {}
    */
    void clear_cancel() noexcept;

    /*
    {}
    */
    [[nodiscard]] const MazeTelemetry& last_telemetry() const noexcept;

    /*
    {}
    */
    [[nodiscard]] const MazeMemory& memory() const noexcept;

  private:
    MazeOptions options_;
    MazeMemory memory_;
    MazeTelemetry telemetry_;
    std::atomic<bool> cancel_{false};
};

} // namespace kadoka::maze
