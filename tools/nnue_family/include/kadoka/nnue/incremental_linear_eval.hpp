#pragma once

/*
{
  "責務": "差分更新できる整数線形評価（NNUE系の軽量評価familyの純粋部分）を提供する。特徴量の加算・減算、整数の線形和、全計算との一致検査を含む",
  "依存": ["標準ライブラリのみ"],
  "補足": ["学習（重みの作成）は未実装（依存: 学習基盤、Issue #244）", "Core 接続は未実装（依存: Core、Issue #244）"]
}
*/

#include <cstddef>
#include <cstdint>
#include <optional>
#include <stdexcept>
#include <vector>

namespace kadoka::nnue {

/*
{
  "責務": "線形評価の重み（特徴量ごとの重みと定数項）を保持する",
  "フィールド": {
    "feature_weights": "特徴量番号ごとの重み。int16 の範囲（Issue #244 の桁。NNUE 系の一般的な桁に合わせた採用値で、確定値ではない）",
    "bias": "全特徴量に共通して足す定数項（int32）"
  },
  "補足": ["重みは学習で作られる想定だが、本モジュールは学習を行わず、与えられた値をそのまま使う（依存: 学習基盤、Issue #244）"]
}
*/
struct LinearEvalWeights {
    std::vector<std::int16_t> feature_weights;
    std::int32_t bias = 0;
};

/*
{
  "責務": "1手分の特徴量の変化（有効になった特徴量と無効になった特徴量）を表す",
  "フィールド": {
    "added": "新たに有効になる特徴量番号の列。重複と既に有効な番号は許さない",
    "removed": "無効になる特徴量番号の列。重複と有効でない番号は許さない"
  },
  "補足": ["added と removed は同じ番号を含まない（含むと既に有効か無効かの判定が崩れるため拒否される）"]
}
*/
struct FeatureDelta {
    std::vector<std::uint32_t> added;
    std::vector<std::uint32_t> removed;
};

/*
{
  "責務": "特徴量の更新と評価の結果の状態を表す",
  "値": {
    "Ok": "成功した。状態は更新された",
    "FeatureOutOfRange": "特徴量番号が重みの個数以上。状態は変わらない",
    "AlreadyActive": "加算しようとした特徴量が既に有効。状態は変わらない",
    "NotActive": "減算しようとした特徴量が有効でない。状態は変わらない",
    "DuplicateFeature": "同じ一覧の中に同じ特徴量番号がある。状態は変わらない",
    "OutputOverflow": "評価値が int32 の範囲を超える。状態は変わらない",
    "Mismatch": "差分更新の値が全計算と一致しなかった（検査でのみ返す）"
  }
}
*/
enum class UpdateStatus : std::uint8_t {
    Ok,
    FeatureOutOfRange,
    AlreadyActive,
    NotActive,
    DuplicateFeature,
    OutputOverflow,
    Mismatch,
};

/*
{
  "責務": "差分更新する整数線形評価器。有効な特徴量の重みの和を累積値として保持し、加算・減算で更新する",
  "処理": [
    "有効な特徴量の集合を重みの個数分のビット列で保持する",
    "加算と減算は累積値を重みの分だけ増減させる",
    "評価は累積値に定数項を足し、int32 の範囲を確かめて返す"
  ],
  "引数": { "weights": "線形評価の重み。特徴量が1つ以上必要" },
  "エラー": ["重みの特徴量が空、または特徴量数が uint32 の範囲を超える場合は std::invalid_argument を送出する"],
  "補足": ["全計算（evaluate_full）と一致することを検査するため、差分更新の結果は全計算と同じ値になる"]
}
*/
class IncrementalLinearEval {
  public:
    /*
    {
      "責務": "重みを受け取り、有効な特徴量が無い状態の評価器を作る",
      "引数": { "weights": "線形評価の重み" },
      "副作用": ["重みを内部にコピーして保持する"],
      "エラー": ["特徴量が空、または uint32 の範囲を超える場合は std::invalid_argument を送出する"]
    }
    */
    explicit IncrementalLinearEval(LinearEvalWeights weights);

    /*
    {
      "責務": "有効な特徴量の集合を与えた集合で置き換え、累積値を全計算で作り直す",
      "処理": ["番号の範囲と重複を確かめる", "問題が無ければ既存の集合を捨てて与えた集合を有効にする"],
      "引数": { "features": "有効にする特徴量番号の列（順不同）" },
      "戻り値": "UpdateStatus。失敗時は状態を変えない",
      "副作用": ["成功時に有効な特徴量と累積値を置き換える"]
    }
    */
    UpdateStatus reset(const std::vector<std::uint32_t>& features);

    /*
    {
      "責務": "1つの特徴量を有効にし、累積値に重みを加える",
      "引数": { "feature": "有効にする特徴量番号" },
      "戻り値": "UpdateStatus。失敗時は状態を変えない",
      "副作用": ["成功時に有効な特徴量と累積値を更新する"]
    }
    */
    UpdateStatus add(std::uint32_t feature);

    /*
    {
      "責務": "1つの特徴量を無効にし、累積値から重みを引く",
      "引数": { "feature": "無効にする特徴量番号" },
      "戻り値": "UpdateStatus。失敗時は状態を変えない",
      "副作用": ["成功時に有効な特徴量と累積値を更新する"]
    }
    */
    UpdateStatus remove(std::uint32_t feature);

    /*
    {
      "責務": "1手分の変化を一括で適用する。途中で失敗しても状態を変えない",
      "処理": [
        "removed の番号が範囲内・有効・重複なしであることを確かめる",
        "added の番号が範囲内・無効（removed 適用後の状態で無効）・重複なしであることを確かめる",
        "両方が通ったら removed を無効にしてから added を有効にする"
      ],
      "引数": { "delta": "適用する特徴量の変化" },
      "戻り値": "UpdateStatus。失敗時は状態を変えない",
      "副作用": ["成功時に有効な特徴量と累積値を更新する"]
    }
    */
    UpdateStatus apply(const FeatureDelta& delta);

    /*
    {
      "責務": "現在の有効な特徴量の重みの和に定数項を足した評価値を返す",
      "戻り値": "評価値。int32 の範囲を超える場合は std::nullopt",
      "副作用": ["なし"]
    }
    */
    std::optional<std::int32_t> evaluate() const;

    /*
    {
      "責務": "定数項を含まない累積値（有効な特徴量の重みの和）を返す",
      "戻り値": "累積値。int64 で保持する",
      "副作用": ["なし"]
    }
    */
    std::int64_t raw_sum() const;

    /*
    {
      "責務": "現在有効な特徴量番号を昇順で返す",
      "戻り値": "有効な特徴量番号の昇順の列",
      "副作用": ["なし"]
    }
    */
    std::vector<std::uint32_t> active_features() const;

    /*
    {
      "責務": "特徴量の総数（重みの個数）を返す",
      "戻り値": "特徴量の総数",
      "副作用": ["なし"]
    }
    */
    std::size_t feature_count() const;

  private:
    LinearEvalWeights weights_;
    std::vector<bool> active_;
    std::int64_t sum_ = 0;
    std::size_t active_count_ = 0;
};

/*
{
  "責務": "特徴量の集合から全計算で評価値を求める。差分更新の正解として使う",
  "処理": ["番号の範囲と重複を確かめる", "有効な特徴量の重みを足し、定数項を足す", "int32 の範囲を確かめる"],
  "引数": {
    "weights": "線形評価の重み",
    "features": "有効な特徴量番号の列（順不同）"
  },
  "戻り値": "評価値。番号の範囲外・重複・int32 超過の場合は std::nullopt",
  "副作用": ["なし"],
  "エラー": ["重みの特徴量が空の場合は std::invalid_argument を送出する"]
}
*/
std::optional<std::int32_t> evaluate_full(const LinearEvalWeights& weights, const std::vector<std::uint32_t>& features);

/*
{
  "責務": "差分更新の結果が全計算と一致するかを、初期状態から差分列を順に適用して検査する",
  "引数": {
    "weights": "線形評価の重み",
    "initial": "初期の有効な特徴量番号の列",
    "deltas": "順に適用する差分の列"
  },
  "戻り値": "VerifyResult。matches が true なら全段で差分更新と全計算が一致し、status は Ok",
  "副作用": ["なし（内部で評価器を作って使うだけ）"],
  "エラー": ["重みの特徴量が空の場合は std::invalid_argument を送出する"],
  "補足": ["初期状態の失敗は failed_step が 0、status が失敗理由で matches が false になる", "差分の適用失敗は failed_step が失敗した差分の番号（0始まり）、status が失敗理由になる", "全計算との不一致は failed_step が該当の差分の番号、status が Mismatch になる"]
}
*/
struct VerifyResult {
    bool matches = true;
    std::size_t failed_step = 0;
    UpdateStatus status = UpdateStatus::Ok;
};

VerifyResult verify_incremental(const LinearEvalWeights& weights, const std::vector<std::uint32_t>& initial,
                                const std::vector<FeatureDelta>& deltas);

} // namespace kadoka::nnue
