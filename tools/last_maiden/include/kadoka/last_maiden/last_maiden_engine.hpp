#pragma once

#include "kadoka/engine.hpp"
#include "kadoka/last_maiden/rarity_model.hpp"
#include "kadoka/last_maiden/selection.hpp"
#include "kadoka/terminal.hpp"

#include <atomic>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace kadoka::shogi::last_maiden {

// Registry 上の識別子。#350 の個体名として固定する（既定値 #350）
inline constexpr const char* kLastMaidenRegistryId = "last_maiden";

/*
{
  "責務": { "LastMaidenOptions": "最後の生娘の予算・preset・希少度の設定を保持する" },
  "フィールド": {
    "seed": "同点の決定に使う乱数の種（既定値 #350）",
    "preset": "希少性の強さ。既定は Rare（公式 default）",
    "reanalysis_depth": "再解析の固定深さ。相手は最善応手を想定する（anti-rarity exploiter、既定値 #350）",
    "default_node_limit": "node_limit が無い時の再解析ノード上限（既定値 #350）",
    "horizon_max_plies": "NoveltyHorizon と DownstreamNovelty の観測手数の上限（既定値 #350）",
    "rarity": "希少度の平滑化と閾値"
  },
  "補足": ["値はすべて既定値 preset（#350）。実測後に見直す"]
}
*/
struct LastMaidenOptions {
    std::uint64_t seed{1};
    Preset preset{Preset::Rare};
    unsigned reanalysis_depth{2};
    std::uint64_t default_node_limit{200000};
    unsigned horizon_max_plies{16};
    RarityConfig rarity{};
};

/*
{
  "責務": { "RootAnalysis": "根手1つの解析結果（着手と判定事実）を保持する" },
  "フィールド": {
    "move": "合法手",
    "candidate": "判定に使う事実（被覆状態を含む）",
    "classification": "分類（DEAD_END・GOLDEN_NOVELTY などの記録用）"
  }
}
*/
struct RootAnalysis {
    Move move{};
    Candidate candidate{};
    Classification classification{Classification::Common};
};

/*
{
  "責務": { "AnalysisRun": "根手の解析と予算の使用状況をまとめる" },
  "フィールド": {
    "roots": "根手の解析結果（合法手の順）",
    "nodes": "再解析で使ったノード数",
    "exhausted": "予算または中断で途中で打ち切ったか"
  }
}
*/
struct AnalysisRun {
    std::vector<RootAnalysis> roots;
    std::uint64_t nodes{0};
    bool exhausted{false};
};

/*
{
  "責務": { "validate_options": "設定の値が探索を成り立たせるかを確かめる" },
  "処理": [
    "reanalysis_depth が 1 未満なら拒否する",
    "default_node_limit が 1 未満なら拒否する",
    "horizon_max_plies が 1 未満なら拒否する",
    "prior_alpha が 0 以下なら拒否する"
  ],
  "引数": { "options": "設定" },
  "エラー": { "std::invalid_argument": "上の条件に当たる値がある" }
}
*/
void validate_options(const LastMaidenOptions& options);

/*
{
  "責務": { "LastMaidenEngine": "割当済み棋譜の頻度表から希少手を選ぶ、Core 向けの Engine" },
  "処理": [
    "合法手を Core で列挙し、各根手を再解析して評価値を求める（最善応手を想定した minimax）",
    "頻度表から希少度・被覆状態・未踏の子孫を推定する",
    "品質の床を通る手の中で勝率の許容幅に入り、希少度が最大の手を返す",
    "予算切れ・中断・評価の無い時は合法手の先頭（または評価の最大）を返す"
  ],
  "フィールド": {
    "options_": "設定",
    "table_": "割当データの頻度表（リーグ全件ではない）",
    "cancel_": "中断要求の旗（別スレッドから立てられる）"
  },
  "補足": [
    "合法手・終局・千日手は Core の判定だけを使う",
    "千日手は履歴つきの要求の根手についてだけ adjudicate_repetition で判定する（探索木の内部は未対応、#350）",
    "探索器は状態を残さない。記録（DEAD_END など）は呼び出し側の台帳へ渡す"
  ]
}
*/
class LastMaidenEngine final : public Engine {
  public:
    /*
    {
      "責務": { "LastMaidenEngine": "設定と頻度表を受けて Engine を作る" },
      "引数": {
        "options": "設定。既定値は既定値 preset（#350）",
        "table": "割当データの頻度表。空でもよい（全手が未観測の一様事前になる）"
      },
      "エラー": { "std::invalid_argument": "設定が不正（validate_options）、または table が空" }
    }
    */
    LastMaidenEngine(LastMaidenOptions options, std::shared_ptr<const FrequencyTable> table);

    /*
    {
      "責務": { "name": "Registry ID と同じ個体名を返す" },
      "戻り値": { "name": "last_maiden" }
    }
    */
    [[nodiscard]] std::string name() const override;

    /*
    {
      "責務": { "search": "希少手を選ぶ。最善の強さは落とさず、許容幅の中で最も珍しい手を指す" },
      "処理": ["根の終端判定が終端なら指さずに終える", "analyze で根手を解析し、select_rare_strong で選ぶ", "選べなければ評価の最大、無ければ合法手の先頭を返す"],
      "引数": {
        "position": "探索対象の局面",
        "limits": "time_limit は時間上限、node_limit は再解析ノード上限、depth_limit は使わない"
      },
      "戻り値": { "result": "best_move は合法手。nodes は使ったノード数。info は停止理由と分類" },
      "副作用": { "状態": "なし" }
    }
    */
    [[nodiscard]] SearchResult search(const Position& position, const SearchLimits& limits) override;

    using Engine::search;

    /*
    {
      "責務": { "history_aware": "千日手判定に履歴を使うため true を返す" },
      "戻り値": { "aware": "true" }
    }
    */
    [[nodiscard]] bool history_aware() const override;

    /*
    {
      "責務": { "search": "履歴つきの要求を処理する。根手の千日手を Core の adjudicate_repetition で判定する" },
      "処理": [
        "履歴の末尾が局面と一致するか確かめる",
        "各根手について、履歴に着手後の局面を足して千日手を判定する",
        "引き分けは評価 0、根の手番側の反則連続王手による負けは致命的損失として扱う"
      ],
      "引数": { "request": "局面・上限・履歴" },
      "戻り値": { "result": "探索結果" },
      "エラー": { "std::invalid_argument": "履歴が空、または末尾が局面と一致しない" }
    }
    */
    [[nodiscard]] SearchResult search(const SearchRequest& request) override;

    /*
    {
      "責務": { "analyze": "根手ごとの判定事実を予算内で求める（テストと search から使う）" },
      "処理": [
        "合法手を列挙し、各手の着手後局面を再解析する",
        "頻度表から rarity・被覆状態・未踏の子孫・相手応手の希少度を推定する",
        "予算が尽きた手は未評価として残す"
      ],
      "引数": { "position": "根局面", "limits": "予算", "history": "千日手判定用の履歴（空なら判定しない）" },
      "戻り値": { "run": "根手の解析結果（合法手の順）と予算の使用状況" },
      "副作用": { "状態": "なし" }
    }
    */
    [[nodiscard]] AnalysisRun analyze(const Position& position, const SearchLimits& limits,
                                      const std::vector<Position>& history) const;

    /*
    {
      "責務": { "request_cancel": "実行中または次の探索へ中断を要求する" },
      "副作用": { "cancel_": "true になる。clear_cancel まで探索は打ち切られる" }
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
      "責務": { "options": "設定を返す" },
      "戻り値": { "options": "設定の写し" }
    }
    */
    [[nodiscard]] const LastMaidenOptions& options() const noexcept;

    /*
    {
      "責務": { "table": "割当データの頻度表を返す" },
      "戻り値": { "table": "頻度表（読み取り専用）" }
    }
    */
    [[nodiscard]] const FrequencyTable& table() const noexcept;

  private:
    /*
    {
      "責務": { "search_with_history": "局面・上限・履歴から選択までを行う。両方の search から呼ばれる" },
      "引数": { "position": "根局面", "limits": "上限", "history": "千日手判定用の履歴（空なら判定しない）" },
      "戻り値": { "result": "探索結果" }
    }
    */
    [[nodiscard]] SearchResult search_with_history(const Position& position, const SearchLimits& limits,
                                                   const std::vector<Position>& history) const;

    LastMaidenOptions options_;
    std::shared_ptr<const FrequencyTable> table_;
    std::atomic<bool> cancel_{false};
};

} // namespace kadoka::shogi::last_maiden
