#pragma once

/*
{
  "責務": { "static_machine": "合法手の中から着手前後の盤面特徴の変化量（StaticFootprint）が最小の手をargminで選ぶ公式AIの最初の単位と、累積変化量・強制変化量・Pure/Reference の識別名を提供する" },
  "補足": [
    "依存: 標準ライブラリのみ（Core には依存しない）",
    "BoardDelta は #359 の契約（10成分）ではなく、本単位用の4成分の最小契約。#359 の BoardDeltaEvaluator と Core の盤面 adapter への接続は未実装（依存: kadoka_shogi_dynamic_machine の extract_features と Core の Position）"
  ]
}
*/

#include <array>
#include <cstddef>
#include <optional>
#include <span>
#include <string>
#include <string_view>

namespace kadoka::static_machine {

/*
{
  "責務": { "BoardFeatures": "局面の特徴量の1時点分を保持する（呼び出し側が正規化して渡す）" },
  "フィールド": {
    "piece_placement": "駒配置の特徴量（0以上の有限値）",
    "material": "駒割・持駒の特徴量（0以上の有限値）",
    "control_map": "利きの特徴量（0以上の有限値）",
    "mobility": "合法手数などの機動力の特徴量（0以上の有限値）"
  },
  "副作用": "なし"
}
*/
struct BoardFeatures {
    double piece_placement = 0.0;
    double material = 0.0;
    double control_map = 0.0;
    double mobility = 0.0;
};

/*
{
  "責務": { "BoardDelta": "着手前後の特徴量の各成分の絶対差を保持する（#359 の契約との接続は未実装。依存: #359 の BoardDeltaEvaluator）" },
  "フィールド": {
    "piece_placement": "駒配置の変化量",
    "material": "駒割・持駒の変化量",
    "control_map": "利きの変化量",
    "mobility": "機動力の変化量"
  },
  "補足": ["いずれも0以上の有限値"],
  "副作用": "なし"
}
*/
struct BoardDelta {
    double piece_placement = 0.0;
    double material = 0.0;
    double control_map = 0.0;
    double mobility = 0.0;
};

/*
{
  "責務": { "StaticWeights": "BoardDelta の各成分に掛ける重みを保持する" },
  "フィールド": {
    "piece_placement": "駒配置の重み（0以上の有限値）",
    "material": "駒割・持駒の重み（0以上の有限値）",
    "control_map": "利きの重み（0以上の有限値）",
    "mobility": "機動力の重み（0以上の有限値）"
  },
  "補足": ["既定値は全成分1.0。同じ尺度の特徴量を前提にした固定の初期値で、実測後に見直す（実測の Issue: #360）"],
  "副作用": "なし"
}
*/
struct StaticWeights {
    double piece_placement = 1.0;
    double material = 1.0;
    double control_map = 1.0;
    double mobility = 1.0;
};

/*
{
  "責務": { "StaticCandidate": "1つの合法手について、その手を指した後の特徴量と手の識別キーを保持する" },
  "フィールド": {
    "move_key": "正準の手順序に使う手の識別子（例: USI表記）",
    "after": "着手後の局面の特徴量"
  },
  "副作用": "なし"
}
*/
struct StaticCandidate {
    std::string move_key;
    BoardFeatures after;
};

/*
{
  "責務": { "StaticSelection": "argmin で選ばれた候補の位置と、そのStaticFootprintを保持する" },
  "フィールド": {
    "index": "候補列の中の位置",
    "footprint": "選ばれた候補のStaticFootprint"
  },
  "副作用": "なし"
}
*/
struct StaticSelection {
    std::size_t index = 0;
    double footprint = 0.0;
};

/*
{
  "責務": { "CumulativeFootprint": "指した手のStaticFootprintを順に足し込み、対局全体の累積変化量（Σ StaticFootprint(move)）を保持する" },
  "フィールド": {
    "total_": "これまでのStaticFootprintの合計",
    "plies_": "足し込んだ手数"
  },
  "処理": ["add で0以上の有限値を検査して合計と手数に加える", "total と plies で現在値を返す"],
  "副作用": "add は内部の合計と手数を更新する",
  "エラー": { "std::invalid_argument": "add に負または非有限の値が渡されたとき（状態は変わらない）" }
}
*/
class CumulativeFootprint {
  public:
    /*
    {
      "責務": { "add": "1手分のStaticFootprintを累積に加える" },
      "処理": ["footprint が0以上の有限値か検査する", "合計に加え、手数を1増やす"],
      "引数": { "footprint": "加える1手分のStaticFootprint" },
      "戻り値": [],
      "副作用": "合計と手数を更新する",
      "エラー": { "std::invalid_argument": "footprint が負または非有限のとき" }
    }
    */
    void add(double footprint);

    /*
    {
      "責務": { "total": "累積のStaticFootprintの合計を返す" },
      "引数": {},
      "戻り値": { "total": "加えた全手のStaticFootprintの合計（未追加なら0）" },
      "副作用": "なし",
      "エラー": "なし"
    }
    */
    [[nodiscard]] double total() const noexcept;

    /*
    {
      "責務": { "plies": "累積に加えた手数を返す" },
      "引数": {},
      "戻り値": { "plies": "add を呼んだ回数" },
      "副作用": "なし",
      "エラー": "なし"
    }
    */
    [[nodiscard]] std::size_t plies() const noexcept;

  private:
    double total_ = 0.0;
    std::size_t plies_ = 0;
};

/*
{
  "責務": { "board_delta": "着手前後の特徴量の各成分の絶対差を求める" },
  "処理": ["各成分の入力を検査する", "成分ごとに after と before の差の絶対値を取る"],
  "引数": {
    "before": "着手前の特徴量",
    "after": "着手後の特徴量"
  },
  "戻り値": { "delta": "成分ごとの変化量" },
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "いずれかの成分が負または非有限のとき" }
}
*/
[[nodiscard]] BoardDelta board_delta(const BoardFeatures& before, const BoardFeatures& after);

/*
{
  "責務": { "static_footprint": "BoardDelta を重み付きで合計し、1手分の StaticFootprint を求める" },
  "処理": ["重みが0以上の有限値か検査する", "各成分に重みを掛けて合計する"],
  "引数": {
    "delta": "変化量",
    "weights": "各成分の重み"
  },
  "戻り値": { "footprint": "StaticFootprint（小さいほど静かな手）" },
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "重みが負または非有限のとき" }
}
*/
[[nodiscard]] double static_footprint(const BoardDelta& delta, const StaticWeights& weights);

/*
{
  "責務": { "select_static_move": "合法手の候補から、StaticFootprint が最小の手を argmin で選ぶ" },
  "処理": [
    "重みと全候補の特徴量を検査する",
    "各候補の BoardDelta と StaticFootprint を求める",
    "StaticFootprint 昇順、駒配置の変化量昇順、move_key 昇順、候補の位置昇順で最小を選ぶ"
  ],
  "引数": {
    "before": "着手前の特徴量",
    "candidates": "合法手の候補列",
    "weights": "各成分の重み"
  },
  "戻り値": { "selection": "選ばれた候補の位置と StaticFootprint。候補が空なら nullopt" },
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "重み・特徴量が不正なとき" }
}
*/
[[nodiscard]] std::optional<StaticSelection> select_static_move(const BoardFeatures& before,
                                                                std::span<const StaticCandidate> candidates,
                                                                const StaticWeights& weights = StaticWeights{});

/*
{
  "責務": { "forced_change": "局面の強制変化量（min_a BoardDelta(s,a)）を求める。唯一手や王手対応などで、どの手を選んでも大きな変化しか選べない局面ほど高くなる" },
  "処理": ["select_static_move で最小の StaticFootprint を選ぶ", "その値を返す"],
  "引数": {
    "before": "着手前の特徴量",
    "candidates": "合法手の候補列",
    "weights": "各成分の重み"
  },
  "戻り値": { "change": "候補の中の最小 StaticFootprint。候補が空なら nullopt" },
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "重み・特徴量が不正なとき" }
}
*/
[[nodiscard]] std::optional<double> forced_change(const BoardFeatures& before,
                                                  std::span<const StaticCandidate> candidates,
                                                  const StaticWeights& weights = StaticWeights{});

/*
{
  "責務": { "EvaluatedStaticCandidate": "合法手の候補に、強さガード用の評価値を添えて保持する" },
  "フィールド": {
    "candidate": "手の識別子と着手後の特徴量",
    "eval": "その手の評価値（大きいほど良い。単位は呼び出し側が統一する）"
  },
  "補足": ["評価値の出所（Core の評価・探索）は後続単位。本単位は値を受け取るだけ（依存: Core の評価）"],
  "副作用": "なし"
}
*/
struct EvaluatedStaticCandidate {
    StaticCandidate candidate;
    double eval = 0.0;
};

/*
{
  "責務": { "select_strength_guarded_static_move": "評価値が最良値から epsilon 以内の候補に限り、その中で StaticFootprint が最小の手を argmin で選ぶ（strength-guard variant）" },
  "処理": [
    "epsilon・重み・特徴量・評価値が使える値かを検査する",
    "全候補の評価値の最大（最良値）を求める",
    "評価値が 最良値 - epsilon 以上の候補に絞る",
    "絞った候補に select_static_move を適用し、元の候補列の位置へ戻す"
  ],
  "引数": {
    "before": "着手前の特徴量",
    "candidates": "評価値付きの合法手候補列",
    "epsilon": "許容する評価値の低下幅（0以上。既定値は持たない。実測後に定義する。実測の Issue: #360）",
    "weights": "各成分の重み"
  },
  "戻り値": { "selection": "選ばれた候補の元の位置と StaticFootprint。候補が空なら nullopt" },
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "epsilon・重み・特徴量・評価値が不正なとき" }
}
*/
[[nodiscard]] std::optional<StaticSelection>
select_strength_guarded_static_move(const BoardFeatures& before, std::span<const EvaluatedStaticCandidate> candidates,
                                    double epsilon, const StaticWeights& weights = StaticWeights{});

/*
{
  "責務": { "count_low_delta_moves": "着手前後の StaticFootprint が閾値以下の合法手の数を数える（StillnessBasin の特徴量の1つ）" },
  "処理": ["閾値・重み・特徴量を検査する", "各候補の StaticFootprint を求め、閾値以下の件数を数える"],
  "引数": {
    "before": "着手前の特徴量",
    "candidates": "合法手の候補列",
    "threshold": "低遷移とみなす StaticFootprint の上限（0以上。既定値は持たない。閾値の実測後に定義。実測の Issue: #360）",
    "weights": "各成分の重み"
  },
  "戻り値": { "count": "閾値以下の候補数（候補が空なら0）" },
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "閾値・重み・特徴量が不正なとき" }
}
*/
[[nodiscard]] std::size_t count_low_delta_moves(const BoardFeatures& before,
                                                std::span<const StaticCandidate> candidates, double threshold,
                                                const StaticWeights& weights = StaticWeights{});

/*
{
  "責務": { "OpponentInducedDelta": "自分の着手による変化量と、相手の応手による変化量を分けて保持する（opponent-induced delta）" },
  "フィールド": {
    "self_delta": "自分の着手の StaticFootprint（0以上の有限値）",
    "opponent_reply_delta": "相手の応手による変化量の集計値（0以上の有限値。集計方法は呼び出し側の責務で、仕様不足のため本型では定義しない）"
  },
  "副作用": "なし"
}
*/
struct OpponentInducedDelta {
    double self_delta = 0.0;
    double opponent_reply_delta = 0.0;
};

/*
{
  "責務": { "expected_total_delta": "自分の変化量と、重み付きの相手応手の変化量を足し合わせ、ExpectedTotalDelta = SelfDelta + gamma * ExpectedOpponentReplyDelta を求める" },
  "処理": ["gamma・各変化量が 0以上の有限値かを検査する", "self_delta + gamma * opponent_reply_delta を返す"],
  "引数": {
    "delta": "自分の変化量と相手応手の変化量",
    "gamma": "相手応手の変化量の重み（0以上。既定値は持たない。実測後に定義する。実測の Issue: #360）"
  },
  "戻り値": { "total": "ExpectedTotalDelta" },
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "gamma または変化量が不正なとき" }
}
*/
[[nodiscard]] double expected_total_delta(const OpponentInducedDelta& delta, double gamma);

/*
{
  "責務": { "TransitionTag": "1手の StaticFootprint を低遷移・中間・高遷移の3区分に分けた、データセット用のタグを表す" },
  "補足": ["区分の閾値は呼び出し側が指定する（既定値は持たない。閾値の実測後に定義。実測の Issue: #360）"]
}
*/
enum class TransitionTag { low, middle, high };

/*
{
  "責務": { "tag_transition": "StaticFootprint を low_threshold 以下なら low、high_threshold 超なら high、それ以外は middle と判定する" },
  "処理": ["閾値が 0以上の有限値で low_threshold <= high_threshold かを検査する", "footprint と各閾値を比べて区分を返す"],
  "引数": {
    "footprint": "1手の StaticFootprint（0以上の有限値）",
    "low_threshold": "低遷移の上限（0以上。既定値は持たない。実測の Issue: #360）",
    "high_threshold": "高遷移の下限（low_threshold 以上。既定値は持たない。実測の Issue: #360）"
  },
  "戻り値": { "tag": "低遷移・中間・高遷移の区分" },
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "閾値の順序または値・変化量が不正なとき" }
}
*/
[[nodiscard]] TransitionTag tag_transition(double footprint, double low_threshold, double high_threshold);

/*
{
  "責務": { "kPureName": "公式Pure（強さガードなし）の識別名を保持する。Dynamic 側の kPureName と対になる名前" },
  "補足": ["対応する Engine は Core 接続の後続単位（依存: Core の Engine・合法手）"]
}
*/
inline constexpr std::string_view kPureName = "pure_static_position_v1";

/*
{
  "責務": { "Pure/Reference の識別名": "設計書 doc/ai/STATIC_MACHINE_V1.md の対応表と一致させる識別名を保持する" },
  "補足": ["いずれも識別名のみを予約し、対応する Engine は未実装（依存: Core の Engine・各 Delta・対局評価）"]
}
*/
inline constexpr std::string_view kPureMinBoardStateDeltaName = "pure_min_board_state_delta_v1";
inline constexpr std::string_view kPureMinControlMapDeltaName = "pure_min_control_map_delta_v1";
inline constexpr std::string_view kPureStillnessBasinName = "pure_stillness_basin_v1";
inline constexpr std::string_view kPureLatentStaticName = "pure_latent_static_v1";
inline constexpr std::string_view kPureStaticHorizonName = "pure_static_horizon_v1";

/*
{
  "責務": { "kReferenceNames": "Issue #360 の Pure/Reference の6識別名を、Issue の列挙順に保持する" },
  "補足": ["順序は Issue の列挙順（pure_min_board_state_delta_v1 から pure_static_horizon_v1）"]
}
*/
inline constexpr std::array<std::string_view, 6> kReferenceNames{
    kPureMinBoardStateDeltaName, kPureName, kPureMinControlMapDeltaName, kPureStillnessBasinName, kPureLatentStaticName,
    kPureStaticHorizonName,
};

} // namespace kadoka::static_machine
