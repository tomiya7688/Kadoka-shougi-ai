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
