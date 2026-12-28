#include "kadoka/rom/rom_hud.hpp"

#include "kadoka/attack.hpp"
#include "kadoka/rom/rom_selector.hpp"
#include "kadoka/usi.hpp"

#include <cmath>
#include <iomanip>
#include <sstream>
#include <stdexcept>

namespace kadoka::rom {
namespace {

/*
{
  "責務": {
    "square_usi": "マスを USI のマス表記にする"
  },
  "処理": [
    "筋の数字と段の英字を並べる"
  ],
  "引数": {
    "square": "盤内のマス"
  },
  "戻り値": {
    "text": "例 2e"
  },
  "副作用": {},
  "エラー": {}
}
*/
std::string square_usi(const shogi::Square square) {
    return std::to_string(square.file) + static_cast<char>('a' + square.rank - 1);
}

} // namespace

/*
{
  "責務": {
    "build_rom_hud": "局面と候補から HUD の表示データを作る"
  },
  "処理": [
    "接触の heatmap を作る",
    "候補ごとに特徴量・ROM スコア・逃走経路を求める",
    "select_rom_index で選ばれる候補を記録する"
  ],
  "引数": {
    "position": "局面",
    "inputs": "合法手と基準評価",
    "weights": "ROM の重み",
    "epsilon_cp": "Progress Floor の許容差"
  },
  "戻り値": {
    "hud": "表示データ"
  },
  "副作用": {},
  "エラー": {
    "invalid_argument": "候補の手、重み、epsilon_cp が不正"
  }
}
*/
RomHud build_rom_hud(const shogi::Position& position, const std::span<const RomHudInput> inputs,
                     const RomWeights& weights, const int epsilon_cp) {
    const TurnContext context = build_turn_context(position);
    RomHud hud;
    hud.sfen = position.to_sfen();
    for (std::uint8_t rank = 1; rank <= 9; ++rank) {
        for (std::uint8_t file = 1; file <= 9; ++file) {
            const shogi::Square square{file, rank};
            const shogi::Piece piece = position.at(square);
            if (!piece.empty() && piece.type != shogi::PieceType::King &&
                shogi::is_square_attacked(position, square, shogi::opposite(piece.color)))
                hud.heat[static_cast<std::size_t>((rank - 1) * 9 + file - 1)] = piece.color == context.mover ? 1 : 2;
        }
    }
    std::vector<RomCandidate> selection;
    for (const RomHudInput& input : inputs) {
        RomHudCandidate row;
        row.features = analyze_candidate(context, input.move);
        row.move_usi = shogi::move_to_usi(input.move);
        row.base_cp = input.base_cp;
        row.rom_score = rom_score(row.features, weights);
        row.routes = escape_routes(position.after_move(input.move), input.move.to, context.mover);
        selection.push_back(RomCandidate{selection.size(), input.base_cp, row.rom_score});
        hud.candidates.push_back(std::move(row));
    }
    hud.selected = select_rom_index(selection, epsilon_cp);
    return hud;
}

/*
{
  "責務": {
    "rom_hud_to_text": "HUD を候補ごとの表示テキストにする"
  },
  "処理": [
    "指し手・Base・Contact・Escape・PursuitCost・Slugfest・DeadEnd・OneSided・ROM・Mode を並べ、選択した手に印を付ける"
  ],
  "引数": {
    "hud": "表示データ"
  },
  "戻り値": {
    "text": "複数行のテキスト"
  },
  "副作用": {},
  "エラー": {}
}
*/
std::string rom_hud_to_text(const RomHud& hud) {
    std::ostringstream out;
    out << std::fixed << std::setprecision(2);
    for (std::size_t index = 0; index < hud.candidates.size(); ++index) {
        const RomHudCandidate& row = hud.candidates[index];
        const RomFeatures& f = row.features;
        out << (hud.selected == index ? "* " : "  ") << row.move_usi << " Base " << row.base_cp << " Contact "
            << f.contact_after - f.contact_before << " Escape " << f.escape_quality << " SafeEscape "
            << f.safe_escape_count << " Depth " << f.escape_depth << " PursuitCost " << f.pursuit_cost << " Slugfest "
            << f.slugfest_risk << " DeadEnd " << f.dead_end_risk << " OneSided " << f.one_sided_gain << " ROM "
            << row.rom_score << " Mode " << threat_mode_name(f.mode) << '\n';
    }
    return out.str();
}

/*
{
  "責務": {
    "rom_hud_to_json": "HUD を GUI 向けの1つの JSON 文字列（schema rom_hud_v1）にする"
  },
  "処理": [
    "局面・heatmap・候補（指標と逃走経路）・選択添字を並べる"
  ],
  "引数": {
    "hud": "表示データ"
  },
  "戻り値": {
    "json": "JSON 文字列"
  },
  "副作用": {},
  "エラー": {
    "invalid_argument": "数値が非有限"
  }
}
*/
std::string rom_hud_to_json(const RomHud& hud) {
    std::ostringstream out;
    // SFEN と USI と mode 名は引用符や制御文字を含まないため escape しない
    out << "{\"schema\":\"rom_hud_v1\",\"sfen\":\"" << hud.sfen << "\",\"heat\":[";
    for (std::size_t index = 0; index < hud.heat.size(); ++index)
        out << (index == 0 ? "" : ",") << static_cast<int>(hud.heat[index]);
    out << "],\"selected\":";
    if (hud.selected.has_value())
        out << *hud.selected;
    else
        out << "null";
    out << ",\"candidates\":[";
    for (std::size_t index = 0; index < hud.candidates.size(); ++index) {
        const RomHudCandidate& row = hud.candidates[index];
        const RomFeatures& f = row.features;
        if (!std::isfinite(row.rom_score))
            throw std::invalid_argument("rom hud: score must be finite");
        out << (index == 0 ? "" : ",") << "{\"move\":\"" << row.move_usi << "\",\"base_cp\":" << row.base_cp
            << ",\"rom_score\":" << row.rom_score << ",\"contact_delta\":" << f.contact_after - f.contact_before
            << ",\"escape_quality\":" << f.escape_quality << ",\"immediate_escape_count\":" << f.immediate_escape_count
            << ",\"safe_escape_count\":" << f.safe_escape_count << ",\"escape_depth\":" << f.escape_depth
            << ",\"pursuit_cost\":" << f.pursuit_cost << ",\"slugfest_risk\":" << f.slugfest_risk
            << ",\"dead_end_risk\":" << f.dead_end_risk << ",\"one_sided_gain\":" << f.one_sided_gain << ",\"mode\":\""
            << threat_mode_name(f.mode) << "\",\"routes\":[";
        for (std::size_t route = 0; route < row.routes.size(); ++route)
            out << (route == 0 ? "" : ",") << "{\"from\":\"" << square_usi(row.routes[route].from) << "\",\"to\":\""
                << square_usi(row.routes[route].to) << "\",\"safe\":" << (row.routes[route].safe ? "true" : "false")
                << '}';
        out << "]}";
    }
    out << "]}";
    return out.str();
}

} // namespace kadoka::rom
