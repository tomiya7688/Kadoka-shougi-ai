#pragma once

/*
{
  "責務": "古典SSS*（Stockman 1979）の LIVE/SOLVED 展開規則を、木の抽象境界の上で実行する純粋アルゴリズムを提供する",
  "依存": ["標準ライブラリのみ"]
}
*/

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

namespace kadoka::pure_ssstar {

// 木の節を指す不透明な識別子。意味は木の実装（SsstarTree）が決める。
using NodeId = std::uint64_t;

// 既定のノード展開上限（葉の評価を含む）。
inline constexpr std::uint64_t kDefaultNodeLimit = 1000000; // 仮の値（#483）

// 既定の保持ノード数上限（メモリ上限の代わり）。
inline constexpr std::size_t kDefaultMaxArenaNodes = 1000000; // 仮の値（#483）

/*
{
  "責務": { "SsstarTree": "SSS*が読む木の境界。根・節の種別・葉の値・子の列挙を提供する" },
  "処理": [
    "root は根の識別子を返す",
    "is_max は根視点で最大化する節かを返す",
    "leaf_value は葉なら根視点の整数値、内部節なら空を返す",
    "children は内部節の子を、着手の順に返す"
  ],
  "補足": [
    "葉の判定と値は呼び出しごとに同じ結果を返すこと（決定性）",
    "children は内部節に対してだけ呼ばれる"
  ]
}
*/
class SsstarTree {
  public:
    /*
    {
      "責務": { "~SsstarTree": "派生クラスを基底ポインタ経由で安全に破棄する" },
      "副作用": ["なし"],
      "エラー": ["なし"]
    }
    */
    virtual ~SsstarTree() = default;

    /*
    {
      "責務": { "root": "探索の根の節の識別子を返す" },
      "戻り値": { "根": "根の NodeId" },
      "副作用": ["なし"],
      "エラー": ["なし"]
    }
    */
    [[nodiscard]] virtual NodeId root() const = 0;

    /*
    {
      "責務": { "is_max": "節が根視点で最大化する節かを返す" },
      "引数": { "node": "調べる節" },
      "戻り値": { "最大化": "最大化する節なら true、最小化する節なら false" },
      "副作用": ["なし"],
      "エラー": ["なし"]
    }
    */
    [[nodiscard]] virtual bool is_max(NodeId node) const = 0;

    /*
    {
      "責務": { "leaf_value": "節が葉なら根視点の整数値を返す" },
      "引数": { "node": "調べる節" },
      "戻り値": { "値": "葉なら根視点の値、内部節なら空" },
      "処理": [
        "終局・千日手・深さ上限で葉かを判定する",
        "葉なら値を計算する"
      ],
      "副作用": ["評価結果を内部に保持してよい（結果は変えない）"],
      "エラー": ["なし"]
    }
    */
    [[nodiscard]] virtual std::optional<std::int32_t> leaf_value(NodeId node) = 0;

    /*
    {
      "責務": { "children": "内部節の子を着手の順に返す" },
      "引数": { "node": "内部節" },
      "戻り値": { "子": "子の識別子の列。空を返してはならない" },
      "処理": [
        "合法手を順に生成する",
        "各手の子節を作る"
      ],
      "副作用": ["子節の記録を内部に作る"],
      "エラー": ["なし"]
    }
    */
    [[nodiscard]] virtual std::vector<NodeId> children(NodeId node) = 0;
};

/*
{
  "責務": { "SsstarOptions": "SSS*の予算（ノード展開数・保持ノード数・締切）を保持する" },
  "フィールド": {
    "node_limit": "ノード展開（葉の評価を含む）の上限。1以上",
    "max_arena_nodes": "保持するノード数の上限。超える前にMemoryLimitで止める。1以上",
    "deadline": "締切。空なら時間制限なし。締切を過ぎると DeadlineReached で止める"
  },
  "補足": ["予算に達した時は未確定の値を返さず、呼び出し側が完了済みの結果へ戻る"]
}
*/
struct SsstarOptions {
    std::uint64_t node_limit = kDefaultNodeLimit;
    std::size_t max_arena_nodes = kDefaultMaxArenaNodes;
    std::optional<std::chrono::steady_clock::time_point> deadline{};
};

/*
{
  "責務": { "SsstarStatus": "SSS*が終了した理由を表す" },
  "補足": ["Completed 以外は根の値が確定していない"]
}
*/
enum class SsstarStatus : std::uint8_t {
    Completed,
    NodeLimit,
    MemoryLimit,
    DeadlineReached,
};

/*
{
  "責務": { "SsstarResult": "SSS*の結果（終了理由・根の値・上界・最善の子・消費量）を保持する" },
  "フィールド": {
    "status": "終了理由",
    "value": "根視点の確定値。Completed の時だけ有効",
    "upper_bound": "停止時点の根視点の上界（根の真の値はこれ以下）。Completed の時は value と同じ。停止時は、停止の直前に取り出した項目の見込み値（OPEN に残る項目はこれ以下）",
    "best_child": "根の最善の子。根が最大化節で Completed の時だけ値がある",
    "expansions": "ノード展開の回数",
    "arena_nodes": "作った節の数",
    "max_open_size": "OPEN（優先キュー）の最大の大きさ"
  },
  "補足": [
    "停止時の上界は、展開を重ねるほど増えない（SSS*は見込み値の大きい項目から取り出すため）",
    "下界は古典SSS*の規則に含まれないため記録しない（純粋手法に余分な方式を混ぜない、#483 の v3 契約）"
  ]
}
*/
struct SsstarResult {
    SsstarStatus status = SsstarStatus::Completed;
    std::int32_t value = 0;
    std::optional<std::int32_t> upper_bound{};
    std::optional<NodeId> best_child{};
    std::uint64_t expansions = 0;
    std::size_t arena_nodes = 0;
    std::size_t max_open_size = 0;
};

/*
{
  "責務": { "run_ssstar": "木の根の値をSSS*のLIVE/SOLVED展開で求め、根の最善の子を返す" },
  "引数": {
    "tree": "探索する木（呼び出し中に寿命が尽きないこと）",
    "options": "予算と締切"
  },
  "戻り値": { "result": "終了理由・根の値・最善の子・消費量" },
  "処理": [
    "予算の値を検証する",
    "根を (LIVE, 正の無限大) として優先キューに入れる",
    "優先キューから最大の見込み値の項目を取り出す",
    "LIVE は葉の評価または子の展開を、SOLVED は親への伝播を行う",
    "根が SOLVED になったら値を返す"
  ],
  "副作用": ["木に子節の記録を作る（tree の内部状態が変わる）"],
  "エラー": [
    "node_limit または max_arena_nodes が 0 なら std::invalid_argument",
    "内部節に子が無い場合は std::logic_error"
  ]
}
*/
[[nodiscard]] SsstarResult run_ssstar(SsstarTree& tree, const SsstarOptions& options);

} // namespace kadoka::pure_ssstar
