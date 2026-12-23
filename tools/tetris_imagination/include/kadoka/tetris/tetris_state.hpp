#pragma once

/*
{
  "責務": { "tetris_state": "Tetrisの盤面、将来のpiece列、乱数状態を保持し、手（回転と列）による1手の進行を提供する。標準ライブラリのみに依存する" },
  "処理": ["盤面を行の配列（下から上）で保持する", "7種のpieceを7-bagで補充し、先読み列を保つ", "hard dropで置き、満杯の行を消す", "次のpieceが出現できない時に終局とする"],
  "補足": [
    "左右移動と回転中の衝突判定は扱わない。回転後の形を上端に置き、選んだ列から真下へ落とす（placement 単位の抽象）",
    "乱数は splitmix64 で作る。std::shuffle は実装ごとに結果が変わるため使わない"
  ]
}
*/

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace kadoka::tetris {

/* 盤面の幅（列数）。 */
constexpr int kBoardWidth = 10;
/* 盤面の高さ（行数）。 */
constexpr int kBoardHeight = 20;
/* 置く piece の種類数。 */
constexpr std::size_t kPieceKindCount = 7;

/*
{
  "責務": { "PieceKind": "Tetrominoの7種類（I・O・T・S・Z・J・L）を表す" },
  "値": {
    "I": "直線の4マス",
    "O": "2x2の正方形",
    "T": "T字",
    "S": "S字",
    "Z": "Z字",
    "J": "J字",
    "L": "L字"
  }
}
*/
enum class PieceKind : std::uint8_t {
    I,
    O,
    T,
    S,
    Z,
    J,
    L,
};

/*
{
  "責務": { "Placement": "1手の置き方（回転の向きと左端の列）を表す" },
  "フィールド": {
    "rotation": "回転の向き。0から3。0が出現時の向き、1が時計回り90度",
    "column": "回転後の形の左端を置く盤面の列。0以上で、形の幅を引いた値以下"
  }
}
*/
struct Placement {
    int rotation = 0;
    int column = 0;
};

/*
{
  "責務": { "Cell": "piece の1マスの位置（x は列、y は行。下端が0）を表す" },
  "フィールド": {
    "x": "列番号",
    "y": "行番号"
  }
}
*/
struct Cell {
    int x = 0;
    int y = 0;
};

/*
{
  "責務": { "TetrisState": "Tetrisの盤面と先読み列と乱数状態を保持する" },
  "フィールド": {
    "rows": "行の配列。rows[y] の bit x が 1 なら、(x, y) が埋まっている。y=0 が最下行",
    "queue": "先読み列。queue[0] が現在の piece で、後ろほど後に出る。7-bag 単位で補充するため、長さは preview_count + 1 以上",
    "rng_state": "7-bag の補充に使う splitmix64 の状態",
    "preview_count": "queue に保つ先読みの数（現在の piece を除く）",
    "lines_cleared": "これまでに消した行の合計",
    "game_over": "次の piece を出せなくなった時に true"
  },
  "補足": ["rows と queue は直接書き換えられる。テストで任意の局面を作るために使う"]
}
*/
struct TetrisState {
    std::array<std::uint16_t, kBoardHeight> rows{};
    std::vector<PieceKind> queue;
    std::uint64_t rng_state = 0;
    std::size_t preview_count = 0;
    std::uint64_t lines_cleared = 0;
    bool game_over = false;
};

/*
{
  "責務": { "StepResult": "1手の進行の結果（消した行数と終局の有無）を返す" },
  "フィールド": {
    "lines_cleared": "この1手で消した行の数",
    "game_over": "この1手の後に終局したか"
  }
}
*/
struct StepResult {
    int lines_cleared = 0;
    bool game_over = false;
};

/*
{
  "責務": { "make_initial_state": "空の盤面と、指定した seed と先読み数で決まる初期の piece 列を作る" },
  "引数": {
    "seed": "7-bag の乱数 seed。同じ seed と先読み数なら同じ piece 列になる",
    "preview_count": "先読みの数。0 以上"
  },
  "戻り値": { "state": "初期状態。queue は現在の piece と先読みを含み、長さは preview_count + 1 以上" },
  "補足": ["補充は7-bag単位なので、queue は preview_count + 1 より長くなることがある"]
}
*/
TetrisState make_initial_state(std::uint64_t seed, std::size_t preview_count);

/*
{
  "責務": { "piece_cells": "piece の回転後の形を、最小の x と y が 0 になる4マスとして返す" },
  "引数": {
    "kind": "piece の種類",
    "rotation": "回転の向き。0から3。範囲外は std::invalid_argument"
  },
  "戻り値": { "cells": "4マスの相対位置。x と y の最小は 0" }
}
*/
std::array<Cell, 4> piece_cells(PieceKind kind, int rotation);

/*
{
  "責務": { "legal_placements": "現在の piece について、盤面に置ける手（回転と列）を全て列挙する" },
  "引数": { "state": "判定する盤面" },
  "戻り値": { "placements": "置ける手の一覧。同じ形になる回転（O の回転など）は1つにまとめる" },
  "補足": ["上端に置いた形が盤面と衝突する列は含めない"]
}
*/
std::vector<Placement> legal_placements(const TetrisState& state);

/*
{
  "責務": { "apply_placement": "現在の piece を指定した手で hard drop し、行を消し、次の piece を出す" },
  "処理": [
    "回転後の形を上端に置き、衝突する直前まで真下へ落とす",
    "埋まった行を消し、上の行を詰める",
    "queue の先頭を捨て、先読みを補充する",
    "次の piece の出現位置が埋まっていれば終局にする"
  ],
  "引数": {
    "state": "更新する盤面。直接書き換える",
    "placement": "置く手"
  },
  "戻り値": { "result": "消した行数と終局の有無" },
  "副作用": ["state の rows、queue、rng_state、lines_cleared、game_over を書き換える"],
  "エラー": { "std::invalid_argument": "終局後に呼んだ場合、回転か列が範囲外、または上端に置けない場合。state は変更されない" }
}
*/
StepResult apply_placement(TetrisState& state, Placement placement);

} /* namespace kadoka::tetris */
