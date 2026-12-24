#pragma once

/* {
  "責務": "[探索の候補手ごとに延長・通常・削減・剪定のどれを使うかを決める、学習可能な方策の境界を提供する]",
  "依存": "[標準ライブラリのみ。局面と Core には依存せず、候補手の特徴は呼び出し側が CandidateFeatures として渡す]"
} */

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace kadoka::search_decision {

/* 特徴ベクトルの次元（bias・捕獲・成り・打ち・王手・後ろの手順・浅さ）。 */
inline constexpr std::size_t kFeatureCount = 7;

/* 行動の数（Extend・Normal・Reduce・Prune）。 */
inline constexpr std::size_t kActionCount = 4;

/* {
  "責務": "[SearchAction: 候補手の枝に与える探索の行動を表す]",
  "値": "[Extend: 深く読む] [Normal: 通常の深さ] [Reduce: 浅く読む] [Prune: 読まずに捨てる]",
  "補足": "[Prune は既定で選ばれない。剪定は誤りが致命的なので、SearchDecisionPolicy の prune_enabled を明示的に true にした時だけ選ばれる]"
} */
enum class SearchAction : std::uint8_t {
    Extend = 0,
    Normal = 1,
    Reduce = 2,
    Prune = 3,
};

/* {
  "責務": "[OutcomeVerdict: 行動の結果が後から見て正しかったかを表す]",
  "値": "[Confirmed: 後の再探索で行動の判断が正しかった] [Refuted: 後の再探索で判断が誤りだった（削った手が実は最善だった等）]",
  "補足": "[どの結果を Refuted とするかは呼び出し側（対局・検証の集計）が決める]"
} */
enum class OutcomeVerdict : std::uint8_t {
    Confirmed = 0,
    Refuted = 1,
};

/* {
  "責務": "[CandidateFeatures: 候補手1つを方策へ渡す特徴を保持する]",
  "フィールド": "[is_capture: 駒を取る手か] [is_promotion: 成る手か] [is_drop: 駒打ちか] [in_check: 指した後に王手になるか、または元の局面が王手か（呼び出し側が定義する）] [move_index: 手の並べ順の0始まりの番号（0以上）] [remaining_depth: この枝の残り深さ（0以上）]",
  "補足": "[王手・捕獲・成り・打ちの手は、学習した重みに関係なく削減と剪定の対象にしない（安全側の固定規則）]"
} */
struct CandidateFeatures {
    bool is_capture = false;
    bool is_promotion = false;
    bool is_drop = false;
    bool in_check = false;
    int move_index = 0;
    int remaining_depth = 1;
};

/* {
  "責務": "[PolicyConfig: 方策の学習率・確信度の下限・重みの上限・剪定の許可と上限を保持する]",
  "フィールド": "[learning_rate: 結果による重みの更新量（0より大きく1以下、既定0.05）] [min_confidence: 行動を採用する確率の下限（0より大きく1以下、既定0.6。下回ると通常に戻す）] [weight_limit: 重みの絶対値の上限（正、既定5.0）] [max_prune_refutations: 剪定の誤りがこの回数に達すると剪定を止める（0以上、既定3）] [prune_enabled: 剪定を選んでよいか（既定false）]",
  "補足": "[既定の確信度 0.6 は、2択で片方が6割以上の時だけ行動を変えるための値。誤った剪定を避けるため、剪定は既定で無効]"
} */
struct PolicyConfig {
    double learning_rate = 0.05;
    double min_confidence = 0.6;
    double weight_limit = 5.0;
    int max_prune_refutations = 3;
    bool prune_enabled = false;
};

/* {
  "責務": "[DecisionResult: 方策の判断の結果（採用する行動・各行動の確率・確信度・確信度不足による通常への戻し）を保持する]",
  "フィールド": "[action: 採用する行動] [probabilities: 行動ごとの確率（Extend・Normal・Reduce・Prune の順、選べない行動は0、合計1）] [confidence: 最も確率の高い行動の確率（採用前の値）] [fallback: 確信度不足のため通常へ戻したか]"
} */
struct DecisionResult {
    SearchAction action = SearchAction::Normal;
    std::array<double, kActionCount> probabilities{};
    double confidence = 0.0;
    bool fallback = false;
};

/* 特徴ベクトルの型（bias・捕獲・成り・打ち・王手・後ろの手順・浅さの順）。 */
using FeatureVector = std::array<double, kFeatureCount>;

/* {
  "責務": "[feature_vector: 候補手の特徴を線形モデルの入力ベクトルにする]",
  "処理": "[1: 入力の範囲を検査する] [2: bias=1 と各特徴を0か1（後ろの手順は0〜1）に直す]",
  "引数": "[features: 候補手の特徴]",
  "戻り値": "[vector: 特徴ベクトル]",
  "副作用": "[なし]",
  "エラー": "[move_index が負、または remaining_depth が負なら invalid_argument]"
} */
FeatureVector feature_vector(const CandidateFeatures& features);

/* {
  "責務": "[action_name: 行動を機械名にする]",
  "処理": "[1: 行動の値を対応する文字列へ変換する]",
  "引数": "[action: 行動]",
  "戻り値": "[name: 機械名（Extend・Normal・Reduce・Prune）]",
  "副作用": "[なし]",
  "エラー": "[範囲外の値は invalid_argument]"
} */
const char* action_name(SearchAction action);

/* {
  "責務": "[TrainingSample: 学習データ1件（候補手の特徴と、その枝に与えるべき正解の行動）を保持する]",
  "フィールド": "[features: 候補手の特徴] [target: 正解の行動（固定規則で禁止される行動は指定できない）]",
  "補足": "[正解の行動を結果（Refuted・Confirmed）からどう決めるかは未定（仕様不足・Issue #255）。本構造体は呼び出し側が決めた正解を受け取るだけ]"
} */
struct TrainingSample {
    CandidateFeatures features;
    SearchAction target = SearchAction::Normal;
};

/* {
  "責務": "[TrainingOptions: 重みの学習（全件のソフトマックス回帰）の反復回数・学習率・L2 正則化の係数を保持する]",
  "フィールド": "[epochs: 反復回数（1以上、既定200）] [learning_rate: 1回の更新量（0より大きく1以下、既定0.1）] [l2: 重みの二乗に掛ける正則化の係数（0以上、既定0.001）]",
  "補足": "[全件を使う決定的な勾配法のため、同じ入力からは必ず同じ重みになる（乱数を使わない）]"
} */
struct TrainingOptions {
    int epochs = 200;
    double learning_rate = 0.1;
    double l2 = 0.001;
};

/* {
  "責務": "[SearchDecisionPolicy: 候補手の特徴から確率的に行動を決め、結果に応じて重みを調整する線形の方策を提供する]",
  "処理": "[1: 行動ごとの線形スコアを求める] [2: 行動を禁止する規則（王手・捕獲・成り・打ち、剪定の無効）を適用する] [3: softmax で確率にする] [4: 最も確率の高い行動の確率が下限未満なら通常に戻す] [5: 結果を record_outcome で重みに反映する]",
  "フィールド": "[config_: 方策の設定] [weights_: 行動ごとの重み（初期値は学習前の既定値）] [prune_refutations_: 剪定が誤りだった回数]",
  "副作用": "[record_outcome は重みと剪定の誤りの回数を変える。decide は変えない]",
  "エラー": "[設定が範囲外なら invalid_argument。特徴が範囲外なら invalid_argument]",
  "補足": "[重みの更新は、誤りを肯定の2倍の大きさで扱う。剪定の誤りが上限に達した後は、剪定を行動の候補から外す]"
} */
class SearchDecisionPolicy {
  public:
    /* {
      "責務": "[SearchDecisionPolicy: 設定を検査し、学習前の既定の重みで方策を作る]",
      "引数": "[config: 方策の設定]",
      "副作用": "[なし]",
      "エラー": "[設定が範囲外なら invalid_argument]"
    } */
    explicit SearchDecisionPolicy(PolicyConfig config = {});

    /* {
      "責務": "[SearchDecisionPolicy: 設定を検査し、学習済みの重みで方策を作る]",
      "引数": "[config: 方策の設定] [weights: 行動（Extend・Normal・Reduce・Prune の順）ごとの特徴の重み（有限値で、絶対値が weight_limit 以下）]",
      "副作用": "[なし]",
      "エラー": "[設定が範囲外、または重みが有限でない・上限を超えるなら invalid_argument]"
    } */
    SearchDecisionPolicy(PolicyConfig config, const std::array<FeatureVector, kActionCount>& weights);

    /* {
      "責務": "[decide: 候補手の特徴から採用する行動と確率を求める]",
      "処理": "[1: 特徴を検査する] [2: 禁止される行動を除く] [3: softmax で確率にする] [4: 確信度不足なら通常に戻す]",
      "引数": "[features: 候補手の特徴]",
      "戻り値": "[result: 判断の結果]",
      "副作用": "[なし]",
      "エラー": "[特徴が範囲外なら invalid_argument]"
    } */
    [[nodiscard]] DecisionResult decide(const CandidateFeatures& features) const;

    /* {
      "責務": "[record_outcome: 行動の後の結果を重みに反映し、誤った剪定の数を数える]",
      "処理": "[1: 特徴を検査する] [2: Refuted なら行動の重みを下げ、通常の重みを上げる（剪定は誤りの数も増やす）] [3: Confirmed なら行動の重みを学習率の半分だけ上げる] [4: 重みを上限内に収める] [5: Normal の行動は更新しない]",
      "引数": "[features: 結果の出た候補手の特徴] [action: 採用した行動] [verdict: 後の結果]",
      "戻り値": "[なし]",
      "副作用": "[重みと剪定の誤りの回数を変える]",
      "エラー": "[特徴が範囲外なら invalid_argument]"
    } */
    void record_outcome(const CandidateFeatures& features, SearchAction action, OutcomeVerdict verdict);

    /* {
      "責務": "[weights: 行動ごとの現在の重みを返す（検査と試験の参照用）]",
      "戻り値": "[weights: 行動（Extend・Normal・Reduce・Prune の順）ごとの特徴の重み]",
      "副作用": "[なし]",
      "エラー": "[なし]"
    } */
    [[nodiscard]] const std::array<FeatureVector, kActionCount>& weights() const noexcept;

    /* {
      "責務": "[prune_refutations: 剪定が誤りだった回数を返す]",
      "戻り値": "[count: 剪定の誤りの回数]",
      "副作用": "[なし]",
      "エラー": "[なし]"
    } */
    [[nodiscard]] int prune_refutations() const noexcept;

  private:
    PolicyConfig config_;
    std::array<FeatureVector, kActionCount> weights_{};
    int prune_refutations_ = 0;
};

/* {
  "責務": "[fit_weights: 学習データから、方策の行動ごとの重みを決定的な勾配法で求める]",
  "処理": "[1: 学習データと設定・反復の条件を検査する] [2: 学習前の既定の重みから始める] [3: 各データで、固定規則で許される行動の中のソフトマックスを求める] [4: 正解との差の勾配に L2 正則化を足して重みを更新する] [5: 重みを weight_limit の範囲に収める]",
  "引数": "[samples: 学習データ（空でないこと）] [config: 方策の設定（prune_enabled と weight_limit を使う）] [options: 反復の条件]",
  "戻り値": "[weights: 学習後の行動ごとの特徴の重み]",
  "副作用": "[なし]",
  "エラー": "[学習データが空、特徴が範囲外、正解が固定規則で禁止される行動、設定や反復の条件が範囲外なら invalid_argument]",
  "補足": "[正解の決め方（結果の集計）は本関数の外で決める。学習率は更新量の倍率で、方策の学習率（config.learning_rate）とは別]"
} */
std::array<FeatureVector, kActionCount> fit_weights(const std::vector<TrainingSample>& samples,
                                                    const PolicyConfig& config, const TrainingOptions& options);

} /* namespace kadoka::search_decision */
