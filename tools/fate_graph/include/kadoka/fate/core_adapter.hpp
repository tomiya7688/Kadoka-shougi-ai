#pragma once

/*
{
  "責務": { "core_adapter": "Core の盤面・合法手から、相手の未来事象・前提グラフ・壊す費用・候補手後の前提の状態を作る" },
  "依存": ["kadoka_shogi_core", "kadoka_shogi_alpha_beta（基礎評価）", "kadoka_shogi_fate_graph"],
  "補足": [
    "相手の筋は外部の探索 PV を渡せる。渡さない場合は collect_threat_lines が「こちらが手を抜いた場合の相手の1手と2手」を作る",
    "因果は証明せず、辺はすべて Unproven とする"
  ]
}
*/

#include "kadoka/fate/fate_graph.hpp"
#include "kadoka/position.hpp"
#include "kadoka/types.hpp"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace kadoka::fate {

// { "責務": { "kEventDetectorVersion": "未来事象検出の版。キャッシュの鍵に含める" } }
inline constexpr std::uint32_t kEventDetectorVersion = 1;
// { "責務": { "kExtractorVersion": "前提抽出の版。キャッシュの鍵に含める" } }
inline constexpr std::uint32_t kExtractorVersion = 1;

/*
{
  "責務": { "ThreatStep": "相手の筋の1手を表す" },
  "フィールド": { "mover": "指す側", "move": "指し手" }
}
*/
struct ThreatStep {
    shogi::Color mover{shogi::Color::Black};
    shogi::Move move{};
};

// { "責務": { "ThreatLine": "先頭から順に指す相手の筋（探索の PV も同じ形で渡せる）" } }
using ThreatLine = std::vector<ThreatStep>;

/*
{
  "責務": { "FutureEvent": "筋の最後の手で成立する相手の未来事象を表す" },
  "フィールド": {
    "type": "事象の種類",
    "square": "事象が起きるマス（玉の逃げ道の除去は自玉のマス）",
    "damage": "危険の大きさ（歩を1とする固定表。#387 実測まで仮の値）"
  }
}
*/
struct FutureEvent {
    FutureEventType type{FutureEventType::MateAttack};
    shogi::Square square{};
    double damage{0.0};
};

/*
{
  "責務": { "PrerequisiteKey": "前提1件を盤面上で識別する" },
  "フィールド": {
    "type": "前提の種類",
    "square": "対象のマス（持ち駒は無効なマス）",
    "piece": "対象の駒種（無ければ None）",
    "owner": "駒の持ち主",
    "at_root": "現在の局面で既に成立しているか（false は相手の先行手で作られる条件）"
  }
}
*/
struct PrerequisiteKey {
    FateNodeType type{FateNodeType::SquareControl};
    shogi::Square square{};
    shogi::PieceType piece{shogi::PieceType::None};
    shogi::Color owner{shogi::Color::Black};
    bool at_root{true};
    friend bool operator==(const PrerequisiteKey&, const PrerequisiteKey&) = default;
};

/*
{
  "責務": { "FateGoalRoute": "グラフの未来1件に対応する事象と、到達する筋の一覧を保持する" },
  "フィールド": { "event": "未来事象", "routes": "最短手数で事象に到達する筋" }
}
*/
struct FateGoalRoute {
    FutureEvent event{};
    std::vector<ThreatLine> routes;
};

/*
{
  "責務": { "FateAnalysis": "1手につき一度作り、候補手の間で共有する解析結果" },
  "フィールド": {
    "graph": "前提グラフ（DestroyCost 設定済み）",
    "goals": "graph.goals と同じ順の未来と筋",
    "keys": "前提ノード（id は添字）の識別情報。未来の根は at_root=false で piece=None",
    "moves": "こちらの合法手",
    "candidates": "moves と同じ順の基礎評価と前提への影響",
    "alive": "alive[手][未来] は候補手の後も事象に到達できるか",
    "cancelled": "取消で打ち切ったか"
  }
}
*/
struct FateAnalysis {
    FateGraph graph;
    std::vector<FateGoalRoute> goals;
    std::vector<PrerequisiteKey> keys;
    std::vector<shogi::Move> moves;
    std::vector<CandidateMove> candidates;
    std::vector<std::vector<bool>> alive;
    bool cancelled{false};
};

/*
{
  "責務": { "FateAnalysisConfig": "解析の予算と版を表す" },
  "フィールド": {
    "top_k": "グラフに載せる未来の上限（危険の大きい順）",
    "max_fate_nodes": "ノード（未来の根を含む）の上限",
    "max_routes": "未来1件につき調べる筋の上限（合法手生成順。超える分は必要度と到達確認に使わない）",
    "top_n": "壊し具合を調べる基礎評価の上位手の数（0 は全手。範囲外の手は前提を変えないとみなす）",
    "base_depth": "基礎評価の探索の深さ（着手後の局面から）",
    "base_node_limit": "基礎評価の探索の節点上限（候補1手ごと）"
  },
  "補足": ["既定値は #387 の提案値と軽い探索。実測まで仮の値（#387）"]
}
*/
struct FateAnalysisConfig {
    std::size_t top_k{4};                // #387 提案値 K <= 4
    std::size_t max_fate_nodes{32};      // #387 提案値
    std::size_t max_routes{16};          // #387 仮の値
    std::size_t top_n{0};                // decide_fate_move は selection.top_n を使う
    int base_depth{1};                   // #387 仮の値
    std::int64_t base_node_limit{20000}; // #387 仮の値
};

/*
{
  "責務": { "detect_future_events": "相手の1手で成立する v0 の8種の未来事象を検出する" },
  "引数": { "before": "相手の手番の局面", "move": "相手の合法手" },
  "戻り値": ["種類の順に並んだ事象の一覧"],
  "副作用": "なし"
}
*/
[[nodiscard]] std::vector<FutureEvent> detect_future_events(const shogi::Position& before, const shogi::Move& move);

/*
{
  "責務": { "collect_threat_lines": "こちらが手を抜いた場合に事象へ届く相手の1手と2手の筋を集める" },
  "処理": [
    "1: 手番を相手へ渡した局面を作る（自玉に王手がある場合は空を返す）",
    "2: 相手の1手と、続けて指す2手目を列挙し、事象が起きる筋を残す",
    "3: 着地した駒を取られるだけの筋（相手の悪手が前提の未来）は捨てる"
  ],
  "引数": {
    "position": "こちらの手番の局面",
    "cancelled": "true を返せば打ち切る（空でよい）",
    "max_routes": "事象の種類・マス・手数ごとに残す筋の上限（#387 仮の値 16）"
  },
  "戻り値": ["筋の一覧（合法手生成順で決定的）"]
}
*/
[[nodiscard]] std::vector<ThreatLine> collect_threat_lines(const shogi::Position& position,
                                                           const std::function<bool()>& cancelled = {},
                                                           std::size_t max_routes = 16); // #387 仮の値

/*
{
  "責務": { "analyze_fate": "相手の筋から前提グラフを作り、各合法手の壊し具合・費用・基礎評価を求める" },
  "処理": [
    "1: 筋を再生して事象ごとにまとめ、最短手数の筋だけを残す",
    "2: 危険の大きい順に top_k 件と max_fate_nodes の範囲でグラフへ載せる",
    "3: 必要度は、その事象へ届く筋のうち前提を使う割合とする（代替経路があるほど低い）",
    "4: 合法手ごとに着手後の局面で前提の成立と筋の到達を確かめ、壊す費用を最小の露出で決める"
  ],
  "引数": {
    "position": "こちらの手番の局面",
    "lines": "相手の筋",
    "config": "予算",
    "cancelled": "true を返せば打ち切る"
  },
  "戻り値": { "解析": "FateAnalysis" },
  "エラー": { "std::invalid_argument": "top_k・max_fate_nodes・max_routes が0、または base_depth が1未満" }
}
*/
[[nodiscard]] FateAnalysis analyze_fate(const shogi::Position& position, const std::vector<ThreatLine>& lines,
                                        const FateAnalysisConfig& config, const std::function<bool()>& cancelled = {});

} // namespace kadoka::fate
