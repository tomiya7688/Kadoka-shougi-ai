#pragma once

#include "kadoka/obake_kadoka/kadoka_candidate_generator.hpp"
#include "kadoka/types.hpp"

#include <cstdint>
#include <map>
#include <optional>
#include <tuple>

namespace kadoka::shogi::obake_kadoka {

/* {
  "責務": { "KadokaHypothesisKey": "成功・失敗の経験を一般化して束ねる鍵。局面の絶対位置は含めない" },
  "フィールド": {
    "piece": "駒の種類（成駒は成駒として別扱い）",
    "drop": "打つ手か",
    "file_delta": "移動の筋の差を -2〜2 に丸めた値",
    "forward_delta": "手番から見た段の差を -2〜2 に丸めた値",
    "distance_bucket": "移動距離を 0〜3 に丸めた値（打つ手は0）",
    "capture": "取れそうに見えた手か",
    "promote_attempt": "成りを付けた手か"
  },
  "補足": [
    "「この駒でこの方向は怒られやすい」程度の粗い推定に対応する",
    "絶対座標を入れないことで、一局の中で別の場所へ一般化できる"
  ]
} */
struct KadokaHypothesisKey {
    PieceType piece{PieceType::None};
    bool drop{false};
    int file_delta{0};
    int forward_delta{0};
    int distance_bucket{0};
    bool capture{false};
    bool promote_attempt{false};

    /* {
      "責務": { "operator<": "鍵の順序を定義し、std::map の添字に使えるようにする" },
      "引数": { "rhs": "比較する相手の鍵" },
      "戻り値": { "less": "自分の方が小さければ true" }
    } */
    [[nodiscard]] bool operator<(const KadokaHypothesisKey& rhs) const {
        return as_tuple() < rhs.as_tuple();
    }

    /* {
      "責務": { "as_tuple": "鍵の各項目を順序付きの組にする" },
      "戻り値": { "tuple": "比較用の組" }
    } */
    [[nodiscard]] std::tuple<int, bool, int, int, int, bool, bool> as_tuple() const {
        return {static_cast<int>(piece), drop, file_delta, forward_delta, distance_bucket, capture, promote_attempt};
    }
};

/* {
  "責務": { "KadokaHypothesisStat": "1つの鍵に対する成功と拒否の回数を保持する" },
  "フィールド": {
    "accepts": "Core に受理された回数",
    "rejects": "Core に拒否された回数"
  }
} */
struct KadokaHypothesisStat {
    std::uint32_t accepts{0};
    std::uint32_t rejects{0};
};

/* {
  "責務": { "KadokaEpisodeMemory": "一局の中で、Core の受理と拒否の経験から粗いルール推定を覚える。初期局面の出現（新しい対局の開始）で完全に空へ戻す（仕様は設計書の記憶の初期化）" },
  "フィールド": {
    "stats": "鍵ごとの成功と拒否の回数（決定的な順序の map）"
  },
  "処理": [
    "受理された手の鍵の成功回数を増やす",
    "拒否された手の鍵の拒否回数を増やす",
    "鍵の経験から -100〜100 の好みを計算する"
  ],
  "副作用": { "stats": "受理・拒否のたびに回数を増やす。reset で空にする" },
  "補足": [
    "永続学習ではなく、対局ごとに破棄する短期記憶（#216 の非目標）",
    "みかん等の無駄な推論は、この記憶へ一切書き込まない（KadokaDistraction と分離）",
    "失敗を100%禁止にせず、好みは減点として扱い、探索の抽選で減点を無視できる（KadokaBrain 側）"
  ]
} */
class KadokaEpisodeMemory {
  public:
    /* {
      "責務": { "reset": "記憶をすべて破棄する（対局開始・終局時）" },
      "処理": ["鍵ごとの統計を空にする"],
      "副作用": { "stats": "全件を削除する" }
    } */
    void reset();

    /* {
      "責務": { "record_accepted": "受理された候補の経験を1つ加える" },
      "処理": ["候補から鍵を作る", "その鍵の成功回数を1増やす"],
      "引数": { "candidate": "受理された候補" },
      "副作用": { "stats": "成功回数を増やす" }
    } */
    void record_accepted(const KadokaCandidate& candidate);

    /* {
      "責務": { "record_rejected": "拒否された候補の経験を1つ加える" },
      "処理": ["候補から鍵を作る", "その鍵の拒否回数を1増やす"],
      "引数": { "candidate": "拒否された候補" },
      "副作用": { "stats": "拒否回数を増やす" }
    } */
    void record_rejected(const KadokaCandidate& candidate);

    /* {
      "責務": { "preference": "候補の鍵に対する好みを -100〜100 の整数で返す" },
      "処理": [
        "経験が無ければ0を返す",
        "(成功-拒否)*100 を (成功+拒否+1) で割る（整数除算）"
      ],
      "引数": { "candidate": "評価する候補" },
      "戻り値": { "preference": "正なら成功寄り、負なら拒否寄り。0は経験なし" },
      "補足": ["既知の鍵に限らず、経験が少ない鍵ほど0に近い値になる"]
    } */
    [[nodiscard]] int preference(const KadokaCandidate& candidate) const;

    /* {
      "責務": { "find": "候補の鍵に対応する統計を返す（trace 用）" },
      "引数": { "candidate": "調べる候補" },
      "戻り値": { "stat": "統計。経験が無ければ empty" }
    } */
    [[nodiscard]] std::optional<KadokaHypothesisStat> find(const KadokaCandidate& candidate) const;

    /* {
      "責務": { "entry_count": "覚えている鍵の数を返す" },
      "戻り値": { "count": "鍵の数" }
    } */
    [[nodiscard]] std::size_t entry_count() const noexcept {
        return stats_.size();
    }

    /* {
      "責務": { "key_of": "候補から推定の鍵を作る" },
      "処理": [
        "移動の筋・段の差を -2〜2 に丸める",
        "移動距離を 0〜3 に丸める（打つ手は0）",
        "成り・取れる・駒の種類を写す"
      ],
      "引数": { "candidate": "鍵を作る候補" },
      "戻り値": { "key": "作った鍵" }
    } */
    [[nodiscard]] static KadokaHypothesisKey key_of(const KadokaCandidate& candidate);

  private:
    std::map<KadokaHypothesisKey, KadokaHypothesisStat> stats_{};
};

} // namespace kadoka::shogi::obake_kadoka
