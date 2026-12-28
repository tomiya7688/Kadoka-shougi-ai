#pragma once

#include "kadoka/engine.hpp"
#include "kadoka/terminal.hpp"

#include <array>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace kadoka::shogi::kazeyomi {

/*
{
  "責務": { "kFeatureCount": "手の特徴ベクトルの次元数。特徴の並びは move_features の定義と一致させる" },
  "補足": ["0 捕獲の価値 / 1 成り / 2 駒打ち / 3 前進量 / 4 中央の着地（Issue #558）"]
}
*/
inline constexpr std::size_t kFeatureCount = 5;

/*
{
  "責務": { "kModelVersion": "風読みの渡り鳥のモデル版。特徴の並びや重みの意味を変えたら上げ、info に書いて結果を区別する" },
  "補足": ["v1 は Issue #558 の最小実装（特徴5次元、線形 softmax、外側ループ未実装）"]
}
*/
inline constexpr std::uint32_t kModelVersion = 1;

/*
{
  "責務": { "FeatureVector": "手の特徴ベクトルと、方策の重み（線形 softmax）の型" }
}
*/
using FeatureVector = std::array<double, kFeatureCount>;

/*
{
  "責務": { "KazeyomiConfig": "風読みの渡り鳥の適応と予算の設定を保持する" },
  "フィールド": {
    "theta0": "メタ初期化の重み。適応の出発点であり、L2 の基準点（暫定 preset、#558）",
    "adapt_steps": "内側ループの勾配ステップ数。0 なら適応せず theta0 のまま使う（ablation 用、#558）",
    "support_size": "支持集合に使う相手の直近の着手数の上限（暫定 preset、#558）",
    "inner_lr": "内側ループの学習率（暫定 preset、#558）",
    "l2_reg": "theta0 へ戻す L2 係数。過適応を抑える（暫定 preset、#558）"
  },
  "補足": [
    "暫定 preset の値は本設定と一緒に記録する。確定は測定で行う（#558）",
    "外側ループ（theta0 の学習）は未実装のため、theta0 は既定値の固定とする（#558）"
  ]
}
*/
struct KazeyomiConfig {
    FeatureVector theta0{1.0, 0.5, 0.0, 0.2,
                         0.1}; // 仮の値。#558 で測定して決める（根拠と測定方法は設計書の「仮の値」表）
    std::uint32_t adapt_steps{1}; // 仮の値。#558 で測定して決める（根拠と測定方法は設計書の「仮の値」表）
    std::uint32_t support_size{8}; // 仮の値。#558 で測定して決める（根拠と測定方法は設計書の「仮の値」表）
    double inner_lr{0.5}; // 仮の値。#558 で測定して決める（根拠と測定方法は設計書の「仮の値」表）
    double l2_reg{0.1}; // 仮の値。#558 で測定して決める（根拠と測定方法は設計書の「仮の値」表）
};

/*
{
  "責務": { "Observation": "支持集合の1件。ある局面で相手が実際に指した手を観測として持つ" },
  "フィールド": {
    "position": "観測の局面。手番は相手",
    "move": "相手が実際に指した手（局面の合法手の1つ）"
  }
}
*/
struct Observation {
    Position position;
    Move move;
};

/*
{
  "責務": { "AdaptResult": "内側ループの適応結果と費用を返す" },
  "フィールド": {
    "theta": "適応後の重み",
    "steps": "実行した勾配ステップ数",
    "evaluations": "適応中に評価した局面と手の数の合計。適応費用として使う",
    "cancelled": "中断要求で途中終了したなら true",
    "timed_out": "時間上限で途中終了したなら true"
  }
}
*/
struct AdaptResult {
    FeatureVector theta{};
    std::uint32_t steps{0};
    std::uint64_t evaluations{0};
    bool cancelled{false};
    bool timed_out{false};
};

/*
{
  "責務": { "move_features": "指し手を、その手を指す側の視点の特徴ベクトルにする" },
  "処理": [
    "手番側の視点で捕獲の価値（駒の価値を10で割った値）を求める",
    "成りと駒打ちを 0 か 1 で求める",
    "前進量を、手番側の前進方向に沿って 8 で割って求める。駒打ちは 0",
    "着地が 3 から 7 の筋と段なら中央の着地を 1 とする"
  ],
  "引数": {
    "position": "指す前の局面。手番がこの手を指す側",
    "move": "合法手の1つ"
  },
  "戻り値": { "features": "特徴ベクトル。先後を入れ替えた局面でも、同じ視点なら同じ値になる" },
  "補足": ["盤面と手番だけを使い、独自の合法手生成をしない"]
}
*/
[[nodiscard]] FeatureVector move_features(const Position& position, const Move& move);

/*
{
  "責務": { "collect_support": "履歴から、相手が指した手の観測を新しい順に最大 max_count 件集める" },
  "処理": [
    "履歴の連続する2局面 (p_i, p_i+1) で、p_i の手番が相手の組を新しい順に調べる",
    "p_i の合法手のうち、適用すると p_i+1 になる手を相手の手として観測にする",
    "max_count 件に達したら止める"
  ],
  "引数": {
    "history": "局面履歴。末尾は探索対象の局面",
    "root": "探索を依頼された側の手番。これと一致する手番の着手は観測にしない",
    "max_count": "観測の上限"
  },
  "戻り値": { "observations": "新しい順の観測。古い手の観測は後ろに並ぶ" },
  "補足": ["履歴に相手の手が無いときは空を返す。その場合は適応を行わない"]
}
*/
[[nodiscard]] std::vector<Observation> collect_support(std::span<const Position> history, Color root,
                                                       std::size_t max_count);

/*
{
  "責務": { "support_nll": "支持集合の観測について、重みのもとでの相手の手の負の対数尤度の合計を返す" },
  "処理": [
    "各観測の局面で合法手を列挙し、重みの線形 softmax の確率を求める",
    "観測された手の確率の対数を足し、符号を反転する"
  ],
  "引数": {
    "theta": "評価する重み",
    "support": "観測の列"
  },
  "戻り値": { "nll": "負の対数尤度の合計。観測が無ければ 0" },
  "補足": ["適応が損失を下げたかを単体試験で確かめるために公開する"]
}
*/
[[nodiscard]] double support_nll(const FeatureVector& theta, std::span<const Observation> support);

/*
{
  "責務": { "adapt_weights": "内側ループとして、支持集合の負の対数尤度と L2 項の勾配で重みを適応させる" },
  "処理": [
    "ステップごとに中断旗と時間上限を確かめ、立っていれば途中の重みを返す",
    "各観測で、E_p[φ] - φ(観測の手) を集めて平均する",
    "theta から学習率倍の平均勾配と L2 項（theta - theta0）を引く",
    "adapt_steps に達するか、観測が無ければ終える"
  ],
  "引数": {
    "support": "観測の列",
    "config": "適応の設定",
    "cancel": "中断旗",
    "deadline": "時間上限の時刻。空なら上限なし"
  },
  "戻り値": { "result": "適応後の重みと費用" },
  "副作用": { "状態": "なし。呼び出しごとに theta0 から始める" },
  "補足": ["adapt_steps が 0 なら theta0 をそのまま返す（ablation）"]
}
*/
[[nodiscard]] AdaptResult adapt_weights(std::span<const Observation> support, const KazeyomiConfig& config,
                                        const std::atomic<bool>& cancel,
                                        std::optional<std::chrono::steady_clock::time_point> deadline);

/*
{
  "責務": { "SupportQuerySplit": "履歴から取り出した観測を、適応に使う支持集合と、評価に使う問い合わせ集合に分けて持つ" },
  "フィールド": {
    "support": "新しい順の観測。適応（内側ループ）に使う",
    "query": "支持集合より古い観測。外側ループで適応後の良さを測るのに使う（支持集合と重ならない）"
  }
}
*/
struct SupportQuerySplit {
    std::vector<Observation> support;
    std::vector<Observation> query;
};

/*
{
  "責務": { "OuterConfig": "外側ループ（theta0 の学習）の反復回数と学習率を保持する" },
  "フィールド": {
    "outer_steps": "外側ループの反復回数。0 なら theta0 を変えない（#558）",
    "outer_lr": "theta0 を動かす学習率（暫定 preset、#558）"
  },
  "補足": ["暫定 preset の値は本設定と一緒に記録する。確定は #558 の測定で行う"]
}
*/
struct OuterConfig {
    std::uint32_t outer_steps{1}; // 仮の値。#558 で測定して決める（根拠と測定方法は設計書の「仮の値」表）
    double outer_lr{0.1}; // 仮の値。#558 で測定して決める（根拠と測定方法は設計書の「仮の値」表）
};

/*
{
  "責務": { "KazeyomiTask": "外側ループの1 task（相手・戦型・時間予算の組）と、その支持集合・問い合わせ集合を持つ" },
  "フィールド": {
    "id": "task の識別子。結果の区別に使う",
    "opponent": "相手の識別子（記録用。学習の計算では使わない）",
    "style": "戦型の識別子（記録用。学習の計算では使わない）",
    "time_budget_ms": "この task の適応に使う時間上限（ミリ秒）。0 なら適応は即時に止まる",
    "support": "適応に使う観測",
    "query": "適応後の良さを測る観測"
  },
  "補足": ["対局記録からは build_tasks で作る。対局記録ファイルの読み込みは未接続（設計書の「未実装と未検証」、#558）"]
}
*/
struct KazeyomiTask {
    std::string id;
    std::string opponent;
    std::string style;
    std::uint32_t time_budget_ms;
    std::vector<Observation> support;
    std::vector<Observation> query;
};

/*
{
  "責務": { "OuterResult": "外側ループの結果と費用を返す" },
  "フィールド": {
    "theta0": "更新後のメタ初期化の重み",
    "steps": "完了した外側の反復数（途中で止まった反復は含めない）",
    "tasks_used": "更新に使えた task の延べ数",
    "evaluations": "内側と外側で評価した局面と手の数の合計。外側の費用として使う",
    "cancelled": "中断要求で止まったなら true",
    "timed_out": "全体の時間上限で止まったなら true"
  }
}
*/
struct OuterResult {
    FeatureVector theta0{};
    std::uint32_t steps{0};
    std::size_t tasks_used{0};
    std::uint64_t evaluations{0};
    bool cancelled{false};
    bool timed_out{false};
};

/*
{
  "責務": { "split_support_query": "履歴から相手の手を新しい順に集め、新しい方を支持集合、続く古い方を問い合わせ集合に分ける" },
  "処理": [
    "collect_support で support_size + query_size 件まで集める",
    "新しい support_size 件を支持集合、残りを問い合わせ集合にする"
  ],
  "引数": {
    "history": "局面履歴。末尾は探索対象の局面",
    "root": "探索を依頼された側の手番",
    "support_size": "支持集合の件数の上限",
    "query_size": "問い合わせ集合の件数の上限"
  },
  "戻り値": { "split": "支持集合と問い合わせ集合。どちらも重ならない" },
  "補足": ["履歴の相手の手が足りなければ、問い合わせ集合が空になりうる"]
}
*/
[[nodiscard]] SupportQuerySplit split_support_query(std::span<const Position> history, Color root,
                                                    std::size_t support_size, std::size_t query_size);

/*
{
  "責務": { "outer_update": "各 task で支持集合に内側ループ適応し、問い合わせ集合の勾配の平均で theta0 を動かす（一次近似の外側ループ、#558）" },
  "処理": [
    "反復ごとに、各 task を現在の theta0 から adapt_weights で適応させる（task の時間上限を使う）",
    "適応後の重みで問い合わせ集合の平均勾配を求め、使えた task で平均する",
    "平均勾配に outer_lr を掛けて theta0 から引く",
    "中断旗または全体の時間上限に当たった反復は、その反復の更新を捨てて止まる"
  ],
  "引数": {
    "tasks": "外側ループに使う task の列",
    "config": "内側ループの設定。theta0 を出発点にする",
    "outer": "外側ループの反復回数と学習率",
    "cancel": "中断旗",
    "deadline": "全体の時間上限の時刻。空なら上限なし"
  },
  "戻り値": { "result": "更新後の theta0 と費用" },
  "副作用": { "状態": "なし。引数の設定を変えず、結果として新しい theta0 を返す" },
  "補足": [
    "一次近似（FOMAML 型）。内側の適応を通した二次の項は使わない（#558）",
    "task が空、または問い合わせ集合が空の反復は theta0 を変えない",
    "乱数は使わない。時間上限に当たる場合は結果が時間に依存する"
  ]
}
*/
[[nodiscard]] OuterResult outer_update(std::span<const KazeyomiTask> tasks, const KazeyomiConfig& config,
                                       const OuterConfig& outer, const std::atomic<bool>& cancel,
                                       std::optional<std::chrono::steady_clock::time_point> deadline);

/*
{
  "責務": { "KazeyomiGameRecord": "task を作る入力の1局分。対局記録を読む側とつなぐ口（#558）" },
  "フィールド": {
    "id": "対局の識別子。task の id になる",
    "opponent": "相手の識別子",
    "style": "戦型の識別子",
    "time_budget_ms": "この対局の時間予算（ミリ秒）。task の適応の時間上限にもなる",
    "self": "適応する側の手番。もう一方の手番の着手を観測にする",
    "history": "開始局面からの局面列。末尾は終了時点の局面"
  },
  "補足": ["対局記録ファイル（League Dataset Export の games.jsonl）からこの型を作る処理は未接続（#558）"]
}
*/
struct KazeyomiGameRecord {
    std::string id;
    std::string opponent;
    std::string style;
    std::uint32_t time_budget_ms;
    Color self;
    std::vector<Position> history;
};

/*
{
  "責務": { "TaskBuildResult": "対局記録から作った task の列と、除外した局数を返す" },
  "フィールド": {
    "tasks": "入力の順に並んだ task。支持集合と問い合わせ集合はどちらも空でない",
    "skipped": "相手の手が足りず、支持集合か問い合わせ集合が空になって除外した局数"
  }
}
*/
struct TaskBuildResult {
    std::vector<KazeyomiTask> tasks;
    std::size_t skipped{0};
};

/*
{
  "責務": { "build_tasks": "対局記録を1局1 task に分割する" },
  "処理": [
    "局ごとに split_support_query で支持集合と問い合わせ集合を分ける",
    "どちらかが空の局は除外して数える"
  ],
  "引数": {
    "games": "対局記録の列",
    "support_size": "支持集合の件数の上限",
    "query_size": "問い合わせ集合の件数の上限"
  },
  "戻り値": { "result": "task の列と除外数" },
  "補足": ["別の局の観測は混ぜない。対局中の適応が1局の履歴だけを使うことに合わせる（#558）"]
}
*/
[[nodiscard]] TaskBuildResult build_tasks(std::span<const KazeyomiGameRecord> games, std::size_t support_size,
                                          std::size_t query_size);

/*
{
  "責務": { "TaskHoldout": "学習に使わず、未見の評価に残す相手・戦型・時間予算を指定する" },
  "フィールド": {
    "opponents": "未見にする相手の識別子",
    "styles": "未見にする戦型の識別子",
    "time_budgets_ms": "未見にする時間予算（ミリ秒）"
  }
}
*/
struct TaskHoldout {
    std::vector<std::string> opponents;
    std::vector<std::string> styles;
    std::vector<std::uint32_t> time_budgets_ms;
};

/*
{
  "責務": { "TaskPartition": "task を学習側と未見側に分けて持つ" },
  "フィールド": {
    "seen": "相手・戦型・時間予算のどれも指定に当たらない task（外側ループに使う）",
    "unseen": "どれか1つでも指定に当たる task（転移の評価だけに使う）"
  }
}
*/
struct TaskPartition {
    std::vector<KazeyomiTask> seen;
    std::vector<KazeyomiTask> unseen;
};

/*
{
  "責務": { "partition_tasks": "未見の指定に従い、task を学習側と未見側に分ける" },
  "引数": { "tasks": "分ける task の列", "holdout": "未見にする相手・戦型・時間予算" },
  "戻り値": { "partition": "学習側と未見側。それぞれ入力の順を保つ" }
}
*/
[[nodiscard]] TaskPartition partition_tasks(std::span<const KazeyomiTask> tasks, const TaskHoldout& holdout);

/*
{
  "責務": { "AdaptEvaluation": "適応の前後の良さ、過適応の目安、適応費用をまとめる" },
  "フィールド": {
    "tasks": "平均に入れた task の数。0 なら各平均は 0",
    "support_nll_before": "支持集合の、手1件あたりの負の対数尤度（適応前）の task 平均",
    "support_nll_after": "同じく適応後",
    "query_nll_before": "問い合わせ集合の、手1件あたりの負の対数尤度（適応前）の task 平均",
    "query_nll_after": "同じく適応後",
    "overfit_gap": "支持集合の改善量から問い合わせ集合の改善量を引いた値。大きいほど過適応",
    "shift": "theta0 から適応後の重みまでの L2 距離の task 平均",
    "evaluations": "適応の費用（評価した局面と手の数の合計）。採点のための評価は含めない",
    "timed_out_tasks": "task の時間予算で適応が打ち切られた task の数",
    "cancelled": "中断要求で止まったなら true",
    "timed_out": "全体の時間上限で止まったなら true"
  }
}
*/
struct AdaptEvaluation {
    std::size_t tasks{0};
    double support_nll_before{0.0};
    double support_nll_after{0.0};
    double query_nll_before{0.0};
    double query_nll_after{0.0};
    double overfit_gap{0.0};
    double shift{0.0};
    std::uint64_t evaluations{0};
    std::size_t timed_out_tasks{0};
    bool cancelled{false};
    bool timed_out{false};
};

/*
{
  "責務": { "evaluate_adaptation": "各 task で支持集合に適応し、適応前後の負の対数尤度・過適応・費用を測る" },
  "処理": [
    "task ごとに theta0 から adapt_weights で適応させる（task の時間予算を使う）",
    "支持集合と問い合わせ集合の両方で、theta0 と適応後の重みの負の対数尤度を求める",
    "どちらかに使える観測が無い task は平均に入れない",
    "中断旗か全体の時間上限に当たった task は捨てて止まり、それまでの平均を返す"
  ],
  "引数": {
    "tasks": "評価する task の列",
    "config": "適応の設定。adapt_steps が 0 なら適応なしの ablation になる",
    "cancel": "中断旗",
    "deadline": "全体の時間上限の時刻。空なら上限なし"
  },
  "戻り値": { "evaluation": "task で平均した指標と費用" },
  "補足": ["方策の当てはまりの指標であり、棋力ではない（#558）"]
}
*/
[[nodiscard]] AdaptEvaluation evaluate_adaptation(std::span<const KazeyomiTask> tasks, const KazeyomiConfig& config,
                                                  const std::atomic<bool>& cancel,
                                                  std::optional<std::chrono::steady_clock::time_point> deadline);

/*
{
  "責務": { "KazeyomiMetaEngine": "相手の直近の着手から方策の重みを少数ステップで適応させ、適応後の方策で手を選ぶ Core 向けの Engine（風読みの渡り鳥、Issue #558）" },
  "処理": [
    "合法手を Core で列挙し、先頭を fallback として最初に確保する",
    "履歴から相手の手の支持集合を集める",
    "支持集合で重みを内側ループ適応させる",
    "適応後の重みで合法手を採点し、最大の手を返す"
  ],
  "フィールド": { "config_": "適応と予算の設定", "cancel_": "中断要求の旗（別スレッドから立てられる）" },
  "補足": [
    "合法手と手番は Core の判定だけを使う",
    "適応は node_limit では切らず、時間上限と中断の旗でだけ途中終了する（#558）",
    "探索の状態は呼び出しごとに作り直すため、同じ入力なら同じ結果になる"
  ]
}
*/
class KazeyomiMetaEngine final : public Engine {
  public:
    /*
    {
      "責務": { "KazeyomiMetaEngine": "設定を受けて Engine を作る" },
      "引数": { "config": "適応と予算の設定。既定値は暫定 preset（#558）" }
    }
    */
    explicit KazeyomiMetaEngine(KazeyomiConfig config = {});

    /*
    {
      "責務": { "name": "個体名を返す" },
      "戻り値": { "name": "kazeyomi_meta_learning" }
    }
    */
    [[nodiscard]] std::string name() const override;

    /*
    {
      "責務": { "search": "履歴なしの探索。相手の観測は無いので適応せず theta0 で採点する" },
      "引数": {
        "position": "探索対象の局面",
        "limits": "探索の上限。time_limit だけ使う"
      },
      "戻り値": { "result": "探索結果。info に停止理由と適応の内訳を書く" }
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
      "責務": { "search": "履歴つきの探索要求を処理し、相手の手の観測に実対局の履歴を使う" },
      "引数": { "request": "局面・上限・履歴。履歴の末尾は局面と一致すること" },
      "戻り値": { "result": "探索結果" },
      "エラー": { "std::invalid_argument": "履歴が空、または末尾が局面と一致しない" }
    }
    */
    [[nodiscard]] SearchResult search(const SearchRequest& request) override;

    /*
    {
      "責務": { "request_cancel": "実行中または次の探索へ中断を要求する" },
      "副作用": { "cancel_": "true になる。clear_cancel を呼ぶまで適応は打ち切られる" }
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

    KazeyomiConfig config_;
    std::atomic<bool> cancel_{false};
};

} // namespace kadoka::shogi::kazeyomi
