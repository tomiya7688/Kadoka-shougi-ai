#include "kadoka/rom/rom_benchmark.hpp"

#include "kadoka/movegen.hpp"
#include "kadoka/position.hpp"
#include "kadoka/rom/rom_features.hpp"
#include "kadoka/usi.hpp"

#include <stdexcept>

namespace kadoka::rom {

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
  "補足": ["v0 の入口。実測の結論は後続単位で、この関数は比較の材料だけを作る"]
}
*/
BenchmarkSummary run_pressure_vs_disengagement(const std::vector<std::string>& sfens, shogi::Engine& pressure,
                                               shogi::Engine& disengagement, const shogi::SearchLimits& limits,
                                               std::vector<BenchmarkRow>& rows) {
    BenchmarkSummary summary;
    summary.positions = sfens.size();
    double contact_pressure = 0.0;
    double contact_disengagement = 0.0;
    double slugfest_pressure = 0.0;
    double slugfest_disengagement = 0.0;

    for (const std::string& sfen : sfens) {
        const shogi::Position position = shogi::Position::from_sfen(sfen);
        if (shogi::generate_legal_moves(position).empty())
            throw std::invalid_argument("rom benchmark: position has no legal move");

        const shogi::Move pressure_move = pressure.search(position, limits).best_move;
        const shogi::Move disengagement_move = disengagement.search(position, limits).best_move;
        const RomFeatures pressure_features = analyze_candidate(position, pressure_move);
        const RomFeatures disengagement_features = analyze_candidate(position, disengagement_move);

        BenchmarkRow row;
        row.sfen = sfen;
        row.pressure_move = shogi::move_to_usi(pressure_move);
        row.disengagement_move = shogi::move_to_usi(disengagement_move);
        row.pressure_contact_after = pressure_features.contact_after;
        row.disengagement_contact_after = disengagement_features.contact_after;
        row.pressure_slugfest_risk = pressure_features.slugfest_risk;
        row.disengagement_slugfest_risk = disengagement_features.slugfest_risk;
        row.same_move = row.pressure_move == row.disengagement_move;
        rows.push_back(row);

        if (!row.same_move)
            ++summary.differing;
        contact_pressure += row.pressure_contact_after;
        contact_disengagement += row.disengagement_contact_after;
        slugfest_pressure += row.pressure_slugfest_risk;
        slugfest_disengagement += row.disengagement_slugfest_risk;
    }

    // 局面が無い場合は平均を 0 のままにする（0 での割り算を避ける）
    if (!sfens.empty()) {
        const auto count = static_cast<double>(sfens.size());
        summary.mean_contact_pressure = contact_pressure / count;
        summary.mean_contact_disengagement = contact_disengagement / count;
        summary.mean_slugfest_pressure = slugfest_pressure / count;
        summary.mean_slugfest_disengagement = slugfest_disengagement / count;
    }
    return summary;
}

} // namespace kadoka::rom
