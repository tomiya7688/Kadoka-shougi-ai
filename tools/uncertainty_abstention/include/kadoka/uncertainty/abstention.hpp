#pragma once

namespace kadoka::uncertainty {

/* {
  "責務": "Route: 不確かさから決まる3択の行き先（指す・棄権・上位へ回す）を表す",
  "処理": "値を列挙するだけで、判定処理は持たない",
  "引数": "なし",
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "なし",
  "補足": "Act は指す、Abstain は判断を保留する、Escalate は上位の判断（追加探索など）へ回すことを表す。保留は対局放棄ではない。"
} */
enum class Route { Act, Abstain, Escalate };

/* {
  "責務": "AbstentionThresholds: 棄権閾値と上位閾値の組を、生成時に検査して保持する",
  "処理": [
    "1: 両閾値が有限かつ0以上1以下であることを検査する",
    "2: 棄権閾値が上位閾値以下であることを検査する",
    "3: 検査を通った値だけを保持する"
  ],
  "引数": "なし（既定値を持たず、生成時に呼び出し側が両方を必ず指定する）",
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "閾値が無効な場合は std::invalid_argument",
  "補足": "既定値は置かない。値は Issue #300 の実測後に呼び出し側が決める。"
} */
class AbstentionThresholds {
  public:
    /* {
      "責務": "AbstentionThresholds: 無効な閾値の組を、呼び出し側へ明示させずに作ることを防ぐ",
      "処理": "既定コンストラクタを削除し、引数なしの生成をコンパイル時に拒否する",
      "引数": "なし",
      "戻り値": "なし",
      "副作用": "なし",
      "エラー": "なし",
      "補足": "AbstentionThresholds{} と書くと必ずコンパイルエラーになる。"
    } */
    AbstentionThresholds() = delete;

    /* {
      "責務": "AbstentionThresholds: 棄権閾値と上位閾値を検査して保持する",
      "処理": [
        "1: abstain_threshold が有限かつ0以上1以下か検査する",
        "2: escalate_threshold が有限かつ0以上1以下か検査する",
        "3: abstain_threshold が escalate_threshold 以下か検査する",
        "4: 両値を保持する"
      ],
      "引数": [
        "abstain_threshold: 不確かさがこの値以上なら棄権の対象とする閾値 (0以上1以下)",
        "escalate_threshold: 不確かさがこの値以上なら上位へ回す閾値 (0以上1以下、棄権閾値以上)"
      ],
      "戻り値": "なし",
      "副作用": "なし",
      "エラー": "閾値が無効、または棄権閾値が上位閾値より大きい場合は std::invalid_argument",
      "補足": "両閾値が等しい場合、棄権の帯は空になる。"
    } */
    AbstentionThresholds(double abstain_threshold, double escalate_threshold);

    /* {
      "責務": "abstain_threshold: 棄権閾値を返す",
      "処理": "保持している棄権閾値を返す",
      "引数": "なし",
      "戻り値": "棄権閾値（0以上1以下）",
      "副作用": "なし",
      "エラー": "なし",
      "補足": "なし"
    } */
    [[nodiscard]] double abstain_threshold() const noexcept;

    /* {
      "責務": "escalate_threshold: 上位閾値を返す",
      "処理": "保持している上位閾値を返す",
      "引数": "なし",
      "戻り値": "上位閾値（0以上1以下、棄権閾値以上）",
      "副作用": "なし",
      "エラー": "なし",
      "補足": "なし"
    } */
    [[nodiscard]] double escalate_threshold() const noexcept;

  private:
    // 棄権閾値（0以上1以下）。コンストラクタで検査済み。
    double abstain_threshold_;
    // 上位閾値（0以上1以下、棄権閾値以上）。コンストラクタで検査済み。
    double escalate_threshold_;
};

/* {
  "責務": "decide_route: 不確かさと閾値の組から、指す・棄権・上位へ回すの3択を決める",
  "処理": [
    "1: 不確かさが有限かつ0以上1以下か検査する",
    "2: 不確かさが棄権閾値未満なら Act を返す",
    "3: 不確かさが上位閾値未満なら Abstain を返す",
    "4: それ以外は Escalate を返す"
  ],
  "引数": [
    "uncertainty: 不確かさ（0以上1以下。ConfidenceResult::uncertainty と同じ向き）",
    "thresholds: 検査済みの棄権閾値と上位閾値"
  ],
  "戻り値": "Route（Act・Abstain・Escalate のいずれか）",
  "副作用": "なし",
  "エラー": "不確かさが非有限、または0未満・1超の場合は std::invalid_argument",
  "補足": "境界値は下側の帯に含める（棄権閾値ちょうどは Abstain、上位閾値ちょうどは Escalate）。同じ入力には必ず同じ結果を返す。"
} */
[[nodiscard]] Route decide_route(double uncertainty, const AbstentionThresholds& thresholds);

} // namespace kadoka::uncertainty
