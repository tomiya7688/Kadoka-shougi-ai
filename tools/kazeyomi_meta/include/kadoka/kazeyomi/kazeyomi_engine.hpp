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
    "外側ループ（outer_update）は関数として実装済み。Engine の theta0 は既定値の固定で、学習結果の接続は後続の作業とする（#558）"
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
  "補足": ["task の作り方（League の対局記録からの分割）は未実装。依存は設計書の「未実装と未検証」を参照（#558）"]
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
  "責務": { "validate_config": "内側ループの設定が使える値かを確かめ、使えなければ例外を投げる（設定とモデル版、#558）" },
  "処理": [
    "theta0 の各成分が有限かを確かめる",
    "inner_lr と l2_reg が有限で 0 以上かを確かめる"
  ],
  "引数": { "config": "確かめる設定" },
  "エラー": { "std::invalid_argument": "NaN、無限大、負の学習率または L2 係数があるとき" },
  "補足": ["0 は許す。inner_lr = 0 と l2_reg = 0 は ablation として使うため（#558）"]
}
*/
void validate_config(const KazeyomiConfig& config);

/*
{
  "責務": { "validate_outer_config": "外側ループの設定が使える値かを確かめ、使えなければ例外を投げる（設定とモデル版、#558）" },
  "処理": ["outer_lr が有限で 0 以上かを確かめる"],
  "引数": { "outer": "確かめる外側の設定" },
  "エラー": { "std::invalid_argument": "NaN、無限大、負の学習率があるとき" },
  "補足": ["outer_lr = 0 は theta0 を動かさない ablation として許す（#558）"]
}
*/
void validate_outer_config(const OuterConfig& outer);

/*
{
  "責務": { "GameRecord": "task の作成に使う1局の記録。学習者の手番、相手と戦型と時間予算の組、局面履歴を持つ（task 分割の入力、#558）" },
  "フィールド": {
    "opponent": "相手の識別子。同じ相手の局を同じ task にまとめる",
    "style": "戦型の識別子。同じ戦型の局を同じ task にまとめる",
    "time_budget_ms": "この局の task に使う時間上限（ミリ秒）。同じ値の局だけを同じ task にまとめる",
    "root": "学習者の手番（観測は相手の手だけを使う）",
    "history": "局面履歴。初期局面から末尾までの局面列"
  },
  "補足": ["League の対局記録からの読み込みは未実装。入力は呼び出し側が作る（#558、設計書の未実装の項）"]
}
*/
struct GameRecord {
    std::string opponent;
    std::string style;
    std::uint32_t time_budget_ms{0};
    Color root{Color::Black};
    std::vector<Position> history;
};

/*
{
  "責務": { "build_tasks": "局の記録を、相手・戦型・時間予算の組ごとの task にまとめ、各局を支持集合と問い合わせ集合に分ける（#558）" },
  "処理": [
    "局を先頭から順に見て、相手・戦型・時間予算が同じ組の task を探す。無ければ新しく作る（出現順）",
    "各局を split_support_query で支持集合と問い合わせ集合に分け、task の support と query に順に追加する",
    "task の id は 相手/戦型/時間予算ms の形で作る"
  ],
  "引数": {
    "records": "局の記録の列",
    "support_size": "1局あたりの支持集合の件数の上限",
    "query_size": "1局あたりの問い合わせ集合の件数の上限"
  },
  "戻り値": { "tasks": "出現順の task の列。履歴が無い局は観測を追加しない" },
  "副作用": { "状態": "なし。乱数は使わない" },
  "補足": [
    "支持集合は局ごとに新しい順に取るため、1 task の支持集合は局の数だけ増えうる（#558）",
    "同じ局を支持と問い合わせに二重に使わない（split_support_query の性質）",
    "学習の実行と League との接続は未実施（設計書の未実装の項、#558）"
  ]
}
*/
[[nodiscard]] std::vector<KazeyomiTask> build_tasks(std::span<const GameRecord> records, std::size_t support_size,
                                                    std::size_t query_size);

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
      "引数": { "config": "適応と予算の設定。既定値は暫定 preset（#558）" },
      "エラー": { "std::invalid_argument": "validate_config が拒否した設定（NaN、無限大、負の学習率または L2 係数）" }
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
