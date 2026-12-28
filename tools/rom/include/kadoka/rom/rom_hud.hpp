#pragma once

// ROM Escape HUD（#323）の表示データ（接触 heatmap・逃走経路・指標）と、テキスト / JSON への変換を提供する。
// 依存: kadoka_shogi_rom（特徴量・選択規則・逃走経路）

#include "kadoka/rom/rom_features.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace kadoka::rom {

/*
{
  "責務": {
    "RomHudInput": "HUD に載せる候補1手と、呼び出し側が求めた基準評価を表す"
  },
  "フィールド": {
    "move": "合法手",
    "base_cp": "基準評価（手番側視点のセンチポーン）"
  }
}
*/
struct RomHudInput {
    shogi::Move move;
    int base_cp{0};
};

/*
{
  "責務": {
    "RomHudCandidate": "HUD の候補1行（指し手・基準評価・ROM スコア・特徴量・指した後の逃走経路）を表す"
  },
  "フィールド": {
    "move_usi": "USI 表記",
    "base_cp": "基準評価",
    "rom_score": "ROM スコア",
    "features": "ROM 特徴量（SafeEscapeCount・EscapeDepth・PursuitCost・SlugfestRisk・DeadEndRisk・OneSidedGain・Mode）",
    "routes": "動かした駒の逃走経路（盤上の線表示用）"
  }
}
*/
struct RomHudCandidate {
    std::string move_usi;
    int base_cp{0};
    double rom_score{0.0};
    RomFeatures features{};
    std::vector<EscapeRoute> routes{};
};

/*
{
  "責務": {
    "RomHud": "ROM Escape HUD の表示データを表す"
  },
  "フィールド": {
    "sfen": "指す前の局面",
    "heat": "接触の heatmap（添字は (段-1)*9+(筋-1)。0: 接触なし、1: 脅かされた自駒、2: 脅かしている敵駒）",
    "candidates": "入力順の候補",
    "selected": "選択規則が選ぶ候補の添字（候補が空なら nullopt）"
  },
  "補足": [
    "GUI（#323）への接続は未接続。表示側はこの構造か rom_hud_to_json を読む"
  ]
}
*/
struct RomHud {
    std::string sfen;
    std::array<std::uint8_t, 81> heat{};
    std::vector<RomHudCandidate> candidates;
    std::optional<std::size_t> selected;
};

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
[[nodiscard]] RomHud build_rom_hud(const shogi::Position& position, std::span<const RomHudInput> inputs,
                                   const RomWeights& weights, int epsilon_cp);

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
[[nodiscard]] std::string rom_hud_to_text(const RomHud& hud);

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
[[nodiscard]] std::string rom_hud_to_json(const RomHud& hud);

} // namespace kadoka::rom
