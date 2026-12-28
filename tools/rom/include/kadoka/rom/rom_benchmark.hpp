#pragma once

// Pressure（接触を気にしない基準 Engine）と Disengagement（RomEngine）の指し手を同じ局面集合で比べる入口を提供する。
// 依存: kadoka_shogi_core（Engine・Position・合法手）、kadoka_shogi_rom（RomFeatures・analyze_candidate）

#include "kadoka/engine.hpp"

#include <cstddef>
#include <string>
#include <vector>

namespace kadoka::rom {

/*
{
  "責務": { "BenchmarkRow": "1局面について、Pressure と Disengagement が選んだ手と接触・殴り合い危険を表す" },
  "フィールド": {
    "sfen": "局面の SFEN",
    "pressure_move": "Pressure の選んだ手（USI）",
    "disengagement_move": "Disengagement の選んだ手（USI）",
    "pressure_contact_after": "Pressure の手を指した後の接触数",
    "disengagement_contact_after": "Disengagement の手を指した後の接触数",
    "pressure_slugfest_risk": "Pressure の手の殴り合い危険",
    "disengagement_slugfest_risk": "Disengagement の手の殴り合い危険",
    "same_move": "両者が同じ手を選んだか"
  }
}
*/
struct BenchmarkRow {
    std::string sfen;
    std::string pressure_move;
    std::string disengagement_move;
    int pressure_contact_after{0};
    int disengagement_contact_after{0};
    double pressure_slugfest_risk{0.0};
    double disengagement_slugfest_risk{0.0};
    bool same_move{false};
};

/*
{
  "責務": { "BenchmarkSummary": "局面集合全体の比較結果（局面数・手の不一致数・平均の接触と殴り合い危険）を表す" },
  "フィールド": {
    "positions": "比較した局面数",
    "differing": "両者の選んだ手が異なる局面数",
    "mean_contact_pressure": "Pressure の手を指した後の接触数の平均",
    "mean_contact_disengagement": "Disengagement の手を指した後の接触数の平均",
    "mean_slugfest_pressure": "Pressure の手の殴り合い危険の平均",
    "mean_slugfest_disengagement": "Disengagement の手の殴り合い危険の平均"
  }
}
*/
struct BenchmarkSummary {
    std::size_t positions{0};
    std::size_t differing{0};
    double mean_contact_pressure{0.0};
    double mean_contact_disengagement{0.0};
    double mean_slugfest_pressure{0.0};
    double mean_slugfest_disengagement{0.0};
};

/*
{
  "責務": { "run_pressure_vs_disengagement": "同じ局面集合で Pressure と Disengagement の指し手を選び、接触と殴り合い危険を比べる" },
  "処理": [
    "局面ごとに両方の Engine で指し手を選ぶ",
    "選んだ手の指した後の接触数と殴り合い危険を analyze_candidate で求める",
    "1局面1行の BenchmarkRow を rows に追加する",
    "全体の平均と不一致数を BenchmarkSummary にまとめる"
  ],
  "引数": {
    "sfens": "比較する局面の SFEN の一覧",
    "pressure": "基準の Engine（接触を気にしない側）",
    "disengagement": "ROM の Engine（接触から離脱する側）",
    "limits": "両方の Engine へ渡す探索の制限",
    "rows": "局面ごとの結果の出力先（追加される）"
  },
  "戻り値": { "summary": "局面集合全体の比較結果（局面が空なら全て 0）" },
  "副作用": { "rows": "局面ごとの行を追加する", "Engine": "search を呼ぶ" },
  "エラー": {
    "invalid_argument": "局面が不正、または合法手が無い局面",
    "Engine の例外": "そのまま送出する"
  },
  "補足": ["v0 の入口。実測の結論（どちらの指し手が良いか）は後続単位で、この関数は比較の材料だけを作る"]
}
*/
[[nodiscard]] BenchmarkSummary run_pressure_vs_disengagement(const std::vector<std::string>& sfens,
                                                             shogi::Engine& pressure, shogi::Engine& disengagement,
                                                             const shogi::SearchLimits& limits,
                                                             std::vector<BenchmarkRow>& rows);

} // namespace kadoka::rom
