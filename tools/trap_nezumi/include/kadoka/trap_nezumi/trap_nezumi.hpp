#pragma once

// トラップネズミ（Issue #307）の純粋ロジック。
// Base Engine が与えた根拠（minimax 値・応手の評価値）から、相手の応手分布を推定し、
// 安全条件を満たす候補の中で期待利益が最大の手を選ぶ。盤面や Engine には依存しない。

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace kadoka::trap {

/*
{
  "責務": { "ModelConfig": "相手モデル（一般 prior と相手別の縮約推定）の初期値を保持する" },
  "フィールド": {
    "temperature_cp": "一般 prior の温度（cp）。合理的な相手は自分側の評価が低い（相手に有利な）応手を温度に応じて選ぶと想定する",
    "prior_strength": "一般 prior の強さ κ。相手別の観測数がこの値と同程度になると観測が半分ずつ効く",
    "confidence_scale": "観測数から信頼度を作る基準 C0。信頼度は n / (n + C0) で飽和する",
    "mistake_gap_cp": "観測応手が最善応手より何 cp 以上悪ければ『ミス』とみなすかの閾値",
    "calibration_ece_limit": "校正誤差 ECE がこの値で校正係数が 0 になる上限",
    "calibration_no_data": "校正データが無い時の校正係数",
    "timing_slow_ms": "思考時間特徴が有効な時、これ以上なら slow と分類する閾値（ミリ秒）",
    "use_timing": "思考時間特徴を文脈へ加えるか。false なら時間情報は無視する"
  },
  "補足": [
    "初期値はすべて仮値。閾値の実測による決定は #307 の実測フェーズで行う",
    "use_timing と各値は config_hash に含める"
  ]
}
*/
struct ModelConfig {
    double temperature_cp = 100.0;      // 仮値 #307
    double prior_strength = 8.0;        // 仮値 #307
    double confidence_scale = 10.0;     // 仮値 #307
    double mistake_gap_cp = 50.0;       // 仮値 #307
    double calibration_ece_limit = 0.2; // 仮値 #307
    double calibration_no_data = 0.5;   // 仮値 #307
    double timing_slow_ms = 3000.0;     // 仮値 #307
    bool use_timing = false;
};

/*
{
  "責務": { "PolicyConfig": "安全な搾取の方針（許容損失・利益の上限・信頼度の下限）を保持する" },
  "フィールド": {
    "max_loss_cp": "基準評価（robust 値）が最善候補より何 cp まで悪化する候補を許すか",
    "gain_cap_cp": "搾取による利益の上限（cp）。無制限の搾取は非目標のため上限を置く",
    "min_confidence": "これ未満の信頼度では搾取せず基準手（baseline）へ戻す"
  },
  "補足": ["すべて仮値。#307 の実測後に定義する"]
}
*/
struct PolicyConfig {
    double max_loss_cp = 50.0;   // 仮値 #307
    double gain_cap_cp = 100.0;  // 仮値 #307
    double min_confidence = 0.3; // 仮値 #307
};

/*
{
  "責務": { "ReplyCandidate": "候補手に対する相手の応手1件と、その応手後の自分側評価を表す" },
  "フィールド": {
    "reply_id": "応手の識別子（局面内で一意）",
    "reply_key": "相手別観測を集計する応手の種類キー（例: 取り・成り・王手・通常）",
    "value_cp": "この応手が起きた後の自分側評価（cp、有限値）"
  }
}
*/
struct ReplyCandidate {
    std::string reply_id;
    std::string reply_key;
    double value_cp = 0.0;
};

/*
{
  "責務": { "MoveCandidate": "自分の合法手1つ分の根拠（基準評価・禁止フラグ・応手一覧）を表す" },
  "フィールド": {
    "move_id": "手の識別子。同点の決定順にも使う",
    "base_value_cp": "Base Engine の minimax 評価（cp、有限値）",
    "forced_loss": "詰み・強制負けを誘発する手なら true。true の手は搾取の候補から必ず除外する",
    "replies": "相手の応手と、その後の自分側評価の一覧。空なら搾取は行わない"
  }
}
*/
struct MoveCandidate {
    std::string move_id;
    double base_value_cp = 0.0;
    bool forced_loss = false;
    std::vector<ReplyCandidate> replies;
};

/*
{
  "責務": { "Observation": "相手が実際に指した1手の観測を表す。相手別プロファイルの更新に使う" },
  "フィールド": {
    "opponent_id": "相手の識別子（個体の ID。モデル版とは区別する）",
    "context": "局面の文脈（例: 静かな局面・候補の多い局面）",
    "think_ms": "相手の思考時間（ミリ秒）。無ければ省略する",
    "observed_key": "実際に指された応手の reply_key",
    "gap_cp": "最善応手との評価差（cp、0以上）。mistake_gap_cp 以上なら『ミス』として集計する",
    "outcomes": "予測（応手ごとの確率）と実際に指されたかの組。校正の集計に使う"
  }
}
*/
struct Observation {
    std::string opponent_id;
    std::string context;
    std::optional<double> think_ms;
    std::string observed_key;
    double gap_cp = 0.0;
    struct Outcome {
        double predicted = 0.0;
        bool observed = false;
    };
    std::vector<Outcome> outcomes;
};

/*
{
  "責務": { "ContextStats": "1つの文脈での相手の応手の観測回数と、ミスの集計を保持する" },
  "フィールド": {
    "counts": "応手キーごとの観測回数（キー順）",
    "total": "文脈内の総観測数",
    "mistakes": "mistake_gap_cp 以上のミスの回数",
    "mistake_gap_sum_cp": "ミスの評価差の合計（cp）"
  }
}
*/
struct ContextStats {
    std::map<std::string, std::uint64_t> counts;
    std::uint64_t total = 0;
    std::uint64_t mistakes = 0;
    double mistake_gap_sum_cp = 0.0;
};

/*
{
  "責務": { "CalibrationStats": "予測確率と実際の出現の一致を10分割のビンで集計し、校正誤差を求める" },
  "フィールド": {
    "bin_count": "ビンごとの件数",
    "bin_predicted_sum": "ビンごとの予測確率の合計",
    "bin_hit_sum": "ビンごとの実際の出現数の合計"
  }
}
*/
struct CalibrationStats {
    std::uint64_t samples = 0;
    std::array<std::uint64_t, 10> bin_count{};
    std::array<double, 10> bin_predicted_sum{};
    std::array<double, 10> bin_hit_sum{};

    // {
    //   責務: "expected_calibration_error: 予測確率と実際の出現率の差を件数で重み付けした平均（ECE）を返す",
    //   処理: ["件数が0なら nullopt を返す", "各ビンの |平均予測 - 出現率| に件数の割合を掛けて合計する"],
    //   戻り値: { "ece": "0以上1以下の校正誤差。データが無ければ nullopt" }
    // }
    [[nodiscard]] std::optional<double> expected_calibration_error() const;
};

/*
{
  "責務": { "OpponentProfile": "1体の相手の観測（文脈別の応手分布・ミス・校正）を保持し、保存と復元を行う" },
  "フィールド": {
    "opponent_id": "相手の識別子",
    "contexts": "文脈キーごとの ContextStats",
    "calibration": "予測と実際の校正の集計"
  },
  "補足": [
    "未観測の相手は contexts が空で、予測は一般 prior へ戻る（未知相手）",
    "保存形式は版番号付きのテキストで、parse は未知の版を拒否する"
  ]
}
*/
class OpponentProfile {
  public:
    explicit OpponentProfile(std::string opponent_id);

    // {
    //   責務: "observe: 1手の観測で応手の件数・ミス・校正を更新する",
    //   処理: ["opponent_id が一致するか検査する", "思考時間特徴を有効なら文脈キーへ加える", "応手件数を1増やす", "gap_cp が閾値以上ならミスとして集計する", "outcomes を校正ビンへ加える"],
    //   引数: { "observation": "観測1件", "config": "文脈キーとミス閾値の設定" },
    //   戻り値: [],
    //   副作用: { "profile": "件数・ミス・校正の集計を更新する" },
    //   エラー: { "std::invalid_argument": "opponent_id が一致しない、または値が NaN・無限大・負の gap_cp" }
    // }
    void observe(const Observation& observation, const ModelConfig& config);

    // {
    //   責務: "find: 文脈キーの統計を返す。未観測なら nullptr を返す",
    //   引数: { "context_key": "文脈キー（思考時間特徴の付与後）" },
    //   戻り値: { "stats": "統計への参照。無ければ nullptr" }
    // }
    [[nodiscard]] const ContextStats* find(const std::string& context_key) const;

    // {
    //   責務: "serialize: プロファイルを版番号付きのテキストへ変換する",
    //   戻り値: { "text": "保存用テキスト（1行1項目、キー順）" }
    // }
    [[nodiscard]] std::string serialize() const;

    // {
    //   責務: "parse: serialize の出力からプロファイルを復元する",
    //   引数: { "text": "serialize の出力" },
    //   戻り値: { "profile": "復元したプロファイル" },
    //   エラー: { "std::invalid_argument": "版が違う、または形式が壊れている" }
    // }
    [[nodiscard]] static OpponentProfile parse(const std::string& text);

    [[nodiscard]] const std::string& opponent_id() const {
        return opponent_id_;
    }
    [[nodiscard]] const std::map<std::string, ContextStats>& contexts() const {
        return contexts_;
    }
    [[nodiscard]] const CalibrationStats& calibration() const {
        return calibration_;
    }

  private:
    std::string opponent_id_;
    std::map<std::string, ContextStats> contexts_;
    CalibrationStats calibration_;
};

/*
{
  "責務": { "OpponentWeakness": "相手の局面条件付きの弱点を、文脈ごとに表す（方針ラベルではない）" },
  "フィールド": {
    "context_key": "弱点を表す文脈キー",
    "mistake_probability": "ミスの確率（0以上1以下）",
    "mistake_severity_cp": "ミスの平均評価差（cp）",
    "likely_responses": "観測件数の多い応手キー（上位3件、件数降順・キー昇順）",
    "confidence": "この文脈の信頼度（0以上1以下）",
    "sample_count": "文脈内の観測数"
  }
}
*/
struct OpponentWeakness {
    std::string context_key;
    double mistake_probability = 0.0;
    double mistake_severity_cp = 0.0;
    std::vector<std::string> likely_responses;
    double confidence = 0.0;
    std::uint64_t sample_count = 0;
};

/*
{
  "責務": { "DecisionInput": "1局面の意思決定に必要な候補・相手・文脈をまとめる" },
  "フィールド": {
    "moves": "自分の合法手の根拠一覧。空は不可",
    "context": "局面の文脈（観測時と同じ規則で文脈キーへ変換する）",
    "think_ms": "相手の思考時間の観測（無ければ省略）"
  }
}
*/
struct DecisionInput {
    std::vector<MoveCandidate> moves;
    std::string context;
    std::optional<double> think_ms;
};

/*
{
  "責務": { "SelectReason": "着手の選択理由を表す。Decision の説明に使う" },
  "フィールド": {
    "baseline_best": "搾取を使わず基準手を選んだ（搾取の利益が無いか、基準手が最善）",
    "exploit_selected": "信頼度に応じて基準手以外を搾取手として選んだ",
    "unknown_opponent": "相手の観測が無く、一般 prior へ戻して基準手を選んだ",
    "low_confidence": "信頼度が min_confidence 未満のため基準手へ戻した",
    "cancelled": "停止要求により基準手を返した",
    "all_forced_loss": "全候補が強制負けのため、基準評価最大の手を返した"
  }
}
*/
enum class SelectReason : std::uint8_t {
    baseline_best,
    exploit_selected,
    unknown_opponent,
    low_confidence,
    cancelled,
    all_forced_loss,
};

// {
//   責務: "to_string: 選択理由を固定の識別子文字列へ変換する",
//   引数: { "reason": "選択理由" },
//   戻り値: { "name": "trace に出す識別子" }
// }
[[nodiscard]] std::string to_string(SelectReason reason);

/*
{
  "責務": { "Decision": "選んだ手と、その根拠の trace（停止理由・固有 trace）を表す" },
  "フィールド": {
    "move_id": "選んだ手",
    "baseline_move_id": "搾取を使わない場合に選ぶ基準手",
    "exploit_used": "基準手と異なる手を選んだか",
    "reason": "選択理由",
    "utility_cp": "選んだ手の効用（cp）",
    "expected_cp": "選んだ手の相手分布下の期待評価（cp）",
    "worst_cp": "選んだ手の最悪応手の評価（cp）",
    "exploit_gain_cp": "選んだ手の期待評価と基準評価の差（上限 gain_cap_cp 以下）",
    "confidence": "使用した信頼度（0以上1以下）",
    "sample_count": "文脈内の観測数",
    "opponent_id": "相手の識別子",
    "model_version": "相手モデルの版（相手IDとは別に記録する）",
    "context_key": "使用した文脈キー",
    "evaluated_moves": "安全条件を通った候補数",
    "excluded_moves": "安全条件で除外した手（識別子の昇順）"
  }
}
*/
struct Decision {
    std::string move_id;
    std::string baseline_move_id;
    bool exploit_used = false;
    SelectReason reason = SelectReason::baseline_best;
    double utility_cp = 0.0;
    double expected_cp = 0.0;
    double worst_cp = 0.0;
    double exploit_gain_cp = 0.0;
    double confidence = 0.0;
    std::uint64_t sample_count = 0;
    std::string opponent_id;
    std::string model_version;
    std::string context_key;
    std::size_t evaluated_moves = 0;
    std::vector<std::string> excluded_moves;
};

// 停止要求の判定関数。true を返すと探索を打ち切る。
using StopFlag = std::function<bool()>;

/*
{
  "責務": { "TrapNezumi": "相手モデルと安全な搾取の方針から、局面ごとの着手を決める" },
  "フィールド": {
    "model": "相手モデルの設定",
    "policy": "安全な搾取の方針",
    "model_version": "相手モデルの版（例: trap-nezumi-om-v1）"
  },
  "補足": ["状態を持たない。相手ごとのプロファイルは呼び出し側が渡す"]
}
*/
class TrapNezumi {
  public:
    TrapNezumi(ModelConfig model, PolicyConfig policy, std::string model_version);

    // {
    //   責務: "context_key: 文脈と思考時間から、観測と予測で共通の文脈キーを作る",
    //   引数: { "context": "局面の文脈", "think_ms": "思考時間（無ければ省略）" },
    //   戻り値: { "key": "文脈キー" },
    //   補足: ["use_timing が false なら think_ms は無視する"]
    // }
    [[nodiscard]] std::string context_key(const std::string& context, const std::optional<double>& think_ms) const;

    // {
    //   責務: "confidence: 文脈の観測数と校正から信頼度（0以上1以下）を求める",
    //   処理: ["観測数 n から n / (n + C0) を求める", "校正誤差から係数を求め、データが無ければ calibration_no_data を使う", "両者の積を返す"],
    //   引数: { "profile": "相手のプロファイル", "key": "文脈キー" },
    //   戻り値: { "confidence": "0以上1以下" }
    // }
    [[nodiscard]] double confidence(const OpponentProfile& profile, const std::string& key) const;

    // {
    //   責務: "predict: 候補手の応手ごとに、相手が指す確率を縮約推定で求める",
    //   処理: ["応手の評価から一般 prior（温度つき softmax）を作る", "同じ reply_key の prior 質量 q を求める", "相手別件数 c に κ·q を加えて縮約し、キーごとの質量を正規化する", "各応手の確率を、その質量を q で按分して求める"],
    //   引数: { "move": "候補手", "profile": "相手のプロファイル", "key": "文脈キー" },
    //   戻り値: { "probabilities": "move.replies と同じ順の確率（合計1）。応手が無ければ空" },
    //   補足: ["観測が無い（n=0）時は一般 prior と一致する"]
    // }
    [[nodiscard]] std::vector<double> predict(const MoveCandidate& move, const OpponentProfile& profile,
                                              const std::string& key) const;

    // {
    //   責務: "decide: 安全条件を満たす候補から、信頼度で重みづけした効用が最大の手を選ぶ",
    //   処理: [
    //     "候補が空なら例外を送出する",
    //     "数値を検査する",
    //     "強制負けの手を除外し、残りが無ければ all_forced_loss として基準評価最大の手を返す",
    //     "robust = min(base, 最悪応手) を求め、最大 robust から max_loss_cp 以上悪い手を除外する",
    //     "基準手（robust 最大、同点は move_id 昇順）を求める",
    //     "停止要求があれば基準手を cancelled で返す",
    //     "文脈キーと信頼度を求め、観測が無ければ unknown_opponent、信頼度が低ければ low_confidence として基準手を返す",
    //     "安全な各候補について期待評価 E を求め、gain_cap_cp の上限で抑えて効用 (1-c)*robust + c*E を計算する",
    //     "効用最大の手を選ぶ（同点は move_id 昇順）。基準手と異なれば exploit_selected"
    //   ],
    //   引数: { "input": "候補・文脈・思考時間", "profile": "相手のプロファイル", "stop": "停止要求の判定（省略可）" },
    //   戻り値: { "decision": "選んだ手と trace" },
    //   副作用: { "なし": "入力とプロファイルを変更しない" },
    //   エラー: { "std::invalid_argument": "候補が空、値が NaN・無限大、または同じ move_id が重複する" },
    //   補足: ["相手が最善を指す最悪ケースは robust で守り、搾取の利益は信頼度でのみ加える"]
    // }
    [[nodiscard]] Decision decide(const DecisionInput& input, const OpponentProfile& profile,
                                  const StopFlag& stop = {}) const;

    // {
    //   責務: "weakness: 文脈ごとの相手の弱点（ミス確率・ミスの大きさ・よく指す応手）を返す",
    //   引数: { "profile": "相手のプロファイル", "key": "文脈キー" },
    //   戻り値: { "weakness": "弱点の表現。観測が無ければ確率と件数は 0" }
    // }
    [[nodiscard]] OpponentWeakness weakness(const OpponentProfile& profile, const std::string& key) const;

    // {
    //   責務: "config_hash: モデル・方針・特徴の設定から 16 進の FNV-1a ハッシュを作る（manifest への記録用）",
    //   戻り値: { "hash": "16文字の小文字 16 進文字列" },
    //   補足: ["use_timing の有無も含める"]
    // }
    [[nodiscard]] std::string config_hash() const;

    [[nodiscard]] const ModelConfig& model() const {
        return model_;
    }
    [[nodiscard]] const PolicyConfig& policy() const {
        return policy_;
    }
    [[nodiscard]] const std::string& model_version() const {
        return model_version_;
    }

  private:
    ModelConfig model_;
    PolicyConfig policy_;
    std::string model_version_;
};

/*
{
  "責務": { "adapt_risk": "局面の形勢と持ち時間から、搾取の方針を一時的に調整する（設定は変えず、新しい値を返す）" },
  "処理": [
    "値の有限性を検査する",
    "形勢が +300cp 以上なら許容損失と利益上限を半分にする（堅さを優先）",
    "形勢が -300cp 以下なら許容損失と利益上限を1.5倍にする（逆転の確率を優先）",
    "持ち時間の残り割合が 0.1 未満なら利益上限を 0 にして搾取を止める（計算量の抑制）"
  ],
  "引数": {
    "base": "基準の方針",
    "score_cp": "自分側から見た形勢（cp）",
    "remaining_ratio": "自分の持ち時間の残り割合（0以上1以下）"
  },
  "戻り値": { "policy": "調整後の方針" },
  "エラー": { "std::invalid_argument": "値が NaN・無限大、または残り割合が範囲外" }
}
*/
[[nodiscard]] PolicyConfig adapt_risk(const PolicyConfig& base, double score_cp, double remaining_ratio);

/*
{
  "責務": { "ExpertBudget": "メリースライム等の上位 Meta-AI が与える計算予算と採用条件を表す" },
  "フィールド": {
    "max_extra_latency_ms": "トラップネズミの追加で許す遅延（ミリ秒）",
    "min_confidence": "採用に必要な信頼度",
    "min_exploit_gain_cp": "採用に必要な搾取の利益（cp）"
  }
}
*/
struct ExpertBudget {
    double max_extra_latency_ms = 100.0; // 仮値 #307
    double min_confidence = 0.3;         // 仮値 #307
    double min_exploit_gain_cp = 10.0;   // 仮値 #307
};

/*
{
  "責務": { "ExpertTelemetry": "Meta-AI へ返す Expert telemetry（推定応手・弱点・搾取候補）を表す" },
  "フィールド": {
    "move_id": "最終的に選んだ手",
    "exploit_candidate": "搾取候補の手（基準手と同じなら空ではなく同じ手）",
    "confidence": "信頼度",
    "exploit_gain_cp": "搾取の利益（cp）",
    "extra_latency_ms": "追加の計算時間（ミリ秒）",
    "weakness": "局面の文脈の弱点",
    "predicted_responses": "選んだ手の推定応手（応手ID と確率の組）"
  }
}
*/
struct ExpertTelemetry {
    std::string move_id;
    std::string exploit_candidate;
    double confidence = 0.0;
    double exploit_gain_cp = 0.0;
    double extra_latency_ms = 0.0;
    OpponentWeakness weakness;
    std::vector<std::pair<std::string, double>> predicted_responses;
};

// {
//   責務: "accept_expert_budget: telemetry が予算の採用条件を満たすかを判定する",
//   処理: ["信頼度が min_confidence 以上か確かめる", "搾取の利益が min_exploit_gain_cp 以上か確かめる", "追加遅延が max_extra_latency_ms 以下か確かめる"],
//   引数: { "telemetry": "トラップネズミの telemetry", "budget": "上位 Meta-AI の予算" },
//   戻り値: { "accepted": "3条件すべて満たせば true" }
// }
[[nodiscard]] bool accept_expert_budget(const ExpertTelemetry& telemetry, const ExpertBudget& budget);

/*
{
  "責務": { "MatchRecord": "1局の結果（相手の系統・モデルの ON/OFF・搾取の使用と失敗）を表す" },
  "フィールド": {
    "opponent_family": "相手の系統（集計の行）",
    "opponent_id": "相手の個体ID（held-out の判定に使う）",
    "model_on": "相手モデルを使ったか",
    "heldout": "held-out 相手の対局か",
    "score": "結果（勝ち 1、引き分け 0.5、負け 0）",
    "exploit_used": "この局で搾取手を指したか",
    "trap_failed": "搾取手が外れて不利になったか"
  }
}
*/
struct MatchRecord {
    std::string opponent_family;
    std::string opponent_id;
    bool model_on = false;
    bool heldout = false;
    double score = 0.0;
    bool exploit_used = false;
    bool trap_failed = false;
};

/*
{
  "責務": { "FamilySummary": "系統ごとの ON/OFF の勝率、利益、95%区間を表す（matchup 行）" },
  "フィールド": {
    "comparable": "ON と OFF の両方の対局があるか",
    "win_on": "モデル ON の平均得点", "win_off": "モデル OFF の平均得点",
    "gain": "win_on - win_off（exploit gain）", "ci_low": "gain の95%区間の下限", "ci_high": "gain の95%区間の上限"
  }
}
*/
struct FamilySummary {
    std::string opponent_family;
    std::uint64_t games_on = 0;
    std::uint64_t games_off = 0;
    bool comparable = false;
    double win_on = 0.0;
    double win_off = 0.0;
    double gain = 0.0;
    double ci_low = 0.0;
    double ci_high = 0.0;
};

/*
{
  "責務": { "EvaluationSummary": "AI Pool の対局結果から、matchup 行列・利益・失敗率・回帰・held-out 分離を集計する" },
  "フィールド": {
    "families": "系統ごとの FamilySummary（系統名の昇順）",
    "overall_gain": "比較可能な全対局を通した gain",
    "worst_regression": "比較可能な系統の gain の最小値（負なら回帰）",
    "trap_failure_rate": "搾取手を指した局のうち搾取が外れた割合",
    "heldout_split_ok": "held-out の相手が学習側の ID と重ならないか"
  }
}
*/
struct EvaluationSummary {
    std::vector<FamilySummary> families;
    double overall_gain = 0.0;
    double worst_regression = 0.0;
    double trap_failure_rate = 0.0;
    bool heldout_split_ok = true;
};

// {
//   責務: "summarize: 対局記録を系統別・全体別に集計し、held-out の分離を検査する",
//   処理: ["系統ごとに ON/OFF の平均得点と差を求める", "差の95%区間を正規近似で求める", "全体の gain・最悪の回帰・搾取の失敗率を求める", "held-out の ID が training_ids に含まれないか検査する"],
//   引数: { "records": "対局記録", "training_ids": "学習側に使った相手 ID の集合" },
//   戻り値: { "summary": "集計結果" },
//   エラー: { "std::invalid_argument": "得点が 0 以上 1 以下の範囲外" }
// }
[[nodiscard]] EvaluationSummary summarize(const std::vector<MatchRecord>& records,
                                          const std::set<std::string>& training_ids);

} // namespace kadoka::trap
