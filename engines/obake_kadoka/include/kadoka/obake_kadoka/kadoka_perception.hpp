#pragma once

#include "kadoka/obake_kadoka/kadoka_random.hpp"
#include "kadoka/position.hpp"
#include "kadoka/types.hpp"

#include <cstdint>
#include <optional>
#include <vector>

namespace kadoka::shogi::obake_kadoka {

/* {
  "責務": { "PerceivedPiece": "かどかが盤面から見つけた自分の駒1つ（位置と種類）" },
  "フィールド": {
    "square": "駒のマス",
    "type": "駒の種類（成駒を含む）"
  }
} */
struct PerceivedPiece {
    Square square{};
    PieceType type{PieceType::None};
};

/* {
  "責務": { "ReachedSquare": "駒が知覚上で行けると見えたマス1つと、その手の特徴" },
  "フィールド": {
    "to": "移動先のマス",
    "capture": "移動先に相手駒が見えたか",
    "file_delta": "移動の筋の差（右が正）",
    "forward_delta": "手番から見た段の差（前進が正）",
    "distance": "移動距離（マスの最大差）"
  }
} */
struct ReachedSquare {
    Square to{};
    bool capture{false};
    int file_delta{0};
    int forward_delta{0};
    int distance{0};
};

/* {
  "責務": { "KadokaPerception": "手番側の局面を素朴に見て、自分の駒・持ち駒・空きマス・知覚上の到達範囲を返す。合法手一覧は作らない" },
  "フィールド": {
    "board": "観測した盤面の写し（Core の盤面を読み取るだけで、規則は適用しない）",
    "hands": "観測した持ち駒の写し",
    "side": "手番側の色"
  },
  "処理": [
    "盤面と持ち駒を写す",
    "自分の駒を盤面順に列挙する",
    "駒ごとの知覚上の到達マスを、方向表と遮蔽の見落とし確率から求める"
  ],
  "補足": [
    "将棋規則の完全な実装は持たない。方向表は駒の動きの素朴な理解。王手（玉が取られうるか）と玉の露出は知覚から見るが、打ち歩詰め・連続王手は見ない",
    "遮蔽駒を見落とす確率は設定値。見落とした時は遮蔽の先まで動けると誤認し、違法手の原因になる",
    "Core の legal move generator は呼ばない（#216 の非対象）"
  ]
} */
class KadokaPerception {
  public:
    /* {
      "責務": { "KadokaPerception": "局面から盤面と持ち駒の写しを作る" },
      "処理": ["盤面と持ち駒と手番を写す"],
      "引数": { "position": "観測する局面" },
      "補足": ["写しは局面の寿命に依存しない"]
    } */
    explicit KadokaPerception(const Position& position);

    /* {
      "責務": { "side": "手番側の色を返す" },
      "戻り値": { "side": "手番の色" }
    } */
    [[nodiscard]] Color side() const noexcept {
        return side_;
    }

    /* {
      "責務": { "own_pieces": "手番側の駒を盤面順（段、筋の順）に返す" },
      "処理": ["盤面の81マスを順に見て、手番側の駒を集める"],
      "戻り値": { "pieces": "自分の駒の列" }
    } */
    [[nodiscard]] std::vector<PerceivedPiece> own_pieces() const;

    /* {
      "責務": { "hand_kinds": "持ち駒が1枚以上ある駒の種類を、歩から飛までの順で返す" },
      "戻り値": { "kinds": "持ち駒の種類の列" }
    } */
    [[nodiscard]] std::vector<PieceType> hand_kinds() const;

    /* {
      "責務": { "empty_squares": "空いているマスを盤面順に返す" },
      "戻り値": { "squares": "空きマスの列" }
    } */
    [[nodiscard]] std::vector<Square> empty_squares() const;

    /* {
      "責務": { "reach": "駒1つが知覚上で行けるマスを求める" },
      "処理": [
        "駒の方向表を順に見る",
        "滑る駒は空きマスを進み、相手駒で止まる",
        "味方駒に当たったら、遮蔽の見落とし確率で先へ進むかを抽選する",
        "行けると見えたマスを、移動先の相手駒の有無と手の特徴付きで返す"
      ],
      "引数": {
        "piece": "動かす自分の駒",
        "rng": "見落としの抽選に使う乱数",
        "miss_per_10000": "遮蔽駒を見落とす確率（1万分率）"
      },
      "戻り値": { "squares": "知覚上で到達できるマスの列（方向表の順）" },
      "副作用": { "rng": "遮蔽に当たった回数だけ乱数を消費する" },
      "補足": ["自分の駒のマスへは行かない（味方駒は遮蔽として扱う）"]
    } */
    [[nodiscard]] std::vector<ReachedSquare> reach(const PerceivedPiece& piece, KadokaRandom& rng,
                                                   std::uint32_t miss_per_10000) const;

    /* {
      "責務": { "is_own": "マスに手番側の駒があるかを返す" },
      "引数": { "square": "調べるマス" },
      "戻り値": { "own": "味方駒があれば true" }
    } */
    [[nodiscard]] bool is_own(Square square) const;

    /* {
      "責務": { "is_enemy": "マスに相手の駒があるかを返す" },
      "引数": { "square": "調べるマス" },
      "戻り値": { "enemy": "相手駒があれば true" }
    } */
    [[nodiscard]] bool is_enemy(Square square) const;

    /* {
      "責務": { "enemy_pieces": "相手側の駒を盤面順（段、筋の順）に返す" },
      "処理": ["盤面の81マスを順に見て、相手側の駒を集める"],
      "戻り値": { "pieces": "相手駒の列" }
    } */
    [[nodiscard]] std::vector<PerceivedPiece> enemy_pieces() const;

    /* {
      "責務": { "king_square": "指定した側の玉のマスを返す" },
      "引数": { "owner": "玉の持ち主の色" },
      "戻り値": { "square": "玉のマス（盤上に無ければ空）" }
    } */
    [[nodiscard]] std::optional<Square> king_square(Color owner) const;

    /* {
      "責務": { "has_unpromoted_own_pawn_in_file": "指定した筋に成っていない自分の歩があるかを返す（二歩の判定に使う）" },
      "引数": { "file": "筋（1〜9）" },
      "戻り値": { "found": "同じ筋に自分の歩があれば true" }
    } */
    [[nodiscard]] bool has_unpromoted_own_pawn_in_file(std::uint8_t file) const;

    /* {
      "責務": { "after_move": "指し手を盤面の写しへ適用した知覚を返す（局面の本体は変えない）" },
      "処理": [
        "移動なら元のマスを空にし、移動先へ駒を置く（成りを付けた時は成駒）",
        "打つ手なら持ち駒の代わりに盤上へ駒を置く"
      ],
      "引数": { "move": "適用する指し手（Core が合法かは見ない）" },
      "戻り値": { "after": "適用後の知覚" },
      "補足": ["持ち駒の数は変えない（攻撃の判定には使わないため）"]
    } */
    [[nodiscard]] KadokaPerception after_move(const Move& move) const;

    /* {
      "責務": { "with_square_cleared": "指定したマスを空にした知覚を返す（駒が動いた時に玉が露出するかの判定に使う）" },
      "引数": { "square": "空にするマス" },
      "戻り値": { "cleared": "空にした後の知覚" }
    } */
    [[nodiscard]] KadokaPerception with_square_cleared(Square square) const;

    /* {
      "責務": { "own_king_attacked": "手番側の玉が相手の駒に知覚上で行けられているかを判定する" },
      "処理": [
        "玉のマスを探す",
        "相手駒それぞれの到達マスに玉のマスが含まれるかを見る"
      ],
      "引数": { "rng": "遮蔽の見落としの抽選に使う乱数", "miss_per_10000": "遮蔽駒を見落とす確率（1万分率）" },
      "戻り値": { "attacked": "玉が取られうると見えたら true（玉が無い時は false）" },
      "副作用": { "rng": "遮蔽に当たった回数だけ乱数を消費する" }
    } */
    [[nodiscard]] bool own_king_attacked(KadokaRandom& rng, std::uint32_t miss_per_10000) const;

    /* {
      "責務": { "reach_as": "指定した色の駒1つが知覚上で行けるマスを求める（reach の色を指定できる版）" },
      "引数": {
        "piece": "動かす駒",
        "owner": "駒の持ち主の色（前進の向きと味方・相手の判定に使う）",
        "rng": "見落としの抽選に使う乱数",
        "miss_per_10000": "遮蔽駒を見落とす確率（1万分率）"
      },
      "戻り値": { "squares": "知覚上で到達できるマスの列" },
      "副作用": { "rng": "遮蔽に当たった回数だけ乱数を消費する" }
    } */
    [[nodiscard]] std::vector<ReachedSquare> reach_as(const PerceivedPiece& piece, Color owner, KadokaRandom& rng,
                                                      std::uint32_t miss_per_10000) const;

  private:
    /* {
      "責務": { "KadokaPerception": "盤面と持ち駒と手番を直接受け取って写す（after_move などの内部用）" },
      "引数": { "board": "写す盤面", "hands": "写す持ち駒", "side": "手番側の色" }
    } */
    KadokaPerception(Board board, Hands hands, Color side);

    [[nodiscard]] const Piece& piece_at(Square square) const;

    Board board_{};
    Hands hands_{};
    Color side_{Color::Black};
};

} // namespace kadoka::shogi::obake_kadoka
