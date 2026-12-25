#include "kadoka/tetris/tetris_state.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <stdexcept>
#include <utility>
#include <vector>

namespace kadoka::tetris {

namespace {

/* 行が全て埋まった時の bit 列。 */
constexpr std::uint16_t kFullRow = static_cast<std::uint16_t>((1u << kBoardWidth) - 1u);

/*
{
  "責務": { "next_random": "splitmix64 の状態を進め、次の乱数を返す。標準ライブラリの実装に依存しない" },
  "引数": { "state": "乱数状態。書き換えられる" },
  "戻り値": { "value": "64bit の乱数" },
  "副作用": ["state を1つ進める"]
}
*/
std::uint64_t next_random(std::uint64_t& state) {
    /* 状態を黄金比の定数で進める */
    state += 0x9E3779B97F4A7C15ULL;
    std::uint64_t z = state;
    /* 上位と下位の混合を2段で行う */
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL;
    return z ^ (z >> 31);
}

/*
{
  "責務": { "refill_queue": "queue が preview_count + 1 個になるまで、7種を1つずつ含む bag を Fisher-Yates で並べて追加する" },
  "引数": { "state": "補充する盤面。queue と rng_state を書き換える" },
  "副作用": ["state の queue と rng_state を書き換える"],
  "補足": ["剰余による偏りは要素数が7と小さいため無視する"]
}
*/
void refill_queue(TetrisState& state) {
    while (state.queue.size() < state.preview_count + 1) {
        /* 7種を既定の順に並べてから混ぜる */
        std::array<PieceKind, kPieceKindCount> bag{PieceKind::I, PieceKind::O, PieceKind::T, PieceKind::S,
                                                   PieceKind::Z, PieceKind::J, PieceKind::L};
        for (std::size_t i = kPieceKindCount - 1; i > 0; --i) {
            /* i 以下の位置から1つ選んで入れ替える */
            const std::size_t j = static_cast<std::size_t>(next_random(state.rng_state) % (i + 1));
            std::swap(bag[i], bag[j]);
        }
        state.queue.insert(state.queue.end(), bag.begin(), bag.end());
    }
}

/*
{
  "責務": { "base_cells": "piece の出現時の向き（回転0）の4マスを返す" },
  "引数": { "kind": "piece の種類" },
  "戻り値": { "cells": "出現時の向きの4マス（未正規化）" }
}
*/
std::array<Cell, 4> base_cells(PieceKind kind) {
    switch (kind) {
    case PieceKind::I:
        return {Cell{0, 0}, Cell{1, 0}, Cell{2, 0}, Cell{3, 0}};
    case PieceKind::O:
        return {Cell{0, 0}, Cell{1, 0}, Cell{0, 1}, Cell{1, 1}};
    case PieceKind::T:
        return {Cell{0, 0}, Cell{1, 0}, Cell{2, 0}, Cell{1, 1}};
    case PieceKind::S:
        return {Cell{1, 0}, Cell{2, 0}, Cell{0, 1}, Cell{1, 1}};
    case PieceKind::Z:
        return {Cell{0, 0}, Cell{1, 0}, Cell{1, 1}, Cell{2, 1}};
    case PieceKind::J:
        return {Cell{0, 0}, Cell{0, 1}, Cell{1, 1}, Cell{2, 1}};
    case PieceKind::L:
        return {Cell{2, 0}, Cell{0, 1}, Cell{1, 1}, Cell{2, 1}};
    }
    throw std::invalid_argument("未知の piece 種類です");
}

/*
{
  "責務": { "normalize": "4マスの最小の x と y を 0 に揃える" },
  "引数": { "cells": "正規化する4マス。書き換えられる" },
  "副作用": ["cells の座標を平行移動する"]
}
*/
void normalize(std::array<Cell, 4>& cells) {
    int min_x = cells[0].x;
    int min_y = cells[0].y;
    for (const Cell& c : cells) {
        min_x = std::min(min_x, c.x);
        min_y = std::min(min_y, c.y);
    }
    for (Cell& c : cells) {
        c.x -= min_x;
        c.y -= min_y;
    }
}

/*
{
  "責務": { "shape_mask": "正規化済みの4マスを 4x4 の bit 列にし、同じ形を見分ける" },
  "引数": { "cells": "正規化済みの4マス" },
  "戻り値": { "mask": "各マスを bit (y*4+x) で表した値" }
}
*/
std::uint16_t shape_mask(const std::array<Cell, 4>& cells) {
    std::uint16_t mask = 0;
    for (const Cell& c : cells) {
        mask = static_cast<std::uint16_t>(mask | (1u << (c.y * 4 + c.x)));
    }
    return mask;
}

/*
{
  "責務": { "piece_bounds": "正規化済みの4マスの外接矩形の大きさを返す" },
  "引数": { "cells": "正規化済みの4マス" },
  "戻り値": { "bounds": "x に幅（列数）、y に高さ（行数）を入れた Cell" }
}
*/
Cell piece_bounds(const std::array<Cell, 4>& cells) {
    Cell bounds{0, 0};
    for (const Cell& c : cells) {
        bounds.x = std::max(bounds.x, c.x + 1);
        bounds.y = std::max(bounds.y, c.y + 1);
    }
    return bounds;
}

/*
{
  "責務": { "collides": "形を指定した列と行に置いた時、盤外か埋まったマスと重なるかを調べる" },
  "引数": {
    "rows": "盤面の行の配列",
    "cells": "置く形の正規化済み4マス",
    "column": "形の左端の列",
    "base_y": "形の下端の行"
  },
  "戻り値": { "collides": "重なるか盤外なら true" }
}
*/
bool collides(const std::array<std::uint16_t, kBoardHeight>& rows, const std::array<Cell, 4>& cells, int column,
              int base_y) {
    for (const Cell& c : cells) {
        const int x = column + c.x;
        const int y = base_y + c.y;
        if (x < 0 || x >= kBoardWidth || y < 0 || y >= kBoardHeight) {
            return true;
        }
        if (((rows[static_cast<std::size_t>(y)] >> x) & 1u) != 0) {
            return true;
        }
    }
    return false;
}

/*
{
  "責務": { "spawn_column": "形の幅から、盤面の中央に出す左端の列を求める" },
  "引数": { "width": "形の幅" },
  "戻り値": { "column": "出現時の左端の列" }
}
*/
int spawn_column(int width) {
    return (kBoardWidth - width) / 2;
}

/*
{
  "責務": { "check_spawn": "queue の先頭の piece を、出現位置の中央に置けるかを調べる" },
  "引数": { "state": "判定する盤面" },
  "戻り値": { "ok": "出現位置が空いていれば true" }
}
*/
bool check_spawn(const TetrisState& state) {
    std::array<Cell, 4> cells = base_cells(state.queue.front());
    normalize(cells);
    const Cell bounds = piece_bounds(cells);
    return !collides(state.rows, cells, spawn_column(bounds.x), kBoardHeight - bounds.y);
}

} /* namespace */

TetrisState make_initial_state(std::uint64_t seed, std::size_t preview_count) {
    TetrisState state;
    state.rng_state = seed;
    state.preview_count = preview_count;
    refill_queue(state);
    return state;
}

std::array<Cell, 4> piece_cells(PieceKind kind, int rotation) {
    if (rotation < 0 || rotation > 3) {
        throw std::invalid_argument("回転の向きは 0 から 3 です");
    }
    std::array<Cell, 4> cells = base_cells(kind);
    for (int r = 0; r < rotation; ++r) {
        /* 時計回り90度: (x, y) を (y, -x) へ移す */
        for (Cell& c : cells) {
            const int old_x = c.x;
            c.x = c.y;
            c.y = -old_x;
        }
        normalize(cells);
    }
    normalize(cells);
    return cells;
}

std::vector<Placement> legal_placements(const TetrisState& state) {
    std::vector<Placement> placements;
    if (state.game_over || state.queue.empty()) {
        return placements;
    }
    const PieceKind kind = state.queue.front();
    std::vector<std::uint16_t> seen_masks;
    for (int rotation = 0; rotation < 4; ++rotation) {
        const std::array<Cell, 4> cells = piece_cells(kind, rotation);
        /* 同じ形になる回転（O など）は1つにまとめる */
        const std::uint16_t mask = shape_mask(cells);
        if (std::find(seen_masks.begin(), seen_masks.end(), mask) != seen_masks.end()) {
            continue;
        }
        seen_masks.push_back(mask);
        const Cell bounds = piece_bounds(cells);
        for (int column = 0; column + bounds.x <= kBoardWidth; ++column) {
            if (!collides(state.rows, cells, column, kBoardHeight - bounds.y)) {
                placements.push_back(Placement{rotation, column});
            }
        }
    }
    return placements;
}

StepResult apply_placement(TetrisState& state, Placement placement) {
    if (state.game_over) {
        throw std::invalid_argument("終局後の盤面には置けません");
    }
    const std::array<Cell, 4> cells = piece_cells(state.queue.front(), placement.rotation);
    const Cell bounds = piece_bounds(cells);
    if (placement.column < 0 || placement.column + bounds.x > kBoardWidth) {
        throw std::invalid_argument("列が盤面の範囲外です");
    }
    if (collides(state.rows, cells, placement.column, kBoardHeight - bounds.y)) {
        throw std::invalid_argument("上端に置けない手です");
    }

    /* 失敗時に state を変えないため、複製して進める */
    TetrisState next = state;

    /* 衝突する直前まで真下へ落とす */
    int base_y = kBoardHeight - bounds.y;
    while (!collides(next.rows, cells, placement.column, base_y - 1)) {
        --base_y;
    }
    for (const Cell& c : cells) {
        const std::size_t y = static_cast<std::size_t>(base_y + c.y);
        next.rows[y] = static_cast<std::uint16_t>(next.rows[y] | (1u << (placement.column + c.x)));
    }

    /* 埋まった行を消し、上の行を下へ詰める */
    std::array<std::uint16_t, kBoardHeight> kept{};
    std::size_t kept_count = 0;
    int cleared = 0;
    for (std::size_t y = 0; y < static_cast<std::size_t>(kBoardHeight); ++y) {
        if (next.rows[y] == kFullRow) {
            ++cleared;
        } else {
            kept[kept_count++] = next.rows[y];
        }
    }
    next.rows = kept;

    /* 先頭の piece を捨て、先読みを補充する */
    next.queue.erase(next.queue.begin());
    refill_queue(next);
    next.lines_cleared += static_cast<std::uint64_t>(cleared);

    /* 次の piece が出せなければ終局にする */
    next.game_over = !check_spawn(next);

    state = std::move(next);
    return StepResult{cleared, state.game_over};
}

} /* namespace kadoka::tetris */
