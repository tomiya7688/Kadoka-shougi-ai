#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace kadoka::sequence {

/* {
  "責務": "SequenceSpec: 手の種類数と保持する最新手数を名前付きで指定し、系列化の設定を取り違えないようにする",
  "フィールド": {
    "action_count": "手の種類数（1以上）。トークンは手の id + 1 で表す",
    "max_length": "保持する最新手数（1以上）。既定の 128 は初期値で、Issue #245 の実データで決める"
  }
} */
struct SequenceSpec {
    std::size_t action_count = 0;
    std::size_t max_length = 128;
};

/* {
  "責務": "kPadToken: 埋め草のトークン値を表す。実際の手は id + 1 なので 0 は手に使われない",
  "補足": ["語彙サイズは action_count + 1 になる（埋め草を含む）"]
} */
inline constexpr std::uint32_t kPadToken = 0;

/* {
  "責務": "EncodedSequence: 系列化した手のトークン列と、実トークンを示すマスクを保持する",
  "フィールド": {
    "tokens": "長さ max_length のトークン列。古い手から並べ、末尾側を埋め草で埋める",
    "padding_mask": "長さ max_length。1 は実トークン、0 は埋め草",
    "real_length": "実トークンの数（0 以上 max_length 以下）。0 は開始局面のみを意味する"
  }
} */
struct EncodedSequence {
    std::vector<std::uint32_t> tokens;
    std::vector<std::uint8_t> padding_mask;
    std::size_t real_length = 0;
};

/* {
  "責務": "encode_history: 対局の手の並びを、最新 max_length 手のトークン列と埋め草マスクへ変換する",
  "処理": [
    "spec の値を検証する",
    "手が多い時は最新側の max_length 手だけを残す",
    "手の id を id + 1 のトークンにし、末尾側を kPadToken で埋める"
  ],
  "引数": {
    "spec": "手の種類数と保持手数",
    "actions": "古い手から並んだ手の id の列（各値は action_count 未満）"
  },
  "戻り値": "EncodedSequence。actions が空なら real_length は 0",
  "エラー": {
    "std::invalid_argument": "action_count または max_length が 0、または手の id が action_count 以上のとき"
  },
  "補足": ["切り詰めは古い手を捨てる方向のみ。実トークンは先頭から連続して並ぶ"]
} */
EncodedSequence encode_history(const SequenceSpec& spec, std::span<const std::uint32_t> actions);

/* {
  "責務": "causal_attention_mask: 因果的注意マスクを作る。各位置は自分以前かつ実トークンの位置だけを見られる",
  "処理": [
    "行 i、列 j について j <= i かつ j < real_length なら 1 にする",
    "行と列は max_length 次の正方行列を行優先で並べる"
  ],
  "引数": {
    "encoded": "encode_history の結果"
  },
  "戻り値": "長さ max_length * max_length のマスク。index は i * max_length + j",
  "副作用": "なし",
  "補足": ["埋め草の位置の行も実トークンを見るため、全て 0 の行は作らない（softmax で NaN にならない）"]
} */
std::vector<std::uint8_t> causal_attention_mask(const EncodedSequence& encoded);

/* {
  "責務": "next_move_nll: 次の手の確率分布から、正解の手の負の対数尤度を求める",
  "処理": [
    "分布の長さが手の種類数と一致し、各値が有限かつ 0 以上で、合計が 1 に近いかを検査する",
    "正解の確率を下限 1e-12 で切り上げてから -log を取る"
  ],
  "引数": {
    "probabilities": "次の手の確率分布（長さ action_count）",
    "target": "正解の手の id（action_count 未満）"
  },
  "戻り値": "負の対数尤度（0 以上）",
  "副作用": "なし",
  "エラー": {
    "std::invalid_argument": "分布が空、値が非有限または負、合計が 1 から 1e-6 を超えて離れる、または target が範囲外のとき"
  },
  "補足": [
    "下限 1e-12 は既存の数値許容差（ai_league の rating_store）と同じ桁。根拠は Issue #245 の設計書に記す",
    "合計の許容 1e-6 は float32 からの変換の丸めを許すための値（Issue #245）"
  ]
} */
double next_move_nll(std::span<const double> probabilities, std::size_t target);

/* {
  "責務": "mean_next_move_nll: 複数の局面の次の手の負の対数尤度を平均する",
  "処理": [
    "targets が空、または確率の行列の大きさが targets.size() * action_count と合わないなら拒否する",
    "各行を next_move_nll で評価して平均する"
  ],
  "引数": {
    "action_count": "手の種類数（1以上）",
    "probabilities": "行優先の確率行列。行ごとに長さ action_count の分布を並べる",
    "targets": "各行の正解の手の id"
  },
  "戻り値": "行の平均負の対数尤度",
  "副作用": "なし",
  "エラー": {
    "std::invalid_argument": "action_count が 0、targets が空、大きさが合わない、または next_move_nll の検査に失敗したとき"
  }
} */
double mean_next_move_nll(std::size_t action_count, std::span<const double> probabilities,
                          std::span<const std::size_t> targets);

} // namespace kadoka::sequence
