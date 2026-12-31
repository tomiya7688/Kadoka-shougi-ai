#include "kadoka/dynamic_machine/detail_report.hpp"

#include "kadoka/usi.hpp"

#include <sstream>
#include <stdexcept>

namespace kadoka::dynamic_machine {
namespace {

/*
{
  "責務": { "write_array": "値の列を JSON の配列として書く" },
  "引数": { "out": "出力先", "values": "数値の列" },
  "戻り値": []
}
*/
template <typename Values> void write_array(std::ostringstream& out, const Values& values) {
    out << '[';
    bool first = true;
    for (const auto& value : values) {
        if (!first)
            out << ',';
        out << value;
        first = false;
    }
    out << ']';
}

/*
{
  "責務": { "write_side": "1局面の利き・手数・接触・構造・脅威・玉の危険度を JSON で書く" },
  "引数": { "out": "出力先", "features": "特徴量" },
  "戻り値": []
}
*/
void write_side(std::ostringstream& out, const PositionFeatures& features) {
    out << "{\"control\":[";
    for (std::size_t color = 0; color < 2; ++color) {
        out << (color == 0 ? "\"" : ",\"");
        for (const bool controlled : features.control[color])
            out << (controlled ? '1' : '0');
        out << '"';
    }
    out << "],\"mobility\":";
    write_array(out, features.pseudo_mobility);
    out << ",\"legal_moves\":";
    write_array(out, features.legal_moves);
    out << ",\"contact_graph\":";
    write_array(out, features.relations.contact);
    out << ",\"structure\":";
    write_array(out, features.relations.structure);
    out << ",\"threats\":";
    write_array(out, features.relations.threat);
    out << ",\"king_danger\":";
    write_array(out, features.king_danger);
    out << '}';
}

} // namespace

std::string detail_report_json(const shogi::Position& position, const DynamicChoice& choice) {
    const auto& move = choice.move;
    if (move.from && (position.at(*move.from).empty() || position.at(*move.from).color != position.side_to_move()))
        throw std::invalid_argument("choice does not belong to the given position");

    std::ostringstream out;
    out.precision(17);
    out << "{\"move\":\"" << shogi::move_to_usi(move) << "\",\"board_delta\":" << choice.signature.total
        << ",\"signature\":{";
    for (std::size_t index = 0; index < kDeltaComponentCount; ++index) {
        out << (index == 0 ? "\"" : ",\"") << component_name(static_cast<DeltaComponent>(index))
            << "\":{\"raw\":" << choice.signature.raw[index] << ",\"weighted\":" << choice.signature.weighted[index]
            << '}';
    }
    out << "},\"ranking\":[";
    for (std::size_t index = 0; index < choice.ranking.size(); ++index) {
        const RankedMove& ranked = choice.ranking[index];
        out << (index == 0 ? "" : ",") << "{\"move\":\"" << shogi::move_to_usi(ranked.move)
            << "\",\"score\":" << ranked.score << ",\"passed_guard\":" << (ranked.passed_guard ? "true" : "false")
            << '}';
    }
    out << "],\"before\":";
    write_side(out, extract_features(position));
    out << ",\"after\":";
    write_side(out, extract_features(position.after_move(move)));
    out << ",\"latent_distance\":";
    if (choice.latent)
        out << *choice.latent;
    else
        out << "null";
    out << ",\"cascade\":{\"immediate\":" << choice.signature.total << ",\"replies\":";
    write_array(out, choice.replies);
    out << ",\"score\":" << choice.cascade_score << "}}";
    return out.str();
}

} // namespace kadoka::dynamic_machine
