#pragma once

#include <cstddef>
#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace kadoka::soup {

/*
{
  "責務": {
    "WeightTensor": "1つの重み配列の形状と値を保持する"
  },
  "フィールド": {
    "shape": "各次元の大きさ（空または0を含む形状は不可）",
    "values": "形状の要素数と同じ個数の有限値を行優先の順に並べたもの"
  }
}
*/
struct WeightTensor {
    std::vector<std::size_t> shape;
    std::vector<double> values;
};

/*
{
  "責務": {
    "WeightSet": "checkpoint 1つ分の名前付きの重み配列の集合を保持する"
  },
  "フィールド": {
    "tensors": "重みの名前から配列への対応（名前は空でない文字列）"
  }
}
*/
struct WeightSet {
    std::map<std::string, WeightTensor> tensors;
};

/*
{
  "責務": {
    "SoupAdoptionPolicy": "統合候補を採用するための数値条件を保持する"
  },
  "フィールド": {
    "min_validation_samples": "検証に必要な件数の下限（1以上）。既存の昇格ゲートの対局数下限と同じ桁。値の確定は学習基盤の接続時（Issue #251）",
    "max_drop": "単独 checkpoint の検証値に対して許容する低下幅（0以上）。既定の0は『1つでも下回ったら不採用』の安全側の値"
  }
}
*/
struct SoupAdoptionPolicy {
    std::uint64_t min_validation_samples = 50;
    double max_drop = 0.0;
};

/*
{
  "責務": {
    "SoupAdoptionInput": "統合候補の検証値と、単独 checkpoint の検証値を保持する"
  },
  "フィールド": {
    "soup_score": "統合候補の検証値（有限値）",
    "ingredient_scores": "統合に使った単独 checkpoint の検証値（2件以上、各有限値）",
    "validation_samples": "検証に使った件数。統合候補と単独の全てで同じ単位・同じ件数を使う",
    "policy": "採用の数値条件"
  }
}
*/
struct SoupAdoptionInput {
    double soup_score = 0.0;
    std::vector<double> ingredient_scores;
    std::uint64_t validation_samples = 0;
    SoupAdoptionPolicy policy;
};

/*
{
  "責務": {
    "SoupAdoptionDecision": "統合候補の採用判定の結果と、その根拠を保持する"
  },
  "フィールド": {
    "adopted": "採用するか（件数の充足と、全ての単独を許容幅以内の差で下回らないことの両方が必要）",
    "samples_sufficient": "検証件数が下限以上か",
    "worst_gap": "統合候補と単独の差（統合候補 - 単独）の最小値。単独より悪い差ほど負の大きい値になる",
    "reason": "判定の理由（人間向けの説明）"
  }
}
*/
struct SoupAdoptionDecision {
    bool adopted = false;
    bool samples_sufficient = false;
    double worst_gap = 0.0;
    std::string reason;
};

/*
{
  "責務": {
    "average_weights": "複数 checkpoint の重みを一様に平均した統合候補を作る"
  },
  "引数": {
    "checkpoints": "統合する checkpoint の重み。2件以上で、全て同じ重み名・同じ形状を持つこと"
  },
  "戻り値": [
    "重み名ごとに各要素を checkpoint 数で割った平均を持つ WeightSet（形状は入力と同じ）"
  ],
  "副作用": [
    "なし（入力は変更しない）"
  ],
  "エラー": {
    "std": ":invalid_argument: checkpoint が2件未満、重み名が空、重み集合が空、名前や形状が一致しない、形状に0や空の次元がある、要素数と形状の積が一致しない、非有限値を含む場合"
  },
  "処理": [
    "1: 件数と各 checkpoint の整合（名前・形状・値の個数・有限性）を検査する",
    "2: 重み名ごとに要素を checkpoint の順に加算し、件数で割る"
  ],
  "補足": [
    "平均は浮動小数点の加算順を固定して計算するため、同じ入力には常に同じ結果を返す",
    "重みの読み書きと学習基盤への接続は未実装（依存: 学習基盤、Issue #251）"
  ]
}
*/
[[nodiscard]] WeightSet average_weights(const std::vector<WeightSet>& checkpoints);

/*
{
  "責務": {
    "decide_soup_adoption": "統合候補を単独 checkpoint と比べ、採用するかを決める"
  },
  "引数": {
    "input": "統合候補と単独の検証値、検証件数、採用の数値条件"
  },
  "戻り値": [
    "採用の可否と、その根拠（最小の差、件数の充足、理由）"
  ],
  "処理": [
    "1: 入力の有限性・件数の下限・許容幅の範囲を検査する",
    "2: 統合候補と各単独の差を計算し、最小の差を求める",
    "3: 件数が下限以上で、最小の差が -max_drop 以上なら採用する"
  ],
  "エラー": {
    "std": ":invalid_argument: 単独の検証値が2件未満、非有限の検証値、max_drop が負または非有限、min_validation_samples が0の場合"
  },
  "補足": [
    "統合候補が単独より悪くならないことを、全ての単独について確かめる（平均で個性を消す危険への安全側の判定）",
    "Hall of Fame 個体の別保存と、校正・リーグ強さ・多様性の検査は未実装（依存: 学習基盤、Issue #251）"
  ]
}
*/
[[nodiscard]] SoupAdoptionDecision decide_soup_adoption(const SoupAdoptionInput& input);

} // namespace kadoka::soup
