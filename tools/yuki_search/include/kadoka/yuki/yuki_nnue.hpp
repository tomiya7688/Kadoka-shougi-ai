#pragma once

// {
//   責務: [雪の村の死神ユキムラ（Issue #305）の NNUE 評価を C++ で提供する。玉位置バケット付きの疎な特徴の抽出、整数の重み（kadoka.yuki_nnue.v1）の読込、make 時の差分更新（累積和）、整数の推論を行う],
//   依存: [kadoka_shogi_core（局面・着手）],
//   補足: [汎用の tools/alpha_beta には依存しない（NNUE / Alpha-Beta 汎用 Preset との分離）。特徴の番号付けは Python 側 tools/yuki/yuki_features.py と同一でなければならない]
// }

#include "kadoka/position.hpp"
#include "kadoka/types.hpp"

#include <array>
#include <cstdint>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace kadoka::yuki {

// 隠れ層の幅の上限（累積和を固定長配列で持つため）。
inline constexpr int kMaxHidden = 256;
// 玉位置バケットの数（3x3）。
inline constexpr int kKingBuckets = 9;
// 玉以外の駒種の数（歩〜飛の7種と成駒の6種）。
inline constexpr int kPieceKinds = 13;
// 盤上の特徴の総数。
inline constexpr int kBoardFeatures = 2 * kKingBuckets * 2 * kPieceKinds * 81;
// 持駒の特徴の総数（先後 x 7種 x 1〜18枚の温度計表現）。
inline constexpr int kHandFeatures = 2 * 7 * 18;
// 手番（後手番のとき有効）の特徴の番号。
inline constexpr int kSideFeature = kBoardFeatures + kHandFeatures;
// 玉位置に依存しない駒の位置の特徴（先手の向きの絶対位置。色 x 駒種13 x 81）の先頭の番号。少ない教師データでも駒の価値を学べるようにする。
inline constexpr int kPieceSquareBase = kSideFeature + 1;
// 玉位置に依存しない駒の位置の特徴の数。
inline constexpr int kPieceSquareFeatures = 2 * kPieceKinds * 81;
// 特徴の総数。
inline constexpr int kFeatureCount = kPieceSquareBase + kPieceSquareFeatures;
// 重みファイルの形式名。
inline constexpr const char* kNnueFormat = "kadoka.yuki_nnue.v1";
// 特徴集合の識別名（manifest に記録する）。
inline constexpr const char* kFeatureSetName = "kadoka.yuki_features.king_bucket9_psq.v1";

/*
{
  "責務": {
    "Network": "整数の NNUE 重みを保持する"
  },
  "フィールド": {
    "feature_count": "特徴数",
    "hidden_size": "隠れ層の幅",
    "qa": "clipped ReLU の上限",
    "feature_weights": "特徴ごとの重み（feature_count x hidden_size の平坦配列）",
    "feature_bias": "隠れ層のバイアス",
    "output_weights": "出力重み",
    "output_bias": "出力バイアス"
  }
}
*/
struct Network {
    int feature_count{0};
    int hidden_size{0};
    int qa{1};
    std::vector<std::int16_t> feature_weights{};
    std::vector<std::int16_t> feature_bias{};
    std::vector<std::int16_t> output_weights{};
    std::int32_t output_bias{0};
};

/*
{
  "責務": {
    "NnueError": "重みの読込・検査に失敗したことを表す"
  },
  "エラー": {
    "NnueError": "形式違い・範囲外・形の不一致のとき送出する"
  }
}
*/
class NnueError : public std::runtime_error {
  public:
    using std::runtime_error::runtime_error;
};

/*
{
  "責務": {
    "parse_network": "JSON 文字列から重みを読み、形と範囲を検査する"
  },
  "処理": [
    "JSON 文字列から重みを読み、形と範囲を検査する"
  ],
  "引数": {
    "json_text": "kadoka.yuki_nnue.v1 の JSON"
  },
  "戻り値": {
    "値": "検査済みの Network"
  },
  "エラー": {
    "parse_network": "NnueError"
  }
}
*/
[[nodiscard]] Network parse_network(std::string_view json_text);

/*
{
  "責務": {
    "load_network": "ファイルから重みを読む"
  },
  "処理": [
    "ファイルから重みを読む"
  ],
  "引数": {
    "path": "重みファイル"
  },
  "戻り値": {
    "値": "検査済みの Network"
  },
  "エラー": {
    "load_network": "読めない・不正なら NnueError"
  }
}
*/
[[nodiscard]] Network load_network(const std::string& path);

namespace simd {
// スカラー版と AVX2 版の核（結果は完全に一致する。テストが照合する）。
void add_row_scalar(std::int32_t* acc, const std::int16_t* row, int n, int sign);
void add_row_avx2(std::int32_t* acc, const std::int16_t* row, int n, int sign);
[[nodiscard]] std::int64_t dot_scalar(const std::int32_t* acc, const std::int16_t* weights, int n, int qa);
[[nodiscard]] std::int64_t dot_avx2(const std::int32_t* acc, const std::int16_t* weights, int n, int qa);
[[nodiscard]] bool avx2_available();
} // namespace simd

// この CPU で AVX2 を使えるか。
[[nodiscard]] bool simd_available();
// 推論で SIMD（AVX2）を使っているか。
[[nodiscard]] bool simd_enabled();
// 推論の SIMD の使用を切り替える（テストと比較用。AVX2 が無ければ常に無効）。
void set_simd_enabled(bool enabled);

/*
{
  "責務": {
    "make_seeded_network": "決定的な擬似乱数から、評価の挙動を確かめるための重みを作る（未学習の初期重み。棋力は無い）"
  },
  "処理": [
    "決定的な擬似乱数から、評価の挙動を確かめるための重みを作る（未学習の初期重み。棋力は無い）"
  ],
  "引数": {
    "hidden_size": "隠れ層の幅",
    "qa": "上限",
    "seed": "乱数種",
    "range": "重みの絶対値の上限"
  },
  "戻り値": {
    "値": "Network"
  }
}
*/
[[nodiscard]] Network make_seeded_network(int hidden_size, int qa, std::uint64_t seed, int range);

/*
{
  "責務": {
    "king_bucket": "玉の位置を3x3のバケット(0..8)にする"
  },
  "処理": [
    "玉の位置を3x3のバケット(0..8)にする"
  ],
  "引数": {
    "square": "玉の升",
    "viewer": "見る側（後手は盤を180度回す）"
  },
  "戻り値": {
    "値": "バケット番号"
  }
}
*/
[[nodiscard]] int king_bucket(shogi::Square square, shogi::Color viewer) noexcept;

/*
{
  "責務": {
    "collect_features": "局面から有効な特徴番号をすべて集める（全再計算の基準）"
  },
  "処理": [
    "局面から有効な特徴番号をすべて集める（全再計算の基準）"
  ],
  "引数": {
    "position": "局面"
  },
  "戻り値": {
    "値": "昇順の特徴番号"
  }
}
*/
[[nodiscard]] std::vector<int> collect_features(const shogi::Position& position);

/*
{
  "責務": {
    "AccumulatorState": "隠れ層の累積和と、玉位置バケットなど差分更新に必要な状態を保持する"
  },
  "フィールド": {
    "values": "隠れ層の和",
    "king_bucket": "先後の玉バケット(-1は玉なし)"
  }
}
*/
struct AccumulatorState {
    std::array<std::int32_t, kMaxHidden> values{};
    std::array<int, 2> king_bucket{-1, -1};
};

/*
{
  "責務": {
    "NnueEvaluator": "重みを使って累積和の作り直し・差分更新・評価を行う"
  }
}
*/
class NnueEvaluator {
  public:
    /*
    {
      "責務": {
        "NnueEvaluator": "重みを受け取る"
      },
      "処理": [
        "重みを受け取る"
      ],
      "引数": {
        "network": "検査済みの重み"
      },
      "戻り値": [],
      "エラー": {
        "NnueEvaluator": "hidden_size が kMaxHidden を超えるなら NnueError"
      }
    }
    */
    explicit NnueEvaluator(Network network);

    /*
    {
      "責務": {
        "network": "重みを返す"
      },
      "処理": [
        "重みを返す"
      ],
      "引数": {},
      "戻り値": {
        "値": "保持している重み"
      }
    }
    */
    [[nodiscard]] const Network& network() const noexcept {
        return network_;
    }

    /*
    {
      "責務": {
        "refresh": "局面から累積和を全再計算する"
      },
      "処理": [
        "局面から累積和を全再計算する"
      ],
      "引数": {
        "position": "局面",
        "state": "更新する累積和"
      },
      "戻り値": []
    }
    */
    void refresh(const shogi::Position& position, AccumulatorState& state) const;

    /*
    {
      "責務": {
        "apply_move": "着手に対する累積和の差分更新を行う。玉がバケットをまたぐときだけ全再計算する"
      },
      "処理": [
        "駒の除去と追加",
        "持駒の温度計の更新",
        "手番の特徴の切替"
      ],
      "引数": {
        "before": "着手前の局面",
        "move": "着手",
        "after": "着手後の局面",
        "state": "着手前の累積和（着手後へ更新される）"
      },
      "戻り値": {
        "値": "全再計算したら true"
      }
    }
    */
    bool apply_move(const shogi::Position& before, const shogi::Move& move, const shogi::Position& after,
                    AccumulatorState& state) const;

    /*
    {
      "責務": {
        "toggle_side": "手番の特徴だけを反転する（null move 用）"
      },
      "処理": [
        "手番の特徴だけを反転する（null move 用）"
      ],
      "引数": {
        "state": "累積和",
        "current_side": "反転前の手番"
      },
      "戻り値": []
    }
    */
    void toggle_side(AccumulatorState& state, shogi::Color current_side) const;

    /*
    {
      "責務": {
        "raw_score": "累積和から先手視点の整数スコアを返す"
      },
      "処理": [
        "累積和から先手視点の整数スコアを返す"
      ],
      "引数": {
        "state": "累積和"
      },
      "戻り値": {
        "値": "qa 倍の単位のスコア"
      }
    }
    */
    [[nodiscard]] std::int64_t raw_score(const AccumulatorState& state) const;

    /*
    {
      "責務": {
        "evaluate_cp": "累積和から手番側の視点の cp を返す"
      },
      "処理": [
        "累積和から手番側の視点の cp を返す"
      ],
      "引数": {
        "state": "累積和",
        "side": "手番"
      },
      "戻り値": {
        "値": "cp（四捨五入、±100000 に収める）"
      }
    }
    */
    [[nodiscard]] int evaluate_cp(const AccumulatorState& state, shogi::Color side) const;

  private:
    /*
    {
      "責務": {
        "add_row": "1特徴の行を足し引きする"
      },
      "処理": [
        "1特徴の行を足し引きする"
      ],
      "引数": {
        "state": "累積和",
        "feature": "特徴番号",
        "sign": "+1 か -1"
      },
      "戻り値": []
    }
    */
    void add_row(AccumulatorState& state, int feature, int sign) const;
    /*
    {
      "責務": {
        "toggle_piece": "盤上の駒1つ分の特徴（両視点）を足し引きする"
      },
      "処理": [
        "盤上の駒1つ分の特徴（両視点）を足し引きする"
      ],
      "引数": {
        "state": "累積和",
        "piece": "駒",
        "square": "升",
        "sign": "+1 か -1"
      },
      "戻り値": []
    }
    */
    void toggle_piece(AccumulatorState& state, const shogi::Piece& piece, shogi::Square square, int sign) const;

    Network network_;
};

/*
{
  "責務": {
    "board_feature_index": "盤上の駒1つの特徴番号を返す（玉は特徴を持たない）"
  },
  "処理": [
    "盤上の駒1つの特徴番号を返す（玉は特徴を持たない）"
  ],
  "引数": {
    "viewer": "見る側",
    "bucket": "見る側の玉バケット",
    "piece": "駒",
    "square": "升"
  },
  "戻り値": {
    "値": "特徴番号。玉なら -1"
  }
}
*/
[[nodiscard]] int board_feature_index(shogi::Color viewer, int bucket, const shogi::Piece& piece,
                                      shogi::Square square) noexcept;

/*
{
  "責務": {
    "piece_square_feature_index": "玉位置に依存しない駒の位置の特徴番号を返す（玉は特徴を持たない）"
  },
  "処理": [
    "玉位置に依存しない駒の位置の特徴番号を返す（玉は特徴を持たない）"
  ],
  "引数": {
    "piece": "駒",
    "square": "升（先手の向きの絶対位置）"
  },
  "戻り値": {
    "値": "特徴番号。玉なら -1"
  }
}
*/
[[nodiscard]] int piece_square_feature_index(const shogi::Piece& piece, shogi::Square square) noexcept;

/*
{
  "責務": {
    "hand_feature_index": "持駒の温度計の特徴番号を返す"
  },
  "処理": [
    "持駒の温度計の特徴番号を返す"
  ],
  "引数": {
    "owner": "持ち主",
    "type": "駒種（歩〜飛）",
    "nth": "1〜18枚目"
  },
  "戻り値": {
    "値": "特徴番号"
  }
}
*/
[[nodiscard]] int hand_feature_index(shogi::Color owner, shogi::PieceType type, int nth) noexcept;

} // namespace kadoka::yuki
