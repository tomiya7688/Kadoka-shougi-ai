#pragma once

/* {
  "責務": "Gaka の BoardArtRenderer 契約（盤面を決定的な 9x9 の画像表現へ変換する）と抽象 preset を提供する",
  "依存": "kadoka_shogi_core（Position・Piece）"
} */

#include "kadoka/position.hpp"

#include <array>
#include <cstdint>
#include <string_view>

namespace kadoka::gaka {

// 描画器の版（同じ局面と版なら同じ画像になる）
inline constexpr int kBoardArtRendererVersion = 1;
// 盤の一辺のマス数
inline constexpr int kArtBoardSize = 9;
// 画像のマス数（9x9）
inline constexpr int kArtCellCount = kArtBoardSize * kArtBoardSize;

/* {
  "責務": "RenderPreset: 駒をキャンバス上の画材へ変換する方法（抽象 preset）を表す",
  "補足": "駒文字をそのまま使う preset と、形・重み・色へ抽象化する preset を分ける。値は版をまたいで変えない"
} */
enum class RenderPreset : std::uint8_t {
    LiteralShogiBoard = 0, // 駒の種類（1..14）を ink にし、手番を tone にする
    AbstractGeometry,      // 駒の種類の抽象重み（形の大きさ）を ink にし、tone は 0
    OccupancyMap,          // 駒の有無だけを ink にし、tone は 0
    PieceWeightMap,        // 抽象重みを ink にし、手番を tone にする
    OwnershipContrast,     // 駒の有無を ink にし、手番を tone にする
    PromotionAccent,       // 駒の有無を ink にし、成駒を強調した値にする、手番を tone にする
    ControlFieldArt, // 利き（is_square_attacked）を ink にする（両者の利きは1、片方は0.5）、利きの偏りを tone にする
};

/* {
  "責務": "ArtImage: 1局面を描いた決定的な画像表現（マスごとの ink と tone）を保持する",
  "フィールド": ["ink: 各マスの濃さ [0,1]（空は0）", "tone: 各マスの色調 [-1,1]（+1: 先手、-1: 後手、0: 空または無色）", "添字: (rank-1)*9 + (file-1)"],
  "副作用": "なし",
  "エラー": "なし"
} */
struct ArtImage {
    std::array<double, kArtCellCount> ink{};
    std::array<double, kArtCellCount> tone{};
};

/* {
  "責務": "preset_id: preset の識別子（版つき、telemetry と artifact に書く）を返す",
  "引数": "preset: 描画の preset",
  "戻り値": "識別子の文字列（例: pure_board_art_renderer_v1 の系）",
  "副作用": "なし",
  "エラー": "なし"
} */
[[nodiscard]] std::string_view preset_id(RenderPreset preset) noexcept;

/* {
  "責務": "render_board_art: 局面を指定 preset で 9x9 の ArtImage に変換する（決定的）",
  "処理": ["1: 全81マスの駒を読む", "2: preset の規則で ink と tone を決める", "3: 添字順に格納する"],
  "引数": ["position: 描画する局面", "preset: 描画の preset"],
  "戻り値": "ArtImage: 描画結果",
  "副作用": "なし",
  "エラー": "なし"
} */
[[nodiscard]] ArtImage render_board_art(const shogi::Position& position, RenderPreset preset);

/* {
  "責務": "art_image_index: 筋と段（1..9）から ArtImage の添字を返す",
  "引数": ["file: 筋（1..9）", "rank: 段（1..9）"],
  "戻り値": "添字（0..80）",
  "副作用": "なし",
  "エラー": "範囲外は呼び出し側の責任。範囲外の値を渡さないこと"
} */
[[nodiscard]] constexpr int art_image_index(int file, int rank) noexcept {
    return (rank - 1) * kArtBoardSize + (file - 1);
}

} // namespace kadoka::gaka
