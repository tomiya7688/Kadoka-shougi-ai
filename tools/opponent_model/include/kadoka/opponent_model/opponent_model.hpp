#pragma once

/* {
  "責務": "トラップネズミ（#307）の純粋部分を提供する。相手の着手観測から応手分布を一般priorへの縮約で推定し、観測数に応じた信頼度で搾取の重みを決め、安全条件を満たす候補から着手を選ぶ",
  "依存": ["標準ライブラリのみ"],
  "補足": "Core・探索・学習・対局評価への接続は含まない。未実装（依存: #217 探索結果の入口、#16 メリースライムExpert、#307 の対局A/B測定）"
} */

#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace kadoka::opponent_model {

/* {
  "責務": "相手が1手指したという観測を表す。着手の正解（最善手）ラベルとしては扱わない",
  "フィールド": {
    "move_id": "指された手の識別子（空文字は不可）",
    "candidate_count": "その局面の合法手数（1以上。候補が多い局面の弱点分析用に保持する）",
    "think_ms": "思考時間（ミリ秒、任意。無くても動作する。本推定器では未使用で、学習への接続は未実装）"
  }
} */
struct ObservedMove {
    std::string move_id;
    std::uint32_t candidate_count = 1;
    std::optional<double> think_ms;
};

/* {
  "責務": "応手分布の1要素（応手と推定確率）を保持する",
  "フィールド": {
    "move_id": "応手の識別子",
    "probability": "0以上1以下の推定確率"
  }
} */
struct ResponseProbability {
    std::string move_id;
    double probability = 0.0;
};

/* {
  "責務": "相手モデルと搾取選択の初期値をまとめる。すべての値は設定として差し替え可能で、実測後に定める",
  "フィールド": {
    "prior_strength": "一般priorの擬似観測数k（既定20.0）。観測数nの重みはn/(n+k)。根拠: 信頼度0.5に20観測で到達する桁を既定とする（#307）",
    "min_confidence": "この信頼度未満では搾取の重みを0にして基準手へ戻す（既定0.5）。根拠: 信頼度0.5はn=kの点（#307）",
    "max_robust_drop_cp": "基準評価の最良手からこの値（センチポーン）以上悪化する候補を除外する（既定100.0）。根拠: 既存のpopulation（駒1枚の重み100）と同じ桁（#307）",
    "model_risk_penalty": "最悪応手の損失（基準評価からの下振れ）に掛ける罰則係数（既定0.5）。根拠: 既存のfear_labのkCourageFearWeightと同じ桁（#307）",
    "min_coverage": "搾取の評価に使う応手確率の最小被覆率（既定0.5）。これ未満の候補は搾取項を使わず基準評価のみで比べる（#307）"
  }
} */
struct ModelConfig {
    double prior_strength = 20.0;
    double min_confidence = 0.5;
    double max_robust_drop_cp = 100.0;
    double model_risk_penalty = 0.5;
    double min_coverage = 0.5;
};

/* {
  "責務": "一般priorと相手別の観測から応手分布を縮約推定する。観測が無い時は一般priorへ戻り、観測が増えるほど観測分布へ寄る",
  "処理": [
    "prior を検証して正規化する",
    "観測を応手ごとの回数として数える（最善手ラベルとしては扱わない）",
    "推定 p(r) = (count(r) + k * prior(r)) / (n + k) を返す",
    "信頼度 n/(n+k) を返す"
  ],
  "フィールド": {
    "config_": "初期値の設定",
    "prior_": "正規化済みの一般prior（応手ID順）",
    "counts_": "相手別の応手回数",
    "samples_": "観測の総数"
  }
} */
class ResponseModel {
  public:
    /* {
      "責務": "一般priorを受け取り、設定を検証して相手モデルを作る",
      "処理": ["設定を検証する", "prior の各要素を検証して合計で正規化する"],
      "引数": {
        "prior": "一般priorの応手と確率。空・負値・非有限値・重複IDは不可。合計は正であること",
        "config": "初期値の設定"
      },
      "戻り値": "なし",
      "副作用": "なし",
      "エラー": "不正な設定や prior は std::invalid_argument",
      "補足": "unknown opponent は観測ゼロの状態として扱い、推定は prior そのものになる"
    } */
    explicit ResponseModel(const std::vector<ResponseProbability>& prior, ModelConfig config = {});

    /* {
      "責務": "相手が指した1手を観測として記録する",
      "処理": ["観測を検証する", "応手の回数と観測総数を1増やす"],
      "引数": {"move": "観測した着手"},
      "戻り値": "なし",
      "副作用": "内部の回数と観測総数を更新する",
      "エラー": "move_id が空、candidate_count が0、think_ms が負または非有限なら std::invalid_argument",
      "補足": "観測は最善手の正解ラベルとして扱わない"
    } */
    void observe(const ObservedMove& move);

    /* {
      "責務": "現在の応手分布を返す。prior にも観測にも現れる応手を、応手ID順に含む",
      "処理": ["各応手について (count + k * prior) / (n + k) を計算する"],
      "引数": [],
      "戻り値": "応手と推定確率の一覧。確率の合計は1",
      "副作用": "なし",
      "エラー": "なし",
      "補足": "観測が無い時は prior と一致する"
    } */
    std::vector<ResponseProbability> predict() const;

    /* {
      "責務": "観測数に基づく信頼度を返す",
      "処理": ["n / (n + k) を返す"],
      "引数": [],
      "戻り値": "0以上1未満の信頼度（観測0で0）",
      "副作用": "なし",
      "エラー": "なし",
      "補足": "min_confidence による搾取の打ち切りに使う"
    } */
    double confidence() const;

    /* {
      "責務": "観測総数を返す",
      "処理": ["内部の観測総数を返す"],
      "引数": [],
      "戻り値": "観測総数",
      "副作用": "なし",
      "エラー": "なし",
      "補足": "相手IDとモデル版の区別は呼び出し側が行う（未実装）"
    } */
    std::size_t sample_count() const;

    /* {
      "責務": "使用中の設定を返す",
      "処理": ["設定への参照を返す"],
      "引数": [],
      "戻り値": "ModelConfig への const 参照",
      "副作用": "なし",
      "エラー": "なし",
      "補足": "搾取選択は同じ設定を参照して安全条件を判定する"
    } */
    const ModelConfig& config() const;

  private:
    ModelConfig config_;
    std::map<std::string, double> prior_;
    std::map<std::string, std::size_t> counts_;
    std::size_t samples_ = 0;
};

/* {
  "責務": "搾取選択の1候補。基準（強い探索）の評価と、相手の応手ごとの評価を保持する。評価は手番側から見て高いほど良い",
  "フィールド": {
    "move_id": "候補手の識別子（空文字は不可）",
    "robust_value_cp": "基準（相手が最善に応じる前提の強い探索）の評価（センチポーン）",
    "response_values_cp": "相手の応手ごとの評価（センチポーン）。ここに無い応手は被覆率の計算から外す",
    "forced_loss_risk": "詰み・強制負けを誘発する恐れがあるなら true。true の候補は搾取の対象外として常に除外する"
  }
} */
struct ExploitCandidate {
    std::string move_id;
    double robust_value_cp = 0.0;
    std::map<std::string, double> response_values_cp;
    bool forced_loss_risk = false;
};

/* {
  "責務": "搾取選択が基準手へ戻った理由、または戻らなかった理由を表す",
  "処理": [],
  "フィールド": {
    "none": "通常の選択（搾取を含む評価で選んだ）",
    "no_candidates": "候補が空",
    "all_excluded": "全候補が詰み・強制負けの恐れ、または基準の許容帯の外で除外された",
    "low_confidence": "信頼度が min_confidence 未満のため、搾取を使わず基準手を選んだ"
  }
} */
enum class FallbackReason {
    none,
    no_candidates,
    all_excluded,
    low_confidence,
};

/* {
  "責務": "搾取選択の結果と、判断の根拠（停止理由・固有trace）を保持する",
  "フィールド": {
    "move_id": "選んだ手。選べなければ nullopt",
    "selected_index": "選んだ候補の入力上の位置。選べなければ nullopt",
    "exploit_applied": "基準手と異なる手を、搾取項を含む評価で選んだ時に true",
    "fallback": "基準へ戻った理由",
    "confidence": "相手モデルの信頼度",
    "utility_cp": "選んだ候補の効用（基準 + 信頼度 * 搾取利得 - 罰則 * 下振れ）",
    "exploit_gain_cp": "選んだ候補の搾取利得（期待応手評価 - 基準評価）。搾取項を使えない候補は0",
    "downside_cp": "選んだ候補の最悪応手による下振れ（0以上）",
    "excluded_count": "安全条件で除外された候補数"
  }
} */
struct SelectionResult {
    std::optional<std::string> move_id;
    std::optional<std::size_t> selected_index;
    bool exploit_applied = false;
    FallbackReason fallback = FallbackReason::none;
    double confidence = 0.0;
    double utility_cp = 0.0;
    double exploit_gain_cp = 0.0;
    double downside_cp = 0.0;
    std::size_t excluded_count = 0;
};

/* {
  "責務": "安全条件を満たす候補から、相手の応手分布を使って搾取の効用が最大の手を選ぶ。信頼度が足りない時は基準手へ戻す",
  "処理": [
    "候補が空なら no_candidates を返す",
    "詰み・強制負けの恐れがある候補を除外する",
    "基準の最良評価から max_robust_drop_cp 以上悪化する候補を除外する",
    "基準手（除外後の最良評価、同点は入力順の先）を求める",
    "信頼度が min_confidence 未満なら基準手を low_confidence として返す",
    "被覆率が min_coverage 以上の候補について、期待応手評価・最悪応手の下振れを求め、効用 = 基準 + 信頼度 * 利得 - 罰則 * 下振れ を計算する",
    "効用最大の候補を選ぶ（同点は基準評価の高い方、さらに入力順の先）"
  ],
  "引数": {
    "model": "応手分布を持つ相手モデル（設定を含む）",
    "candidates": "候補の一覧。順序が同点時の決定規則になる"
  },
  "戻り値": "選択結果と根拠",
  "副作用": "なし",
  "エラー": "候補の move_id が空、評価値が非有限、応手IDが空の場合は std::invalid_argument",
  "補足": "固定式を最終仕様とせず、重みと閾値は ModelConfig で差し替える。深い探索による搾取の否定は未実装（依存: #217 の探索結果）"
} */
SelectionResult select_safe_exploit(const ResponseModel& model, std::span<const ExploitCandidate> candidates);

} // namespace kadoka::opponent_model
