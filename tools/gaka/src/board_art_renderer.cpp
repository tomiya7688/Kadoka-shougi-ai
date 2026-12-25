#include "kadoka/gaka/board_art_renderer.hpp"

#include "kadoka/attack.hpp"

#include <stdexcept>

namespace kadoka::gaka {
namespace {

// 駒の種類（PieceType の値 0..14）ごとの抽象重み [0,1]（形の大きさの代用）
constexpr std::array<double, 15> kAbstractWeight{
    0.0,  // None
    0.20, // Pawn
    0.35, // Lance
    0.45, // Knight
    0.55, // Silver
    0.65, // Gold
    0.80, // Bishop
    0.90, // Rook
    1.00, // King
    0.50, // ProPawn
    0.60, // ProLance
    0.65, // ProKnight
    0.70, // ProSilver
    0.85, // Horse
    0.95, // Dragon
};

// 最大の PieceType 値（LiteralShogiBoard の正規化に使う）
constexpr double kMaxPieceTypeValue = 14.0;
// 成駒の最小 PieceType 値（ProPawn）
constexpr int kFirstPromotedValue = 9;

/* {
  "責務": "tone_of: 駒の手番を色調 [-1,1] にする",
  "処理": ["1: 空なら0", "2: 先手なら+1", "3: 後手なら-1"],
  "引数": "piece: 判定する駒",
  "戻り値": "色調（+1: 先手、-1: 後手、0: 空）",
  "副作用": "なし",
  "エラー": "なし"
} */
double tone_of(const shogi::Piece& piece) {
    if (piece.empty())
        return 0.0;
    return piece.color == shogi::Color::Black ? 1.0 : -1.0;
}

} // namespace

/* {
  "責務": "preset_id: preset の識別子を返す",
  "処理": "1: preset ごとの固定文字列を返す",
  "引数": "preset: 描画の preset",
  "戻り値": "識別子",
  "副作用": "なし",
  "エラー": "定義外の値は例外（invalid_argument）"
} */
std::string_view preset_id(RenderPreset preset) noexcept {
    switch (preset) {
    case RenderPreset::LiteralShogiBoard:
        return "literal_shogi_board_v1";
    case RenderPreset::AbstractGeometry:
        return "abstract_geometry_v1";
    case RenderPreset::OccupancyMap:
        return "occupancy_map_v1";
    case RenderPreset::PieceWeightMap:
        return "piece_weight_map_v1";
    case RenderPreset::OwnershipContrast:
        return "ownership_contrast_v1";
    case RenderPreset::PromotionAccent:
        return "promotion_accent_v1";
    case RenderPreset::ControlFieldArt:
        return "control_field_art_v1";
    }
    return "unknown";
}

/* {
  "責務": "render_board_art: 局面を指定 preset で 9x9 の ArtImage に変換する（決定的）",
  "処理": ["1: 筋 1..9 と段 1..9 の全81マスを走査する", "2: preset の規則で ink と tone を決める", "3: 添字 art_image_index に格納する"],
  "引数": ["position: 描画する局面", "preset: 描画の preset"],
  "戻り値": "ArtImage: 描画結果",
  "副作用": "なし",
  "エラー": "定義外の preset は invalid_argument"
} */
ArtImage render_board_art(const shogi::Position& position, RenderPreset preset) {
    ArtImage image;
    for (int rank = 1; rank <= kArtBoardSize; ++rank) {
        for (int file = 1; file <= kArtBoardSize; ++file) {
            const shogi::Piece& piece =
                position.at(shogi::Square{static_cast<std::uint8_t>(file), static_cast<std::uint8_t>(rank)});
            const int index = art_image_index(file, rank);
            const auto type_value = static_cast<int>(piece.type);
            const double weight = kAbstractWeight.at(static_cast<std::size_t>(type_value));

            double ink = 0.0;
            double tone = 0.0;
            switch (preset) {
            case RenderPreset::LiteralShogiBoard:
                ink = static_cast<double>(type_value) / kMaxPieceTypeValue;
                tone = tone_of(piece);
                break;
            case RenderPreset::AbstractGeometry:
                ink = weight;
                tone = 0.0;
                break;
            case RenderPreset::OccupancyMap:
                ink = piece.empty() ? 0.0 : 1.0;
                tone = 0.0;
                break;
            case RenderPreset::PieceWeightMap:
                ink = weight;
                tone = tone_of(piece);
                break;
            case RenderPreset::OwnershipContrast:
                ink = piece.empty() ? 0.0 : 1.0;
                tone = tone_of(piece);
                break;
            case RenderPreset::PromotionAccent:
                if (piece.empty())
                    ink = 0.0;
                else
                    ink = type_value >= kFirstPromotedValue ? 1.0 : 0.5;
                tone = tone_of(piece);
                break;
            case RenderPreset::ControlFieldArt: {
                // 駒の有無に関係なく、盤上の各マスが先手・後手どちらの利きを受けるかを見る
                const shogi::Square square{static_cast<std::uint8_t>(file), static_cast<std::uint8_t>(rank)};
                const bool black_control = shogi::is_square_attacked(position, square, shogi::Color::Black);
                const bool white_control = shogi::is_square_attacked(position, square, shogi::Color::White);
                ink = (black_control ? 0.5 : 0.0) + (white_control ? 0.5 : 0.0);
                if (black_control == white_control)
                    tone = 0.0;
                else
                    tone = black_control ? 1.0 : -1.0;
                break;
            }
            default:
                throw std::invalid_argument("render_board_art: unknown RenderPreset");
            }
            image.ink.at(static_cast<std::size_t>(index)) = ink;
            image.tone.at(static_cast<std::size_t>(index)) = tone;
        }
    }
    return image;
}

} // namespace kadoka::gaka
