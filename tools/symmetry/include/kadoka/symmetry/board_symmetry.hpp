#pragma once

/*
{
  "責務": [
    "将棋盤のルール上正当な対称変換（筋の反転・段の反転・転置・手番と持駒の入れ替え）を宣言・検査し、局面・指し手・出力の対応づけを提供する"
  ],
  "依存": [
    "kadoka_shogi_core（Position・Move・合法手生成・USI変換）"
  ],
  "補足": [
    "成立しない変換（駒の進行方向が反転するのに手番を入れ替えない等）は is_valid_symmetry が false を返し、変換関数は invalid_argument を送出する",
    "Game Adapter 契約（#208）は未実装のため、本書は将棋の宣言と検査だけを扱う"
  ]
}
*/

#include "kadoka/position.hpp"
#include "kadoka/types.hpp"

#include <cstddef>
#include <string>
#include <vector>

namespace kadoka::symmetry {

/*
{
  "責務": {
    "BoardSymmetry": "盤の対称変換を1つ表す。転置・筋の反転・段の反転を先に適用し、最後に手番と持駒の所有者を入れ替えるかを決める"
  },
  "フィールド": {
    "transpose": "マス (筋, 段) を (段, 筋) へ写すか",
    "mirror_files": "筋 f を 10-f へ写すか（左右反転）",
    "flip_ranks": "段 r を 10-r へ写すか（上下反転）",
    "swap_sides": "駒の所有者・手番・持駒の色を入れ替えるか"
  },
  "副作用": [
    "なし"
  ],
  "エラー": [
    "なし"
  ]
}
*/
struct BoardSymmetry {
    bool transpose{false};
    bool mirror_files{false};
    bool flip_ranks{false};
    bool swap_sides{false};

    friend bool operator==(const BoardSymmetry&, const BoardSymmetry&) = default;
};

/*
{
  "責務": {
    "kIdentitySymmetry": "恒等変換（何も写さない）"
  },
  "副作用": [
    "なし"
  ],
  "エラー": [
    "なし"
  ]
}
*/
inline constexpr BoardSymmetry kIdentitySymmetry{};

/*
{
  "責務": {
    "kLeftRightMirrorSymmetry": "左右反転（筋 f を 10-f へ写す）。駒の進行方向は左右対称なので手番は入れ替えない"
  },
  "副作用": [
    "なし"
  ],
  "エラー": [
    "なし"
  ]
}
*/
inline constexpr BoardSymmetry kLeftRightMirrorSymmetry{.mirror_files = true};

/*
{
  "責務": {
    "kVerticalFlipSwapSymmetry": "上下反転（段 r を 10-r へ写す）と手番の入れ替えの組。前進方向が逆になるため色の入れ替えが必要"
  },
  "副作用": [
    "なし"
  ],
  "エラー": [
    "なし"
  ]
}
*/
inline constexpr BoardSymmetry kVerticalFlipSwapSymmetry{.flip_ranks = true, .swap_sides = true};

/*
{
  "責務": {
    "kRotate180SwapSymmetry": "180度回転と手番の入れ替えの組（点対称）"
  },
  "副作用": [
    "なし"
  ],
  "エラー": [
    "なし"
  ]
}
*/
inline constexpr BoardSymmetry kRotate180SwapSymmetry{.mirror_files = true, .flip_ranks = true, .swap_sides = true};

/*
{
  "責務": {
    "all_board_symmetries": "D4 の8要素と手番入れ替えの有無を合わせた16個の候補変換を返す（検査の母集団）"
  },
  "処理": [
    "1: 4ビットの符号 0..15 を転置・筋反転・段反転・入替えに対応づける"
  ],
  "戻り値": [
    "符号順の16個の BoardSymmetry"
  ],
  "副作用": [
    "なし"
  ],
  "エラー": [
    "なし"
  ]
}
*/
[[nodiscard]] std::vector<BoardSymmetry> all_board_symmetries();

/*
{
  "責務": {
    "transform_square": "マスへ幾何変換（転置・筋反転・段反転）を適用する。手番入替えは升を変えない"
  },
  "処理": [
    "1: transpose なら (筋, 段) を入れ替える",
    "2: mirror_files なら筋を 10-筋 にする",
    "3: flip_ranks なら段を 10-段 にする"
  ],
  "引数": {
    "square": "写す升（筋・段は 1..9）",
    "symmetry": "適用する変換"
  },
  "戻り値": [
    "写した先の升"
  ],
  "副作用": [
    "なし"
  ],
  "エラー": [
    "升が盤外なら std::out_of_range"
  ]
}
*/
[[nodiscard]] shogi::Square transform_square(shogi::Square square, BoardSymmetry symmetry);

/*
{
  "責務": {
    "is_valid_symmetry": "変換が将棋の駒の進行方向を保つか（ルール上正当か）を判定する。結果は初回計算後に表で再利用する"
  },
  "処理": [
    "1: 全14種の駒・両色・81升について、1駒だけの局面の擬似合法手を生成する",
    "2: 変換後の駒の擬似合法手を、元の手を変換したものと USI 文字列の集合で比べる",
    "3: 1つでも一致しない組があれば false とする"
  ],
  "引数": {
    "symmetry": "検査する変換"
  },
  "戻り値": [
    "駒の動きを保つなら true"
  ],
  "副作用": [
    "初回に検査表を作る（以後は読むだけ）"
  ],
  "エラー": [
    "なし"
  ]
}
*/
[[nodiscard]] bool is_valid_symmetry(BoardSymmetry symmetry);

/*
{
  "責務": {
    "valid_shogi_symmetries": "将棋で成立する変換だけを、符号順で返す（恒等・左右反転・上下反転+入替え・180度回転+入替え の4個になる）"
  },
  "処理": [
    "1: all_board_symmetries の各要素を is_valid_symmetry で選ぶ"
  ],
  "戻り値": [
    "成立する変換の列"
  ],
  "副作用": [
    "なし"
  ],
  "エラー": [
    "なし"
  ]
}
*/
[[nodiscard]] std::vector<BoardSymmetry> valid_shogi_symmetries();

/*
{
  "責務": {
    "validate_shogi_declaration": "将棋の Game Adapter が宣言する対称変換の列を検査する（成立しない変換・重複・恒等の欠落を拒否する）"
  },
  "処理": [
    "1: 空の宣言を拒否する",
    "2: 各変換が is_valid_symmetry なら通す。成立しなければ拒否する",
    "3: 同じ変換の重複を拒否する",
    "4: 恒等変換が含まれなければ拒否する"
  ],
  "引数": {
    "symmetries": "宣言された変換の列"
  },
  "戻り値": [
    "なし（不正なら例外）"
  ],
  "副作用": [
    "なし"
  ],
  "エラー": [
    "不正な宣言は std::invalid_argument"
  ]
}
*/
void validate_shogi_declaration(const std::vector<BoardSymmetry>& symmetries);

/*
{
  "責務": {
    "transform_move": "指し手を変換する。出発升（打ちは無し）・到達升を写し、駒種と成りは保つ"
  },
  "引数": {
    "move": "変換する指し手",
    "symmetry": "成立する変換であること"
  },
  "戻り値": [
    "変換後の指し手"
  ],
  "副作用": [
    "なし"
  ],
  "エラー": [
    "成立しない変換は std::invalid_argument"
  ]
}
*/
[[nodiscard]] shogi::Move transform_move(const shogi::Move& move, BoardSymmetry symmetry);

/*
{
  "責務": {
    "transform_position": "局面を変換する。駒の位置と所有者、持駒、手番を写す（入替え時のみ所有者・持駒・手番を反転）"
  },
  "処理": [
    "1: 変換を検査する",
    "2: 各駒を写し先の升へ置き、入替え時は所有者を反転する",
    "3: 入替え時は手番と持駒の色を反転する",
    "4: SFEN を組み直して読み込む"
  ],
  "引数": {
    "position": "変換する局面",
    "symmetry": "成立する変換であること"
  },
  "戻り値": [
    "変換後の局面"
  ],
  "副作用": [
    "なし"
  ],
  "エラー": [
    "成立しない変換は std::invalid_argument"
  ]
}
*/
[[nodiscard]] shogi::Position transform_position(const shogi::Position& position, BoardSymmetry symmetry);

/*
{
  "責務": {
    "legal_move_permutation": "局面の合法手と変換後局面の合法手の対応（equivariant な出力の並べ替え）を返す"
  },
  "処理": [
    "1: 変換を検査し、変換後の局面と両方の合法手を生成する",
    "2: 変換後の合法手を USI 文字列で索引化する",
    "3: 元の各合法手を変換し、索引から変換後の位置を引く"
  ],
  "引数": {
    "position": "元の局面",
    "symmetry": "成立する変換であること"
  },
  "戻り値": [
    "元の合法手 i に対応する変換後の合法手の添字 perm[i]"
  ],
  "副作用": [
    "なし"
  ],
  "エラー": [
    "成立しない変換は std::invalid_argument、対応がとれなければ std::runtime_error"
  ]
}
*/
[[nodiscard]] std::vector<std::size_t> legal_move_permutation(const shogi::Position& position, BoardSymmetry symmetry);

/*
{
  "責務": {
    "output_consistency_error": "合法手ごとの出力（確率や得点）が変換で整合するかを、平均絶対誤差で測る（symmetry consistency error）"
  },
  "処理": [
    "1: legal_move_permutation で対応を得る",
    "2: 元の出力 i と変換後の出力 perm[i] の差の絶対値を平均する"
  ],
  "引数": {
    "position": "元の局面",
    "symmetry": "成立する変換であること",
    "output": "元の局面の各合法手に対する出力",
    "transformed_output": "変換後の局面の各合法手に対する出力"
  },
  "戻り値": [
    "平均絶対誤差（0 なら完全に整合）。合法手が無ければ 0"
  ],
  "副作用": [
    "なし"
  ],
  "エラー": [
    "出力の件数が合法手と違う・非有限値は std::invalid_argument。変換が成立しなければ例外を伝える"
  ]
}
*/
[[nodiscard]] double output_consistency_error(const shogi::Position& position, BoardSymmetry symmetry,
                                              const std::vector<double>& output,
                                              const std::vector<double>& transformed_output);

/*
{
  "責務": {
    "transform_output": "元の局面の合法手ごとの出力を、変換後の局面の合法手の順へ写す（equivariant な出力写しの本体）"
  },
  "処理": [
    "1: legal_move_permutation で対応 perm を得る",
    "2: 出力の件数と有限性を検査する",
    "3: 元の出力 output[i] を変換後の出力の perm[i] 番目へ置く"
  ],
  "引数": {
    "position": "元の局面",
    "symmetry": "成立する変換であること",
    "output": "元の局面の各合法手に対する出力（合法手の順）"
  },
  "戻り値": [
    "変換後の局面の合法手の順に並べ替えた出力。合法手が無ければ空"
  ],
  "副作用": [
    "なし"
  ],
  "エラー": [
    "出力の件数が合法手と違う・非有限値は std::invalid_argument。変換が成立しなければ例外を伝える"
  ]
}
*/
[[nodiscard]] std::vector<double> transform_output(const shogi::Position& position, BoardSymmetry symmetry,
                                                   const std::vector<double>& output);

/*
{
  "責務": {
    "SymmetrySample": "学習データの1件（局面と指し手）を変換した結果を表す"
  },
  "フィールド": {
    "position": "変換後の局面",
    "move": "変換後の指し手（変換後の局面の合法手）"
  },
  "副作用": [
    "なし"
  ],
  "エラー": [
    "なし"
  ]
}
*/
struct SymmetrySample {
    shogi::Position position;
    shogi::Move move;
};

/*
{
  "責務": {
    "transform_sample": "局面と指し手の組を変換し、データ拡張（data augmentation）用の1件を作る"
  },
  "処理": [
    "1: 変換を検査する",
    "2: 元の指し手が元の局面の合法手であることを確かめる",
    "3: 局面と指し手を変換する"
  ],
  "引数": {
    "position": "元の局面",
    "move": "元の局面の合法手",
    "symmetry": "成立する変換であること"
  },
  "戻り値": [
    "変換後の局面と指し手"
  ],
  "副作用": [
    "なし"
  ],
  "エラー": [
    "成立しない変換・非合法手は std::invalid_argument"
  ]
}
*/
[[nodiscard]] SymmetrySample transform_sample(const shogi::Position& position, const shogi::Move& move,
                                              BoardSymmetry symmetry);

/*
{
  "責務": {
    "augment_sample_set": "1つの局面と指し手の組から、将棋で成立する全変換による写しを作る（恒等を含む、データ拡張の集合）"
  },
  "処理": [
    "1: valid_shogi_symmetries の順に、各変換で transform_sample を呼ぶ",
    "2: 得られた写しを順に並べて返す"
  ],
  "引数": {
    "position": "元の局面",
    "move": "元の局面の合法手"
  },
  "戻り値": [
    "成立する変換の数だけの写し（符号順、先頭は恒等）"
  ],
  "副作用": [
    "なし"
  ],
  "エラー": [
    "非合法手は std::invalid_argument"
  ]
}
*/
[[nodiscard]] std::vector<SymmetrySample> augment_sample_set(const shogi::Position& position, const shogi::Move& move);

} /* namespace kadoka::symmetry */
