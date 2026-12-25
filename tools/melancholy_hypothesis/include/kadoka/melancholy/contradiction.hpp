#pragma once

/*
{
  "責務": "どこか物憂げな少女（#418）の矛盾地図（同時に成立しにくい仮説どうしの辺）と、競合仮説の多様性の検査を提供する",
  "依存": "hypothesis.hpp の HypothesisSet のみ。盤面・探索・Engine には依存しない"
}
*/

#include "kadoka/melancholy/hypothesis.hpp"

#include <cstddef>
#include <cstdint>
#include <vector>

namespace kadoka::melancholy {

/*
{
  "責務": { "ContradictionEdge": "同時に成立しにくい2つの仮説（#418）の間の辺を表す" },
  "フィールド": {
    "a": "辺の一端の仮説（#418）の識別子",
    "b": "辺の他端の仮説（#418）の識別子。a と異なる",
    "strength": "矛盾の強さ。(0,1] の値"
  }
}
*/
struct ContradictionEdge {
    std::uint32_t a = 0;
    std::uint32_t b = 0;
    double strength = 0.0;
};

/*
{
  "責務": { "TensionReport": "両方の信念が高い矛盾辺を、調査の候補として表す" },
  "フィールド": {
    "edge": "対象の矛盾辺",
    "joint_confidence": "両端の信念の小さい方。両方が閾値以上であることを示す"
  },
  "補足": ["原因（証拠の誤り・適用範囲の不一致・局面の遷移・本物の戦略的緊張）は、この報告では判定しない（#418）"]
}
*/
struct TensionReport {
    ContradictionEdge edge;
    double joint_confidence = 0.0;
};

/*
{
  "責務": { "ContradictionMap": "仮説（#418）どうしの矛盾辺を保持する。辺は無向で、同じ組は1度だけ置ける" },
  "処理": [
    "add で両端が仮説（#418）集合に存在し、強さが (0,1] で、同じ組が未登録かを検査する",
    "辺は登録順に保持し、仮説（#418）を削除しない"
  ],
  "補足": ["局面に依存する矛盾（適用範囲が重ならない時の扱い）は未実装。Issue #418 の未実装部分"]
}
*/
class ContradictionMap {
  public:
    /*
    {
      "責務": { "add": "仮説（#418）の組に矛盾辺を登録する" },
      "処理": [
        "a と b が同じなら拒否する",
        "a と b が集合に存在しなければ拒否する",
        "strength が (0,1] になければ拒否する",
        "無向として同じ組が既にあれば拒否する"
      ],
      "引数": {
        "set": "辺の端点を確かめる仮説（#418）集合",
        "a": "一端の識別子",
        "b": "他端の識別子",
        "strength": "矛盾の強さ"
      },
      "戻り値": { "ok": "登録できた時に true" },
      "副作用": ["辺を1つ追加する"]
    }
    */
    bool add(const HypothesisSet& set, std::uint32_t a, std::uint32_t b, double strength);

    /*
    {
      "責務": { "edges": "登録された全ての矛盾辺を読み取り専用で返す" },
      "戻り値": { "edges": "登録順の矛盾辺の列への参照" }
    }
    */
    const std::vector<ContradictionEdge>& edges() const;

  private:
    std::vector<ContradictionEdge> edges_;
};

/*
{
  "責務": { "find_high_tension": "両方が生存し、両方の信念が閾値以上の矛盾辺を調査候補として列挙する（#418 の矛盾仮説の検出）" },
  "処理": [
    "閾値が (0,1) の開区間に無ければ例外にする",
    "辺の両端が集合に存在し、両方が is_live であることを確かめる",
    "両方の信念が閾値以上なら、信念の小さい方を joint_confidence として報告する",
    "報告は辺の登録順に並べる"
  ],
  "引数": {
    "set": "仮説（#418）集合",
    "map": "矛盾地図",
    "confidence_threshold": "両端がこの値以上の時に高い緊張とみなす閾値。(0,1) の開区間"
  },
  "戻り値": { "reports": "調査候補の列。該当が無ければ空" },
  "エラー": { "std::invalid_argument": "confidence_threshold が (0,1) の開区間に無い" },
  "副作用": ["なし"]
}
*/
std::vector<TensionReport> find_high_tension(const HypothesisSet& set, const ContradictionMap& map,
                                             double confidence_threshold);

/*
{
  "責務": { "DiversityConfig": "競合仮説（#418）の多様性の下限の設定を保持する" },
  "フィールド": {
    "min_distinct_types": "生存仮説（#418）に必要な相異なる種類の数の下限。1 以上 5 以下（種類の総数）"
  },
  "補足": ["既定の2は初期値。#418 の HypothesisDiversity の閾値は実測後に決める"]
}
*/
struct DiversityConfig {
    std::size_t min_distinct_types = 2;
};

/*
{
  "責務": { "needs_alternatives": "生存仮説（#418）の種類が偏りすぎ、代替案の生成が必要かを判定する（単一仮説への早期の収束を防ぐ）" },
  "処理": [
    "設定の下限が 1 以上 5 以下でなければ例外にする",
    "生存仮説（#418）の相異なる種類の数を数える",
    "その数が下限未満なら代替案が必要とする。生存仮説（#418）が無い時も必要とする"
  ],
  "引数": {
    "set": "仮説（#418）集合",
    "config": "多様性の下限"
  },
  "戻り値": { "needed": "代替案の生成が必要なら true" },
  "エラー": { "std::invalid_argument": "min_distinct_types が 1 未満または 5 を超える" },
  "副作用": ["なし"]
}
*/
bool needs_alternatives(const HypothesisSet& set, const DiversityConfig& config);

} /* namespace kadoka::melancholy */
