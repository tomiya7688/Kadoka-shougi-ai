#pragma once

#include "kadoka/best/participant_registry.hpp"
#include "kadoka/decision_tree/decision_tree.hpp"
#include "kadoka/engine.hpp"

#include <atomic>
#include <cstdint>
#include <span>
#include <string>

namespace kadoka::shogi::decision_tree {

// Registry 上の識別子。Issue #476 の Registry ID として固定する
inline constexpr const char* kPureDecisionTreeId = "pure_decision_tree";

/*
{
  "責務": { "PureDecisionTreeConfig": "決定木個体の予算・乱数・評価の換算と、学習時の設定の記録を保持する" },
  "フィールド": {
    "seed": "候補手の評価順（同点の決め方）に使う乱数の種。同じ局面・予算・seed なら同じ手（暫定 preset、#476）",
    "default_node_limit": "node_limit が無いときの後継評価数の上限（暫定 preset、#476）",
    "score_scale_cp": "予測値 [-1, 1] を評価値 cp へ写す倍率（暫定 preset、#476）",
    "max_depth": "学習時に使った木の深さの上限。Registry の設定 hash に入れる（#476）",
    "min_samples_leaf": "学習時に使った葉の最小件数。Registry の設定 hash に入れる（#476）"
  },
  "補足": ["木の形は model_digest が決めるため、max_depth と min_samples_leaf は記録用である"]
}
*/
struct PureDecisionTreeConfig {
    std::uint64_t seed{1};
    std::uint64_t default_node_limit{1000}; // 仮の値（#476）
    std::int32_t score_scale_cp{1000}; // 仮の値（#476）
    int max_depth{8};
    int min_samples_leaf{32};
};

/*
{
  "責務": { "PureDecisionTreeEngine": "固定の回帰木で後継局面を 1 手先だけ評価し、最善の合法手を指す Core 向けの Engine" },
  "処理": [
    "根の終端判定が終端なら、指さずに理由を info へ書く",
    "合法手を Core で列挙し、先頭を fallback として最初から確保する",
    "候補手を seed で決まる順に並べ、後継局面ごとに終局・千日手（履歴がある時）を先に判定する",
    "終局や千日手で決まらない後継は木の予測値を符号反転して根の手番側の値にする",
    "node 上限か時間上限、中断要求で止め、評価を終えた手のうち最善の手を返す"
  ],
  "フィールド": {
    "model_": "学習済みの固定の木（対局中に変えない）",
    "config_": "予算・乱数・換算の設定",
    "cancel_": "中断要求の旗（別スレッドから立てられる）"
  },
  "補足": [
    "合法手と終局・千日手は Core の判定だけを使い、独自の合法手生成をしない",
    "評価値は手番側の視点。後継の予測値 y（後継の手番視点）は -y に換算する",
    "depth_limit は使わない。1 手先の評価だけを行う（#476）"
  ]
}
*/
class PureDecisionTreeEngine final : public Engine {
  public:
    using Engine::search;

    /*
    {
      "責務": { "PureDecisionTreeEngine": "学習済みの木と設定を受けて Engine を作る" },
      "引数": {
        "model": "学習済みの木（特徴数は kFeatureCount と一致すること）",
        "config": "予算・乱数・換算の設定"
      },
      "エラー": { "std::invalid_argument": "木が空、特徴数が違う、または score_scale_cp が 0 以下" }
    }
    */
    explicit PureDecisionTreeEngine(DecisionTree model, PureDecisionTreeConfig config = {});

    /*
    {
      "責務": { "name": "Registry ID と同じ個体名を返す" },
      "戻り値": { "name": "pure_decision_tree" }
    }
    */
    [[nodiscard]] std::string name() const override;

    /*
    {
      "責務": { "search": "固定の木で後継を評価し、最善の合法手を返す（履歴なし）" },
      "引数": {
        "position": "探索対象の局面",
        "limits": "node_limit は評価する後継数の上限、time_limit は時間上限。depth_limit は使わない"
      },
      "戻り値": { "result": "best_move は合法手。nodes は評価した後継数。score_cp は手番側の評価値。info は停止理由" }
    }
    */
    [[nodiscard]] SearchResult search(const Position& position, const SearchLimits& limits) override;

    /*
    {
      "責務": { "history_aware": "履歴つき探索を実装しているため true を返す" },
      "戻り値": { "aware": "true" }
    }
    */
    [[nodiscard]] bool history_aware() const override;

    /*
    {
      "責務": { "search": "履歴つきの探索要求を処理する。後継の千日手判定に実対局の履歴を使う" },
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
      "処理": [
        "根の終端と合法手を確かめ、先頭を fallback にする",
        "seed で候補の順を決め、各後継を終局・千日手・木の予測の順に評価する",
        "node・時間・中断の上限に達したら、それまでの最善を返す"
      ],
      "引数": {
        "position": "探索対象の局面",
        "limits": "探索の上限",
        "history": "局面履歴。末尾は position と一致する"
      },
      "戻り値": { "result": "探索結果" }
    }
    */
    [[nodiscard]] SearchResult search_with_history(const Position& position, const SearchLimits& limits,
                                                   std::span<const Position> history);

    DecisionTree model_;
    PureDecisionTreeConfig config_;
    std::atomic<bool> cancel_{false};
};

/*
{
  "責務": { "make_pure_decision_tree_participant": "学習済みの木と設定から Registry の競技個体を作る" },
  "処理": [
    "family と model_id に Registry ID を入れ、種別 classical・層 raw にする",
    "木の保存テキストの FNV-1a 64 bit ダイジェストと、特徴の schema・設定を search_config_hash に入れる",
    "orchestrator と時間設定の hash を作り、個体 ID を生成する"
  ],
  "引数": {
    "model": "学習済みの木",
    "config": "個体の予算・乱数・換算・学習設定"
  },
  "戻り値": { "participant": "設定 hash と ID を設定した個体" }
}
*/
[[nodiscard]] best::Participant make_pure_decision_tree_participant(const DecisionTree& model,
                                                                    const PureDecisionTreeConfig& config = {});

/*
{
  "責務": { "register_pure_decision_tree_participant": "個体を作って共通 ParticipantRegistry へ登録する" },
  "引数": {
    "registry": "登録先の共通 Registry",
    "model": "学習済みの木",
    "config": "個体の設定"
  },
  "戻り値": { "participant": "登録した個体" },
  "副作用": { "registry": "個体が追加される" },
  "エラー": { "std::invalid_argument": "同じ ID が登録済み、または個体が不正" }
}
*/
best::Participant register_pure_decision_tree_participant(best::ParticipantRegistry& registry,
                                                          const DecisionTree& model,
                                                          const PureDecisionTreeConfig& config = {});

} // namespace kadoka::shogi::decision_tree
