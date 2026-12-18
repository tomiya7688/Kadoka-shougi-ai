#pragma once

// {
//   責務: [雪の村の死神ユキムラ（Issue #305）の実戦探索。NNUE を葉の評価に使う反復深化の PVS αβ 探索（置換表・静止探索・aspiration・LMR・枝刈り・延長）を提供する],
//   依存: [kadoka_shogi_core（合法手・終局判定・履歴付き局面）] [yuki_nnue.hpp],
//   補足: [汎用の tools/alpha_beta には依存しない。詰み・千日手・合法性はコアの正本を使う。ユキムラ固有の時間制御（soft/hard・cancel・途中結果）を持つ]
// }

#include "kadoka/position.hpp"
#include "kadoka/yuki/yuki_nnue.hpp"

#include <atomic>
#include <cstdint>
#include <functional>
#include <optional>
#include <vector>

namespace kadoka::yuki {

// 詰みの基準点。詰み点は -kMateScore + 手数。
inline constexpr int kMateScore = 1000000;
// 探索の最大の手数（深さ + 静止探索 + 延長の余裕を含む）。
inline constexpr int kMaxPly = 160;

/*
{
  "責務": {
    "StopReason": "探索を止めた理由"
  },
  "補足": "Completed は max_depth まで完了、Terminal は根が終局、NoLegalMoves は合法手なし"
}
*/
enum class StopReason : std::uint8_t {
    Completed,
    SoftBudget,
    HardDeadline,
    NodeLimit,
    Cancelled,
    Terminal,
    NoLegalMoves,
    ForcedMove
};

/*
{
  "責務": {
    "stop_reason_name": "StopReason を固定の英字名にする"
  },
  "処理": [
    "StopReason を固定の英字名にする"
  ],
  "引数": {
    "reason": "理由"
  },
  "戻り値": {
    "値": "名前"
  }
}
*/
[[nodiscard]] const char* stop_reason_name(StopReason reason) noexcept;

/*
{
  "責務": {
    "TimeTier": "応答時間の帯"
  },
  "補足": "超短時間は1秒未満、通常は1〜10秒、長時間は10秒超（#305 の仮値）"
}
*/
enum class TimeTier : std::uint8_t { UltraShort, Normal, Long };

/*
{
  "責務": {
    "YukiOptions": "探索の構成。LMR・枝刈り・延長などを個別に A/B できるようにする"
  },
  "フィールド": {
    "tt_mb": "置換表のMB",
    "use_tt": "置換表",
    "pvs": "PVS",
    "aspiration": "aspiration window",
    "aspiration_window_cp": "初期の窓幅",
    "quiescence": "静止探索",
    "qsearch_max_ply": "静止探索の最大の深さ",
    "lmr": "後ろの手の深さ削減（零窓の探索を使うので pvs が有効なときだけ働く）",
    "null_move": "null move 枝刈り",
    "futility": "futility 枝刈り",
    "check_extension": "王手延長",
    "history_heuristic": "history と killer による手の並べ替え"
  }
}
*/
struct YukiOptions {
    int tt_mb{16};
    bool use_tt{true};
    bool pvs{true};
    bool aspiration{true};
    int aspiration_window_cp{40};
    bool quiescence{true};
    int qsearch_max_ply{8};
    bool lmr{true};
    bool null_move{false};
    bool futility{false};
    bool check_extension{false};
    bool history_heuristic{true};
};

/*
{
  "責務": {
    "tier_for_budget_ms": "予算（ミリ秒）から時間の帯を決める"
  },
  "処理": [
    "予算（ミリ秒）から時間の帯を決める"
  ],
  "引数": {
    "budget_ms": "1手の予算"
  },
  "戻り値": {
    "値": "TimeTier"
  }
}
*/
[[nodiscard]] TimeTier tier_for_budget_ms(std::int64_t budget_ms) noexcept;

/*
{
  "責務": {
    "options_for_tier": "時間の帯ごとの探索構成を返す（超短時間は安価な並べ替え+浅い探索、長時間は延長を加える）"
  },
  "処理": [
    "時間の帯ごとの探索構成を返す（超短時間は安価な並べ替え+浅い探索、長時間は延長を加える）"
  ],
  "引数": {
    "tier": "時間の帯"
  },
  "戻り値": {
    "値": "YukiOptions"
  }
}
*/
[[nodiscard]] YukiOptions options_for_tier(TimeTier tier) noexcept;

/*
{
  "責務": {
    "SearchLimits": "探索の上限と停止の制御"
  },
  "フィールド": {
    "max_depth": "反復深化の最大の深さ",
    "node_limit": "ノード数の上限",
    "soft_ms": "次の深さを始めない目安(空なら無し)",
    "hard_ms": "探索を打ち切る期限(空なら無し)",
    "cancel": "外部取消の旗(空なら無し)"
  }
}
*/
struct SearchLimits {
    int max_depth{64};
    std::uint64_t node_limit{UINT64_MAX};
    std::optional<std::int64_t> soft_ms{};
    std::optional<std::int64_t> hard_ms{};
    const std::atomic<bool>* cancel{nullptr};
};

/*
{
  "責務": {
    "IterationInfo": "深さ1つが完了するごとに通知する内容（anytime）"
  },
  "フィールド": {
    "depth": "完了した深さ",
    "score_cp": "評価値",
    "nodes": "累計ノード",
    "elapsed_ms": "経過",
    "pv": "読み筋"
  }
}
*/
struct IterationInfo {
    int depth{0};
    int score_cp{0};
    std::uint64_t nodes{0};
    std::int64_t elapsed_ms{0};
    std::vector<shogi::Move> pv{};
};

/*
{
  "責務": {
    "SearchResult": "探索の結果"
  },
  "フィールド": {
    "best_move": "最善手（終局・合法手なしでは空）",
    "score_cp": "手番側の視点の評価値",
    "depth_reached": "完了した深さ",
    "seldepth": "到達した最大の手数",
    "nodes": "全ノード",
    "qnodes": "静止探索のノード",
    "tt_hits": "置換表の利用回数",
    "elapsed_ms": "経過",
    "pv": "読み筋",
    "stop": "停止理由",
    "partial_used": "未完了の深さの途中結果を使ったか",
    "fallback": "探索が1手も完了せず並べ替えの先頭手を返したか"
  }
}
*/
struct SearchResult {
    std::optional<shogi::Move> best_move{};
    int score_cp{0};
    int depth_reached{0};
    int seldepth{0};
    std::uint64_t nodes{0};
    std::uint64_t qnodes{0};
    std::uint64_t tt_hits{0};
    std::int64_t elapsed_ms{0};
    std::vector<shogi::Move> pv{};
    StopReason stop{StopReason::Completed};
    bool partial_used{false};
    bool fallback{false};
};

/*
{
  "責務": {
    "YukiSearch": "反復深化の PVS αβ 探索器。評価は NnueEvaluator の差分更新を使う"
  },
  "フィールド": {
    "evaluator_": "評価器（参照）",
    "options_": "探索構成"
  }
}
*/
class YukiSearch {
  public:
    /*
    {
      "責務": {
        "YukiSearch": "探索器を作る"
      },
      "処理": [
        "探索器を作る"
      ],
      "引数": {
        "evaluator": "評価器（探索器より長く生きること）",
        "options": "構成"
      },
      "戻り値": []
    }
    */
    YukiSearch(const NnueEvaluator& evaluator, YukiOptions options);
    ~YukiSearch();
    YukiSearch(const YukiSearch&) = delete;
    YukiSearch& operator=(const YukiSearch&) = delete;

    /*
    {
      "責務": {
        "clear": "置換表と履歴表を空にする"
      },
      "処理": [
        "置換表と履歴表を空にする"
      ],
      "引数": {},
      "戻り値": []
    }
    */
    void clear();

    /*
    {
      "責務": {
        "search": "履歴付きの局面から最善手を探す"
      },
      "処理": [
        "根が終局なら止める",
        "深さ1から順に探索する",
        "soft/hard/cancel/ノード上限で止める",
        "未完了の深さの確定済み改善手を採用する"
      ],
      "引数": {
        "history": "初期局面から現局面までの局面列（空不可）",
        "limits": "上限と停止の制御",
        "on_iteration": "深さごとの通知（空可）"
      },
      "戻り値": {
        "値": "SearchResult"
      },
      "エラー": {
        "search": "history が空なら std::invalid_argument"
      }
    }
    */
    [[nodiscard]] SearchResult search(const std::vector<shogi::Position>& history, const SearchLimits& limits,
                                      const std::function<void(const IterationInfo&)>& on_iteration = {});

  private:
    struct Impl;
    Impl* impl_;
};

} // namespace kadoka::yuki
