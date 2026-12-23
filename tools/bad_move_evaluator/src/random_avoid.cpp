#include "kadoka/bad_move/random_avoid.hpp"

#include <cmath>
#include <cstddef>
#include <stdexcept>
#include <string>
#include <vector>

namespace kadoka::bad_move {
namespace {

/* {
  "責務": "require_unit: 値が有限かつ [0, 1] の範囲にあることを確かめる",
  "処理": "1: NaN と無限大を拒否する 2: 範囲外を拒否する",
  "引数": {"value": "検査する値", "label": "エラーメッセージに入れる項目名"},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "値が非有限または範囲外なら std::invalid_argument"
} */
void require_unit(const double value, const std::string& label) {
    /* NaN と無限大は比較が成り立たないため、先に有限性を確かめる。 */
    if (!std::isfinite(value) || value < 0.0 || value > 1.0)
        throw std::invalid_argument(label + " は有限かつ [0, 1] の値である必要があります");
}

} /* namespace */

/* {
  "責務": "avoid_threshold: 悪手回避の強度から、悪手とみなす badness の下限を返す",
  "処理": "1: 強度ごとの既定の閾値を返す",
  "引数": {"strength": "悪手回避の強度"},
  "戻り値": "閾値（0 以上 1 以下）",
  "副作用": "なし",
  "エラー": "なし"
} */
double avoid_threshold(const AvoidStrength strength) noexcept {
    switch (strength) {
    case AvoidStrength::loose:
        /* 調整対象: #207。飛車・龍相当（駒損 9 点以上）の手だけを悪手とみなす。 */
        return 0.9;
    case AvoidStrength::standard:
        /* 調整対象: #207。既存の安全手選択の既定値（SafetySelectionConfig の unsafe_threshold）と同じ。 */
        return 0.5;
    case AvoidStrength::strict:
        /* 調整対象: #207。駒損が1点（歩相当、badness 0.1）でもあれば悪手とみなす。 */
        return 0.1;
    }
    /* 列挙子が全て網羅されているため、ここには到達しない。警告を避けるため標準の既定値を返す。 */
    return 0.5;
}

/* {
  "責務": "avoid_strength_name: 悪手回避の強度の表示名を返す",
  "処理": "1: 強度を英字の名前へ対応づける",
  "引数": {"strength": "悪手回避の強度"},
  "戻り値": "loose・standard・strict のいずれか",
  "副作用": "なし",
  "エラー": "なし"
} */
std::string_view avoid_strength_name(const AvoidStrength strength) noexcept {
    switch (strength) {
    case AvoidStrength::loose:
        return "loose";
    case AvoidStrength::standard:
        return "standard";
    case AvoidStrength::strict:
        return "strict";
    }
    return "standard";
}

/* {
  "責務": "RandomAvoidSelector: 閾値と seed を指定して選択器を作る",
  "処理": "1: 閾値を検査する 2: 乱数源を seed で初期化する",
  "引数": {"unsafe_threshold": "悪手とみなす badness の下限", "seed": "乱数の seed"},
  "戻り値": "作った選択器",
  "副作用": "なし",
  "エラー": "閾値が非有限または範囲外なら std::invalid_argument"
} */
RandomAvoidSelector::RandomAvoidSelector(const double unsafe_threshold, const std::uint64_t seed)
    : threshold_(unsafe_threshold), rng_(seed) {
    require_unit(unsafe_threshold, "unsafe_threshold");
}

/* {
  "責務": "RandomAvoidSelector: 強度の既定閾値と seed を指定して選択器を作る",
  "処理": "1: 強度から既定の閾値を求め、閾値付きのコンストラクタへ委譲する",
  "引数": {"strength": "悪手回避の強度", "seed": "乱数の seed"},
  "戻り値": "作った選択器",
  "副作用": "なし",
  "エラー": "なし"
} */
RandomAvoidSelector::RandomAvoidSelector(const AvoidStrength strength, const std::uint64_t seed)
    : RandomAvoidSelector(avoid_threshold(strength), seed) {}

/* {
  "責務": "threshold: 使っている閾値を返す（provenance の記録に使う）",
  "戻り値": "悪手とみなす badness の下限",
  "副作用": "なし",
  "エラー": "なし"
} */
double RandomAvoidSelector::threshold() const noexcept {
    return threshold_;
}

/* {
  "責務": "select: 評価の列から、閾値未満の安全候補の一様抽選で1手を選ぶ",
  "処理": "1: 値域を検査する 2: 空なら nullopt 3: 安全候補があれば乱数で1つ選ぶ 4: 無ければ least-bad を選ぶ",
  "引数": {"evaluation": "合法手ごとの悪手評価（入力の順序が同点の扱いに使われる）"},
  "戻り値": "選択結果。候補が空なら nullopt",
  "副作用": "安全候補がある場合は乱数源の状態が進む",
  "エラー": "評価の値が非有限または範囲外なら std::invalid_argument"
} */
std::optional<RandomAvoidChoice> RandomAvoidSelector::select(const BadMoveEvaluation& evaluation) {
    /* 選択の前に、全件の値域を検査して不正な評価を早めに拒否する。 */
    for (const auto& score : evaluation.moves) {
        require_unit(score.badness, "badness");
        require_unit(score.confidence, "confidence");
    }
    if (evaluation.moves.empty())
        return std::nullopt;

    /* badness が閾値未満の手だけを、入力の順に安全候補として集める。 */
    std::vector<std::size_t> safe;
    for (std::size_t index = 0; index < evaluation.moves.size(); ++index) {
        if (evaluation.moves[index].badness < threshold_)
            safe.push_back(index);
    }

    if (!safe.empty()) {
        /* std::uniform_int_distribution は処理系ごとに結果が変わるため使わず、64bit乱数の剰余で引く。 */
        const auto draw = static_cast<std::size_t>(rng_() % safe.size());
        return RandomAvoidChoice{evaluation.moves[safe[draw]].move, safe.size(), false};
    }

    /* 安全候補が無い場合は、badness が最小の手（least-bad）を返す。同点は入力で先の手。 */
    std::size_t best = 0;
    for (std::size_t index = 1; index < evaluation.moves.size(); ++index) {
        if (evaluation.moves[index].badness < evaluation.moves[best].badness)
            best = index;
    }
    return RandomAvoidChoice{evaluation.moves[best].move, 0, true};
}

} /* namespace kadoka::bad_move */
