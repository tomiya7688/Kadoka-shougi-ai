#pragma once

/* {
  "責務": "RandomAvoid の純粋な選択規則を提供する。明らかな悪手を除いた合法手から、seed で決まる一様抽選で1手を選ぶ",
  "依存": "kadoka_shogi_bad_move_evaluator（BadMoveEvaluation・BadMoveScore）。局面・対局・Core には依存しない"
} */

#include "kadoka/bad_move/bad_move_evaluator.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <random>
#include <string_view>

namespace kadoka::bad_move {

/* {
  "責務": "AvoidStrength: 悪手回避の強度の既定の段階。段階ごとに badness の閾値が決まる",
  "値": {
    "loose": "駒損が大きい手だけを悪手とみなす（閾値 0.9）",
    "standard": "金相当以上の駒損を悪手とみなす（閾値 0.5）",
    "strict": "駒損が1点でもあれば悪手とみなす（閾値 0.1）"
  }
} */
enum class AvoidStrength { loose, standard, strict };

/* {
  "責務": "avoid_threshold: 悪手回避の強度から、悪手とみなす badness の下限（未満を安全とする）を返す",
  "処理": "1: 強度ごとの既定の閾値を返す。値は avoid_threshold の定義を参照",
  "引数": {"strength": "悪手回避の強度"},
  "戻り値": "閾値（0 以上 1 以下の有限値。badness がこの値以上の手は悪手とみなす）",
  "副作用": "なし",
  "エラー": "なし"
} */
[[nodiscard]] double avoid_threshold(AvoidStrength strength) noexcept;

/* {
  "責務": "avoid_strength_name: 悪手回避の強度の表示名（ログと provenance の記録に使う）を返す",
  "処理": "1: 強度を英字の名前へ対応づける",
  "引数": {"strength": "悪手回避の強度"},
  "戻り値": "loose・standard・strict のいずれか",
  "副作用": "なし",
  "エラー": "なし"
} */
[[nodiscard]] std::string_view avoid_strength_name(AvoidStrength strength) noexcept;

/* {
  "責務": "RandomAvoidChoice: 1回の選択結果と、provenance に残す候補の情報を保持する",
  "フィールド": {
    "move": "選んだ合法手",
    "candidate_count": "安全候補（badness が閾値未満の手）の件数。least-bad に落ちた場合は 0",
    "least_bad_fallback": "安全候補が無く、badness が最小の手を選んだ場合は true"
  }
} */
struct RandomAvoidChoice {
    Move move{};
    std::size_t candidate_count = 0;
    bool least_bad_fallback = false;
};

/* {
  "責務": "RandomAvoidSelector: badness が閾値未満の安全候補から一様抽選で1手を選ぶ。安全候補が無ければ least-bad の手を選ぶ",
  "処理": {
    "1": "閾値と評価の値域を検査する",
    "2": "badness が閾値未満の手を安全候補とし、入力の順に集める",
    "3": "安全候補があれば seed の乱数で一様に1手選ぶ",
    "4": "安全候補が無ければ badness が最小の手を選ぶ（同点は入力で先の手）"
  },
  "フィールド": {
    "threshold_": "悪手とみなす badness の下限（0 以上 1 以下の有限値）",
    "rng_": "seed で初期化した決定的な乱数源。同じ seed と同じ入力列なら同じ結果になる"
  },
  "補足": "confidence は値域の検査だけに使い、選択には使わない（v1）。乱数の剰余は処理系に依存しない方式で引く"
} */
class RandomAvoidSelector final {
  public:
    /* {
      "責務": "RandomAvoidSelector: 閾値と seed を指定して選択器を作る",
      "処理": "1: 閾値が 0 以上 1 以下の有限値か確かめる 2: seed で乱数源を初期化する",
      "引数": {"unsafe_threshold": "悪手とみなす badness の下限", "seed": "乱数の seed"},
      "戻り値": "作った選択器",
      "副作用": "なし",
      "エラー": "閾値が非有限または範囲外なら std::invalid_argument"
    } */
    RandomAvoidSelector(double unsafe_threshold, std::uint64_t seed);

    /* {
      "責務": "RandomAvoidSelector: 強度の既定閾値と seed を指定して選択器を作る",
      "処理": "1: 強度から既定の閾値を求める 2: 閾値付きのコンストラクタへ委譲する",
      "引数": {"strength": "悪手回避の強度", "seed": "乱数の seed"},
      "戻り値": "作った選択器",
      "副作用": "なし",
      "エラー": "なし"
    } */
    RandomAvoidSelector(AvoidStrength strength, std::uint64_t seed);

    /* {
      "責務": "threshold: 使っている閾値を返す（provenance の記録に使う）",
      "戻り値": "悪手とみなす badness の下限",
      "副作用": "なし",
      "エラー": "なし"
    } */
    [[nodiscard]] double threshold() const noexcept;

    /* {
      "責務": "select: 評価の列から、閾値未満の安全候補の一様抽選で1手を選ぶ",
      "処理": "1: 各評価の値域（badness・confidence が有限かつ [0, 1]）を検査する 2: 空なら nullopt を返す 3: 安全候補があれば乱数で1つ選ぶ 4: 無ければ least-bad を選ぶ",
      "引数": {"evaluation": "合法手ごとの悪手評価。入力の順序が同点の扱いに使われる"},
      "戻り値": "選択結果。候補が空なら nullopt",
      "副作用": "乱数源の状態が進むことがある（安全候補がある場合）",
      "エラー": "評価の値が非有限または範囲外なら std::invalid_argument"
    } */
    [[nodiscard]] std::optional<RandomAvoidChoice> select(const BadMoveEvaluation& evaluation);

  private:
    double threshold_;
    std::mt19937_64 rng_;
};

} /* namespace kadoka::bad_move */
