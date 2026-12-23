#pragma once

/*
{
  "責務": "運命の案内人（#387）の純粋部分を提供する。相手の望ましい未来を表す因果グラフを検査し、前提条件ごとの危険度と共通依存を数値で求め、候補手の前提破壊の得点から安全な候補を選ぶ",
  "依存": ["標準ライブラリのみ。局面・合法手・探索には依存しない"],
  "未接続": [
    "FutureEventDetector と PrerequisiteExtractor（局面と合法手が必要なため Core 接続として #387 の後続で作る）",
    "探索結果（SearchEvidence）から FateGraph を作る入口（#387）",
    "TurnContext への1手1回の共有、Registry 登録、GUI 表示（#387）"
  ],
  "補足": ["square と piece は Core 接続で節に加える（#387）。この版の節は数値と役割だけを持つ"]
}
*/

#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

namespace kadoka::fate {

/* 0で割ることを避けるための小さな値。#387 の暫定値で、実測後に定義する */
inline constexpr double kCriticalityEpsilon = 1e-9;

/* 公式AIの既定の強さの床（センチポーン）。候補の基本評価がこの幅以内の候補だけを残す。#387 の暫定値 */
inline constexpr int kDefaultStrengthFloorCp = 50;

/*
{
  "責務": { "NodeRole": "因果グラフの節の役割を表す" },
  "値": {
    "FutureEvent": "相手が狙う望ましい未来（目標）。因果を逆向きに辿る起点",
    "Prerequisite": "未来の成立に必要な前提条件。壊す対象になり得る"
  }
}
*/
enum class NodeRole : std::uint8_t {
    FutureEvent,
    Prerequisite,
};

/*
{
  "責務": { "FateNodeType": "前提条件の種類（v0 の 7 種）を表す" },
  "値": {
    "SquareControl": "必要な升の支配",
    "PiecePresence": "必要な駒の存在",
    "PieceAbsence": "必要な駒の不在（邪魔な駒が消えること）",
    "OpenLine": "必要な筋・線の開通",
    "MaterialResource": "必要な駒の資源（駒数・駒種）",
    "PromotionAccess": "必要な成りの到達",
    "KingEscapeRemoved": "相手玉の逃げ道の消失"
  }
}
*/
enum class FateNodeType : std::uint8_t {
    SquareControl,
    PiecePresence,
    PieceAbsence,
    OpenLine,
    MaterialResource,
    PromotionAccess,
    KingEscapeRemoved,
};

/*
{
  "責務": { "FateNode": "因果グラフの1節（未来の目標または前提条件）を保持する" },
  "フィールド": {
    "role": "節の役割。未来の目標か前提条件か",
    "type": "前提条件の種類。未来の目標では無視する",
    "necessity": "その未来に必要な度合い。0以上1以下",
    "damage": "未来が成立した時の危険さ。0以上で有限",
    "confidence": "因果推測の確からしさ。0以上1以下",
    "destroy_cost": "今こちらがこの前提を壊す費用。0以上で有限",
    "proven": "証明済みの条件なら true。false は推測（相関を因果と確定しない）"
  },
  "補足": ["既定値は未設定の空値。検証は FateGraph の検査で行う"]
}
*/
struct FateNode {
    NodeRole role = NodeRole::Prerequisite;
    FateNodeType type = FateNodeType::SquareControl;
    double necessity = 0.0;
    double damage = 0.0;
    double confidence = 0.0;
    double destroy_cost = 0.0;
    bool proven = false;
};

/*
{
  "責務": { "FateEdge": "前提から結果への依存辺（前提が成り立たないと結果が成立しにくい関係）を保持する" },
  "フィールド": {
    "prerequisite": "前提の節番号。役割は Prerequisite であること",
    "consequence": "結果の節番号。未来の目標か、別の前提",
    "dependency_strength": "依存の強さ。0以上1以下",
    "proven": "証明済みの依存なら true。false は推測"
  }
}
*/
struct FateEdge {
    std::size_t prerequisite = 0;
    std::size_t consequence = 0;
    double dependency_strength = 0.0;
    bool proven = false;
};

/*
{
  "責務": { "FateGraph": "相手の未来と前提条件の依存グラフ（DAG）を保持する" },
  "フィールド": {
    "nodes": "節の一覧。節番号は添字",
    "edges": "依存辺の一覧。循環を持たないこと"
  }
}
*/
struct FateGraph {
    std::vector<FateNode> nodes;
    std::vector<FateEdge> edges;
};

/*
{
  "責務": { "FateBudget": "1手あたりの探索量の上限を保持する" },
  "フィールド": {
    "max_root_candidates": "根の合法手で再評価する候補数の上限（v0 の既定 8）",
    "max_future_lines": "相手の有望な未来（PV・上位線）の数の上限（v0 の既定 4）",
    "max_fate_nodes": "FateGraph の節数の上限（v0 の既定 32）"
  },
  "補足": ["既定値は Issue #387 の v0 案をそのまま使う"]
}
*/
struct FateBudget {
    std::size_t max_root_candidates = 8;
    std::size_t max_future_lines = 4;
    std::size_t max_fate_nodes = 32;
};

/*
{
  "責務": { "CandidateFate": "根の候補1手の評価（基本評価と前提破壊の得点）を保持する" },
  "フィールド": {
    "base_score": "通常の評価値（センチポーン）。大きいほど良い",
    "fate_break_score": "その手による前提破壊の得点（FateBreakScore）。大きいほど多くの危険な未来を潰す"
  }
}
*/
struct CandidateFate {
    int base_score = 0;
    double fate_break_score = 0.0;
};

/*
{
  "責務": { "FateSelection": "前提破壊による候補選択の結果を保持する" },
  "フィールド": {
    "position": "選んだ候補の添字（入力の並び順）。候補が無い、または安全な候補が無い時は空",
    "eligible_count": "強さの床を通過して比較の対象になった候補数"
  }
}
*/
struct FateSelection {
    std::optional<std::size_t> position;
    std::size_t eligible_count = 0;
};

/*
{
  "責務": "前提条件Pの危険度（Criticality）を求める。必要度・危険度・共通依存・確からしさの積を、壊す費用で割る",
  "引数": {
    "necessity": "その未来に必要な度合い。0以上1以下",
    "damage": "成立した場合の危険さ。0以上で有限",
    "shared_dependency": "同じ前提へ依存する未来の数。0以上で有限",
    "confidence": "因果推測の確からしさ。0以上1以下",
    "destroy_cost": "今こちらが前提を壊す費用。0以上で有限"
  },
  "戻り値": { "criticality": "危険度。0以上で有限" },
  "処理": ["Necessity * FutureDamage * SharedDependency * Confidence / (DestroyCost + epsilon) を計算する"],
  "エラー": "引数が範囲外、または有限でない時は std::invalid_argument を送出する",
  "補足": ["epsilon は kCriticalityEpsilon（#387 の暫定値）"]
}
*/
double criticality(double necessity, double damage, double shared_dependency, double confidence, double destroy_cost);

/*
{
  "責務": "因果グラフが仕様を満たすかを検査する。節と辺の添字、値の範囲、辺の役割、循環の無さを確かめる",
  "引数": { "graph": "検査する因果グラフ" },
  "戻り値": "なし",
  "処理": [
    "辺の前提と結果が節の範囲内で、前提は自己参照せず役割が Prerequisite であることを確かめる",
    "節の必要度・確からしさ・依存の強さは 0 以上 1 以下、危険度と費用は 0 以上で有限であることを確かめる",
    "Kahn の方法で循環が無いことを確かめる"
  ],
  "エラー": "仕様に反する時は std::invalid_argument を送出する"
}
*/
void validate_graph(const FateGraph& graph);

/*
{
  "責務": "因果グラフが探索量の上限に収まるかを検査する",
  "引数": {
    "graph": "検査する因果グラフ",
    "budget": "探索量の上限"
  },
  "戻り値": "なし",
  "処理": ["節数が max_fate_nodes 以下であることと、未来の目標数が max_future_lines 以下であることを確かめる"],
  "エラー": "上限を超える時は std::invalid_argument を送出する"
}
*/
void check_budget(const FateGraph& graph, const FateBudget& budget);

/*
{
  "責務": "各節について、前提から辿って到達できる未来の目標の数（SharedDependency）を求める",
  "引数": { "graph": "検査済みの因果グラフ" },
  "戻り値": { "counts": "節番号と同じ添字の件数。前提でない節は 0" },
  "処理": ["各前提から辺を順に辿り、到達した未来の目標を重複なく数える。推測の辺も数える"],
  "エラー": "グラフが仕様に反する時は validate_graph と同じ例外を送出する"
}
*/
std::vector<std::size_t> shared_dependency_counts(const FateGraph& graph);

/*
{
  "責務": "各節の危険度（Criticality）を求める。前提でない節は 0 とする",
  "引数": { "graph": "因果グラフ（検査は本関数の中で行う）" },
  "戻り値": { "scores": "節番号と同じ添字の危険度" },
  "処理": ["validate_graph で検査し、共通依存の件数を求めてから各前提の危険度を計算する"],
  "エラー": "グラフが仕様に反する時は std::invalid_argument を送出する"
}
*/
std::vector<double> criticality_scores(const FateGraph& graph);

/*
{
  "責務": "候補手による前提破壊の得点（FateBreakScore）を求める。候補手を指した後の因果グラフとの危険度の差を、全ての前提について合計する",
  "引数": {
    "before": "候補手を指す前の因果グラフ",
    "after": "候補手を指した後の因果グラフ。節番号と役割は before と同じであること"
  },
  "戻り値": { "score": "前提破壊の得点。正なら危険が減り、負なら危険が増えた" },
  "処理": ["両方の危険度を求め、前提の節ごとに before - after を合計する"],
  "エラー": "節数や役割が一致しない時、またはグラフが仕様に反する時は std::invalid_argument を送出する",
  "補足": ["候補手後の因果グラフは Core 接続（#387）で作る。本関数はその差の集計だけを担う"]
}
*/
double fate_break_score(const FateGraph& before, const FateGraph& after);

/*
{
  "責務": "候補から、強さの床を満たす中で前提破壊の得点が最大の手を選ぶ",
  "引数": {
    "candidates": "根の候補の評価の一覧（入力の並び順が添字になる）",
    "strength_floor_cp": "基本評価の床の幅（センチポーン）。最良の基本評価からこの幅以内の候補だけを残す。空なら床を外す（PURE_FATE_BREAK 相当）"
  },
  "戻り値": { "selection": "選んだ添字と、比較の対象になった候補数" },
  "処理": [
    "候補が無ければ空の結果を返す",
    "床があれば、最良の基本評価から床の幅以内の候補だけを安全候補にする",
    "安全候補の中で前提破壊の得点が最大の候補を選ぶ。同点は添字の小さい候補を選ぶ"
  ],
  "エラー": "床が負、または得点が有限でない時は std::invalid_argument を送出する"
}
*/
FateSelection select_fate_break(const std::vector<CandidateFate>& candidates, std::optional<int> strength_floor_cp);

} /* namespace kadoka::fate */
