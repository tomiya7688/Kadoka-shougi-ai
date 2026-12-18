#pragma once

/* {
  "責務": { "つめるやつの探索契約": "予算（ノード・時間）・seed・version の入力と、着手・停止理由・探索 trace の出力を定める" },
  "依存": ["kadoka_shogi_core（合法手の生成・局面遷移・終局判定）"],
  "補足": [
    "詰み証明（#191）・必至（#192）・寄せ評価（#193）は、RootScorer として差し替える",
    "本ファイルは探索の入出力と根の候補走査だけを扱い、詰みの判定は含まない"
  ]
} */

#include "kadoka/position.hpp"
#include "kadoka/types.hpp"

#include <chrono>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace kadoka::tsumeru {

/* {
  "責務": { "kDefaultNodeLimit": "ノード上限の既定値を表す" },
  "補足": ["仮の値 #190（実測後に設定で決める。初期値は設定化する）"]
} */
inline constexpr std::uint64_t kDefaultNodeLimit = 100000; // 仮の値 #196（Engine の探索予算。既定は未測定）

/* {
  "責務": { "StopReason": "探索が止まった理由を表す" },
  "値": {
    "Found": "候補を1つ以上評価し、最善手を選んで完了した",
    "Terminal": "局面が終局（詰み・合法手なし）なので探索しなかった",
    "NoCandidate": "合法手はあったが、評価関数が1つも候補を返さなかった",
    "NodeBudgetExhausted": "ノード上限に達した。best_move は途中までの最善手",
    "TimeBudgetExhausted": "時間上限に達した。best_move は途中までの最善手",
    "Cancelled": "取消要求があった。best_move と best_score は空にする"
  }
} */
enum class StopReason : std::uint8_t {
    Found,
    Terminal,
    NoCandidate,
    NodeBudgetExhausted,
    TimeBudgetExhausted,
    Cancelled,
};

/* {
  "責務": { "TraceKind": "探索 trace の1件の種類を表す" },
  "値": {
    "Start": "探索を始めた",
    "Candidate": "根の合法手を1つ評価した（score あり）",
    "Skipped": "評価関数が候補から除外した（score なし）",
    "Stop": "探索を止めた（直前の理由は stop_reason に入る）"
  }
} */
enum class TraceKind : std::uint8_t {
    Start,
    Candidate,
    Skipped,
    Stop,
};

/* {
  "責務": { "TraceEvent": "探索 trace の1件（種類・対象の手・評価値・そのときのノード数）を保持する" },
  "フィールド": {
    "kind": "イベントの種類",
    "move": "対象の手。Start と Stop では空",
    "score": "評価値（根の手番側の視点）。評価されなかったものは空",
    "nodes": "イベント時点までに評価したノード数"
  }
} */
struct TraceEvent {
    TraceKind kind = TraceKind::Start;
    std::optional<shogi::Move> move{};
    std::optional<int> score{};
    std::uint64_t nodes = 0;
};

/* {
  "責務": { "Budget": "探索の予算（ノード上限と任意の時間上限）を保持する" },
  "フィールド": {
    "node_limit": "評価する根の手の数の上限（1以上。既定は kDefaultNodeLimit）",
    "time_limit": "時間上限（1ms以上。空なら時間制限なし）"
  }
} */
struct Budget {
    std::uint64_t node_limit = kDefaultNodeLimit;
    std::optional<std::chrono::milliseconds> time_limit{};
};

/* {
  "責務": { "SearchInput": "探索の入力（局面・予算・seed・version）をまとめる" },
  "フィールド": {
    "position": "探索する局面（値として保持する）",
    "budget": "予算",
    "seed": "同点解消に使う seed。同じ入力と seed なら同じ結果になる",
    "version": "AI の版の文字列。空は不可。結果へそのまま転記する"
  }
} */
struct SearchInput {
    shogi::Position position{};
    Budget budget{};
    std::uint64_t seed = 0;
    std::string version{};
};

/* {
  "責務": { "SearchOutput": "探索の出力（着手・評価値・停止理由・ノード数・入力の seed と version・trace）を保持する" },
  "フィールド": {
    "best_move": "最善手。Found では必ず入る。途中停止では途中までの最善手、Terminal・NoCandidate・Cancelled では空",
    "best_score": "best_move の評価値（根の手番側の視点）",
    "stop_reason": "探索が止まった理由",
    "nodes": "評価した根の手の数",
    "seed": "入力の seed",
    "version": "入力の version",
    "trace": "探索 trace（Start から Stop まで、評価順）"
  }
} */
struct SearchOutput {
    std::optional<shogi::Move> best_move{};
    std::optional<int> best_score{};
    StopReason stop_reason = StopReason::NoCandidate;
    std::uint64_t nodes = 0;
    std::uint64_t seed = 0;
    std::string version{};
    std::vector<TraceEvent> trace{};
};

/* {
  "責務": { "RootScorer": "根の1手を評価する差し替え可能な関数の型を表す" },
  "引数": {
    "root": "探索の根の局面（変更しない）",
    "move": "根の合法手",
    "after": "move を指した後の局面"
  },
  "戻り値": "根の手番側の視点の評価値。候補から除外するなら空",
  "補足": ["例外を投げない前提とする。投げた場合は呼び出し元へそのまま伝わる"]
} */
using RootScorer = std::function<std::optional<int>(const shogi::Position& root, const shogi::Move& move,
                                                    const shogi::Position& after)>;

/* {
  "責務": { "CancelCheck": "取消要求の有無を返す関数の型を表す" },
  "戻り値": "取消要求があれば true",
  "補足": ["空の関数なら取消は起きない"]
} */
using CancelCheck = std::function<bool()>;

/* {
  "責務": { "to_string(StopReason)": "停止理由の名前を返す" },
  "引数": { "reason": "停止理由" },
  "戻り値": { "name": "found・terminal・no_candidate・node_budget_exhausted・time_budget_exhausted・cancelled のいずれか" },
  "エラー": "定義外の値は unknown を返す"
} */
[[nodiscard]] std::string_view to_string(StopReason reason);

/* {
  "責務": { "to_string(TraceKind)": "trace の種類の名前を返す" },
  "引数": { "kind": "trace の種類" },
  "戻り値": { "name": "start・candidate・skipped・stop のいずれか" },
  "エラー": "定義外の値は unknown を返す"
} */
[[nodiscard]] std::string_view to_string(TraceKind kind);

/* {
  "責務": { "validate_input": "探索の入力が契約を満たすかを検査する" },
  "処理": [
    "version が空なら拒否する",
    "node_limit が 0 なら拒否する",
    "time_limit が指定され 1ms 未満なら拒否する"
  ],
  "引数": { "input": "検査する入力" },
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "上の条件のいずれかに当たる" }
} */
void validate_input(const SearchInput& input);

/* {
  "責務": { "search_root": "根の合法手を1つずつ評価し、予算・取消・同点解消を守って最善手と trace を返す" },
  "処理": [
    "入力を検査し、Start を trace に入れる",
    "局面が終局、または合法手が無ければ Terminal で止める",
    "各合法手について、取消・ノード上限・時間上限を順に確かめてから scorer で評価する",
    "評価値が最大の手を選ぶ。同点は seed と手の番号から決まる値の小さい方を選ぶ",
    "評価された候補が無ければ NoCandidate、あれば Found で止める"
  ],
  "引数": {
    "input": "探索の入力",
    "scorer": "根の1手を評価する関数（空は不可）",
    "cancelled": "取消要求を返す関数（空なら取消なし）"
  },
  "戻り値": { "output": "着手・評価値・停止理由・ノード数・seed・version・trace" },
  "副作用": "局面は変更しない。scorer と cancelled を呼ぶ",
  "エラー": {
    "std::invalid_argument": "入力の検査に失敗した、または scorer が空"
  },
  "補足": [
    "取消で止まった場合は途中の結果を捨てる",
    "予算切れでは途中までの最善手を返す。呼び出し元は stop_reason を見て扱いを決める（fallback は #196）"
  ]
} */
[[nodiscard]] SearchOutput search_root(const SearchInput& input, const RootScorer& scorer,
                                       const CancelCheck& cancelled = {});

} // namespace kadoka::tsumeru
