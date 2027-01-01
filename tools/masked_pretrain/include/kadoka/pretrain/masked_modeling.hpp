#pragma once

#include <cstddef>
#include <cstdint>
#include <limits>
#include <span>
#include <vector>

namespace kadoka::pretrain {

/* { "責務": {"Token": "系列の1要素。盤面・牌・着手を整数IDへ写した値を表す（符号化の詳細は依存先の仕様に従う）"} } */
using Token = std::uint32_t;

/* {
  "責務": {"MaskingPolicy": "隠す位置の確率・最低数・マスク記号を設定する"},
  "フィールド": {
    "mask_probability": "各位置を隠す確率。有限かつ0以上1以下",
    "min_masked_count": "隠す位置の最低数。系列長以下であること",
    "mask_token": "隠した位置に置く記号。入力系列の要素と衝突してはならない"
  },
  "補足": [
    "既定値の0.15は、マスク化言語モデルで一般的な確率であり、本リポジトリの既存実装から取った値ではない。確定は学習基盤の実装時に行う（未確定、依存: 学習基盤）",
    "最低数1は、損失の分母が0になる系列を作らないための既定値"
  ]
} */
struct MaskingPolicy {
    double mask_probability = 0.15;
    std::size_t min_masked_count = 1;
    Token mask_token = std::numeric_limits<Token>::max();
};

/* {
  "責務": {"MaskedSequence": "マスク済みの入力系列と、隠した位置・正解の対応を1組で保持する"},
  "フィールド": {
    "tokens": "隠した位置を mask_token に置き換えた入力系列",
    "masked_positions": "隠した位置の昇順一覧",
    "targets": "masked_positions と同じ順の正解トークン"
  },
  "副作用": {"なし": "値の型であり、外部状態を変更しない"}
} */
struct MaskedSequence {
    std::vector<Token> tokens;
    std::vector<std::size_t> masked_positions;
    std::vector<Token> targets;
};

/* {
  "責務": {"MaskedLoss": "隠した位置の予測と正解の不一致率を、件数つきで保持する"},
  "フィールド": {
    "loss": "不一致件数を隠した件数で割った値。0以上1以下",
    "masked_count": "評価に使った隠した位置の件数",
    "mismatch_count": "正解と一致しなかった件数"
  },
  "補足": ["交差エントロピーは確率分布の出力が必要なため、学習基盤の実装後に別関数として追加する（未実装、依存: 学習基盤）"]
} */
struct MaskedLoss {
    double loss = 0.0;
    std::size_t masked_count = 0;
    std::size_t mismatch_count = 0;
};

/* {
  "責務": {"select_mask_positions": "seedで決まる再現可能な乱数により、隠す位置を系列から選ぶ"},
  "処理": [
    "1: 系列長と方針の値を検証する",
    "2: mt19937_64 を seed で初期化し、各位置を確率 mask_probability で独立に選ぶ",
    "3: 選んだ数が min_masked_count に届かなければ、未選択の位置から剰余偏りのない一様抽選で補う",
    "4: 位置を昇順に整列して返す"
  ],
  "引数": {
    "length": "系列の長さ。1以上であること",
    "seed": "再現用の乱数初期値。同じ入力と同じ seed なら同じ結果になる",
    "policy": "マスクの確率・最低数"
  },
  "戻り値": {"positions": "隠す位置の昇順一覧。重複はなく、すべて length 未満"},
  "エラー": {
    "invalid_argument": "length が0、確率が有限でない、または0から1の外、または min_masked_count が length を超える"
  },
  "副作用": {"なし": "乱数状態は関数内の生成器にだけ存在し、外部へ残らない"},
  "補足": ["乱数の変換は標準の分布関数を使わず、mt19937_64 の出力から自前で行う。処理系が違っても同じ結果になるようにするため"]
} */
[[nodiscard]] std::vector<std::size_t> select_mask_positions(std::size_t length, std::uint64_t seed,
                                                             const MaskingPolicy& policy = {});

/* {
  "責務": {"make_masked_sequence": "系列の一部を隠し、隠した位置と正解を記録したMaskedSequenceを作る"},
  "処理": [
    "1: 入力系列が空でなく、mask_token と衝突する要素を含まないことを検証する",
    "2: select_mask_positions で隠す位置を決める",
    "3: 隠した位置を mask_token に置き換え、正解を targets へ写す"
  ],
  "引数": {
    "tokens": "正解となる元の系列。空であってはならない",
    "seed": "隠す位置を決める乱数初期値",
    "policy": "マスクの確率・最低数・マスク記号"
  },
  "戻り値": {"sequence": "マスク済み入力、隠した位置、正解の組"},
  "エラー": {
    "invalid_argument": "系列が空、mask_token と同じ要素がある、または方針の値が不正"
  },
  "副作用": {"なし": "入力系列は変更せず、結果を新しい値として返す"},
  "補足": ["隠す位置を決める前に系列を検証するため、不正入力で乱数を消費しない"]
} */
[[nodiscard]] MaskedSequence make_masked_sequence(std::span<const Token> tokens, std::uint64_t seed,
                                                  const MaskingPolicy& policy = {});

/* {
  "責務": {"make_observed_masked_sequence": "観測できない位置を入力にも正解にも残さないように、観測できる位置だけから隠す位置を選ぶ"},
  "処理": [
    "1: 系列の検証と、観測できる位置の数が min_masked_count 以上であることを確かめる",
    "2: 観測できる位置の中から、seed と方針で隠す位置を選ぶ",
    "3: 入力は観測できる位置の値だけを残し、それ以外の位置を mask_token に置く",
    "4: 隠した位置の正解を targets へ写し、入力の該当位置を mask_token に置き換える"
  ],
  "引数": {
    "tokens": "元の系列。観測できない位置の値は読まれず、結果にも残らない",
    "observable": "tokens と同じ長さ。true の位置だけ観測でき、隠す対象と正解になりうる",
    "seed": "隠す位置を決める乱数初期値",
    "policy": "マスクの確率・最低数・マスク記号"
  },
  "戻り値": {"sequence": "マスク済み入力、隠した位置（観測できる位置だけ）、正解の組"},
  "エラー": {
    "invalid_argument": "系列が空、observable の長さが一致しない、観測できる位置の値が mask_token と同じ、観測できる位置が最低数に届かない、または方針の値が不正な場合"
  },
  "副作用": {"なし": "入力を変更せず、結果を新しい値として返す"},
  "補足": [
    "麻雀のように観測できない情報を含む系列で、山や他家の手牌が学習の入力・正解に混ざらないようにするための純粋な検査（隠れ情報の扱い）",
    "どの位置が観測できるかは呼び出し側が決める。Core からの観測範囲の算出は依存先の実装で行う（未実装、依存: Core）"
  ]
} */
[[nodiscard]] MaskedSequence make_observed_masked_sequence(std::span<const Token> tokens,
                                                           const std::vector<bool>& observable, std::uint64_t seed,
                                                           const MaskingPolicy& policy = {});

/* {
  "責務": {"masked_match_loss": "隠した位置の予測が正解と一致しない割合を損失として返す"},
  "処理": [
    "1: 予測の件数が入力系列と一致することを検証する",
    "2: 隠した位置だけを取り出し、正解と比べて不一致を数える",
    "3: 不一致件数を隠した件数で割った値を返す"
  ],
  "引数": {
    "masked": "make_masked_sequence が作った系列",
    "predictions": "入力系列と同じ長さの予測トークン。隠していない位置の値は無視する"
  },
  "戻り値": {"result": "損失と件数の組"},
  "エラー": {
    "invalid_argument": "予測の件数が一致しない、隠した位置が無い、または正解と隠した位置の件数が食い違う"
  },
  "副作用": {"なし": "入力を変更しない"},
  "補足": ["0-1損失の不一致率であり、確率出力を使う損失は未実装（依存: 学習基盤）"]
} */
[[nodiscard]] MaskedLoss masked_match_loss(const MaskedSequence& masked, std::span<const Token> predictions);

} // namespace kadoka::pretrain
