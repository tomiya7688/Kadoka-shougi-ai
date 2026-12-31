#pragma once

// たつまき（Issue #337）の公式 Engine。候補手を強さ（αβ 探索）と かまいたち親和度で並べ、
// 強さの下限（safety floor）を下回る手を拒否する。合法手・終局・千日手は Core だけを使う。

#include "kadoka/engine.hpp"
#include "kadoka/tatsumaki/branch_policy.hpp"
#include "kadoka/tatsumaki/territory.hpp"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <vector>

namespace kadoka::shogi::tatsumaki {

/*
{
  "責務": { "TatsumakiConfig": "たつまき個体の探索予算・加点・安全下限・Territory 判定の設定を保持する" },
  "フィールド": {
    "search_depth": "候補手ごとの αβ 探索の深さ（#337 暫定）",
    "node_budget": "候補手1つあたりの αβ のノード上限（#337 暫定）",
    "affinity_weight_cp": "親和度 K に掛ける加点の係数 λ（cp）（#337 暫定）",
    "affinity_bonus_cap_cp": "戦法の加点の上限（cp）。上限を超える親和度の加点はしない（#337 暫定）",
    "safety_floor_cp": "最善の強さからこの cp 以上低い手は拒否する（#337 暫定）",
    "recovery_bonus_cp": "RECOVERABLE の局面で親和度が上がる手へ与える復帰加点の係数（cp）（#337 暫定）",
    "recovery_bonus_cap_cp": "復帰加点の上限（cp）（#337 暫定）",
    "territory_enabled": "false なら親和度と復帰を使わず強さだけで選ぶ（同系統の generic 基準）",
    "model": "かまいたち形状の anchor",
    "thresholds": "Territory State の区切りと子孫の手数",
    "branch_policy": "学習済みの分岐方策。null なら使わない。領域から外れた後の局面でだけ使う",
    "branch_bonus_cp": "分岐方策の値 1.0 あたりの加点の上限（cp）（#337 暫定）"
  },
  "補足": ["既定値はすべて #337 の暫定値。学習で決める値ではなく、対局で測って調整する"]
}
*/
struct TatsumakiConfig {
    int search_depth{2};
    std::int64_t node_budget{20000};
    int affinity_weight_cp{200};
    int affinity_bonus_cap_cp{150};
    int safety_floor_cp{200};
    int recovery_bonus_cp{100};
    int recovery_bonus_cap_cp{100};
    bool territory_enabled{true};
    AffinityModel model{default_kamaitachi_anchors()};
    TerritoryThresholds thresholds{};
    std::shared_ptr<const BranchPolicy> branch_policy{};
    int branch_bonus_cp{80}; // #337 暫定
};

/*
{
  "責務": { "CandidateScore": "根の1手について、強さ・親和度・各加点・安全下限の判定結果を保持する" },
  "フィールド": {
    "move": "根の合法手",
    "strength_cp": "強さ（手番側の視点の cp）。詰みは alpha_beta::kMateScore、千日手の負けは -kMateScore",
    "evaluated": "αβ 探索で評価したか（時間切れ・中断で未評価なら静的評価）",
    "mate_win": "この手で Core が勝ちと判定したか（詰み、または千日手の反則負けの相手）",
    "affinity": "指した後の局面の親和度 K（手番側）",
    "affinity_bonus_cp": "親和度の加点（上限付き）",
    "recovery_bonus_cp": "復帰の加点（RECOVERABLE の時だけ）",
    "branch_bonus_cp": "学習済み分岐方策の加点（逸脱の後だけ）",
    "opening_score_cp": "OpeningScore = 強さ + 親和度の加点 + 復帰の加点 + 分岐の加点",
    "rejected": "安全下限を下回って拒否されたか"
  }
}
*/
struct CandidateScore {
    Move move{};
    int strength_cp{0};
    bool evaluated{false};
    bool mate_win{false};
    double affinity{0.0};
    int affinity_bonus_cp{0};
    int recovery_bonus_cp{0};
    int branch_bonus_cp{0};
    int opening_score_cp{0};
    bool rejected{false};
};

/*
{
  "責務": { "TatsumakiOutcome": "1 回の探索の結果、根の各手の内訳、Territory の判定、停止理由を保持する" },
  "フィールド": {
    "result": "Engine へ返す探索結果",
    "candidates": "根の合法手ごとの内訳。合法手の列挙順と一致する",
    "trace": "根局面の Territory 判定",
    "stop": "停止理由（completed・time_limit・cancel・mate_found・no_legal_moves のいずれか）"
  }
}
*/
struct TatsumakiOutcome {
    SearchResult result{};
    std::vector<CandidateScore> candidates{};
    TerritoryTrace trace{};
    std::string stop{};
};

/*
{
  "責務": { "choose_candidate": "候補手の強さから安全下限を適用し、OpeningScore が最大の手を選ぶ" },
  "処理": [
    "詰みで勝つ手があれば、列挙順で最初のその手を選ぶ（詰み回避・詰み優先）",
    "最善の強さから safety_floor_cp を超えて低い手を rejected にする",
    "opening_score_cp = strength + affinity_bonus + recovery_bonus + branch_bonus を設定する",
    "rejected でない手の中で opening_score が最大の手（同点は先頭）を返す"
  ],
  "引数": {
    "candidates": "候補手の内訳。加点は呼び出し側が設定済みであること（更新される）",
    "safety_floor_cp": "安全下限（cp）。0 以上"
  },
  "戻り値": { "index": "選んだ手の添字" },
  "副作用": { "candidates": "rejected と opening_score_cp を書き換える" },
  "エラー": { "std::invalid_argument": "候補が空、または安全下限が負" }
}
*/
[[nodiscard]] std::size_t choose_candidate(std::vector<CandidateScore>& candidates, int safety_floor_cp);

/*
{
  "責務": { "run_tatsumaki": "根の合法手を強さと親和度で評価し、安全下限の内で OpeningScore が最大の手を選ぶ探索本体" },
  "処理": [
    "履歴の末尾と局面の一致、設定の範囲を検証する",
    "合法手が無ければ指さずに終える（no_legal_moves）",
    "根の Territory を履歴から判定する",
    "各合法手について、Core の終端判定と千日手判定を行い、勝ちの詰みなら mate_found として即決する",
    "それ以外は αβ 探索（静的な駒価値）で強さを求め、制限時間・中断を確かめながら進める",
    "未評価の手は静的な駒価値を強さとして使い、合法手を必ず1つ返す",
    "親和度の加点（上限付き）と、RECOVERABLE の時の復帰加点を設定して choose_candidate で選ぶ"
  ],
  "引数": {
    "position": "探索対象の局面",
    "history": "実対局の履歴。末尾は position と一致すること",
    "limits": "time_limit は全体の時間上限、node_limit は全体のノード上限の目安、depth_limit は深さの上限",
    "config": "たつまきの設定",
    "cancel": "中断旗"
  },
  "戻り値": { "outcome": "探索結果と根手ごとの内訳と停止理由" },
  "副作用": { "なし": "局面・履歴は変更しない" },
  "エラー": { "std::invalid_argument": "履歴が空、末尾が局面と不一致、または設定が範囲外" }
}
*/
[[nodiscard]] TatsumakiOutcome run_tatsumaki(const Position& position, std::span<const Position> history,
                                             const SearchLimits& limits, const TatsumakiConfig& config,
                                             const std::atomic<bool>& cancel);

/*
{
  "責務": { "TatsumakiEngine": "かまいたちの親和度を安全下限の内で加えて指す、たつまき公式 Engine" },
  "処理": [
    "run_tatsumaki に委譲する",
    "履歴つき探索を実装し、千日手と Territory の判定に実対局の履歴を使う",
    "中断要求は各候補の前に確かめ、立っていれば未評価の手を静的評価で返す"
  ],
  "フィールド": { "config_": "たつまきの設定", "cancel_": "中断要求の旗（別スレッドから立てられる）" },
  "補足": ["探索中の状態は呼び出しごとに作り直すため、同じ入力なら同じ結果になる"]
}
*/
class TatsumakiEngine final : public Engine {
  public:
    /*
    {
      "責務": { "TatsumakiEngine": "設定を受けて Engine を作る" },
      "引数": { "config": "たつまきの設定。既定値は #337 の暫定 preset" },
      "エラー": { "std::invalid_argument": "設定が範囲外" }
    }
    */
    explicit TatsumakiEngine(TatsumakiConfig config = {});

    /*
    {
      "責務": { "name": "Registry ID と同じ個体名を返す" },
      "戻り値": { "name": "tatsumaki" }
    }
    */
    [[nodiscard]] std::string name() const override;

    /*
    {
      "責務": { "search": "履歴なしの探索。局面だけを履歴とみなして run_tatsumaki へ渡す" },
      "引数": { "position": "探索対象の局面", "limits": "探索の上限" },
      "戻り値": { "result": "探索結果。info に停止理由と親和度を書く" }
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
      "責務": { "search": "履歴つきの探索要求を処理する。Territory の判定と千日手に実対局の履歴を渡す" },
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
    TatsumakiConfig config_;
    std::atomic<bool> cancel_{false};
};

} // namespace kadoka::shogi::tatsumaki
