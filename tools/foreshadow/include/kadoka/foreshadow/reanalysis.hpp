#pragma once

#include "kadoka/foreshadow/foreshadow.hpp"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace kadoka::foreshadow {

/*
{
  "責務": { "GameRecord": "再解析する完了した対局の棋譜を保持する" },
  "フィールド": {
    "game_id": "対局の識別子（空でない）",
    "moves": "着手の識別子（USI など）の一覧。偶数の添字が先手、奇数が後手"
  }
}
*/
struct GameRecord {
    std::string game_id;
    std::vector<std::string> moves;
};

/*
{
  "責務": { "CounterfactualSample": "同じ相手方策・同じ seed で得た、実際と代替の事象の価値を保持する" },
  "フィールド": {
    "actual_value": "実際の履歴の価値（先手視点、有限）",
    "counterfactual_value": "着手を代替した履歴の価値（先手視点、有限）"
  }
}
*/
struct CounterfactualSample {
    double actual_value = 0.0;
    double counterfactual_value = 0.0;
};

/*
{
  "責務": { "ReanalysisPort": "事象の検出・代替合法手・反事実の再生・着手間の依存を提供する接続口（Core #217 の実装を差し込む）" },
  "補足": [
    "Core（#217）の盤面・合法手・終局判定と強い評価器につなぐ実装は本ファイルに含めない",
    "価値はすべて先手視点で返す。着手側の視点への変換は reanalyze_game が行う"
  ]
}
*/
class ReanalysisPort {
  public:
    /*
    { "責務": { "~ReanalysisPort": "派生実装を安全に破棄する" } }
    */
    virtual ~ReanalysisPort() = default;

    /*
    {
      "責務": { "detect_events": "棋譜の将来の重要事象を検出する（検出器は交換可能）" },
      "引数": { "game": "棋譜" },
      "戻り値": { "events": "事象の一覧" }
    }
    */
    virtual std::vector<FutureEvent> detect_events(const GameRecord& game) = 0;

    /*
    {
      "責務": { "alternative_moves": "指定の手数で実際の手と置き換える合法な代替手を強い順に返す" },
      "引数": { "game": "棋譜", "ply": "置き換える手数" },
      "戻り値": { "moves": "代替手の一覧。代替がなければ空" }
    }
    */
    virtual std::vector<std::string> alternative_moves(const GameRecord& game, std::size_t ply) = 0;

    /*
    {
      "責務": { "immediate_effect": "指した直後の効果を返す" },
      "引数": { "game": "棋譜", "ply": "着手の手数" },
      "戻り値": { "effect": "先手視点の直後の評価の変化（有限）" }
    }
    */
    virtual double immediate_effect(const GameRecord& game, std::size_t ply) = 0;

    /*
    {
      "責務": { "replay": "着手を代替手に置き換え、同じ相手方策と seed で事象の価値を比較する" },
      "引数": {
        "game": "棋譜", "ply": "置き換える手数", "alternative": "代替手", "event": "比較する事象",
        "seed": "相手方策の seed（実際と代替で同じ値を使う）"
      },
      "戻り値": { "sample": "比較の結果。再生できない時は未設定" }
    }
    */
    virtual std::optional<CounterfactualSample> replay(const GameRecord& game, std::size_t ply,
                                                       const std::string& alternative, const FutureEvent& event,
                                                       std::uint64_t seed) = 0;

    /*
    {
      "責務": { "move_dependency": "後の着手が先の着手に依存する強さを返す（着手間の連鎖の観測）" },
      "引数": { "game": "棋譜", "from_ply": "先の着手の手数", "to_ply": "後の着手の手数" },
      "戻り値": { "dependency": "0以上1以下。依存がなければ 0" },
      "補足": [ "既定は依存なし。観測できる実装だけが上書きする" ]
    }
    */
    virtual double move_dependency(const GameRecord& game, std::size_t from_ply, std::size_t to_ply) {
        (void)game;
        (void)from_ply;
        (void)to_ply;
        return 0.0;
    }
};

/*
{
  "責務": { "ReanalysisConfig": "再解析の seed・代替手の数・再生の予算・ラベルの閾値を設定する" },
  "フィールド": {
    "scoring": "伏線評価の設定",
    "seeds": "反事実で使う相手方策の seed（空でない）",
    "max_alternatives": "1手につき比較する代替手の上限（1以上）。既定は仮の値 #371",
    "max_replays": "再生の回数の上限（計算予算）。既定は仮の値 #371",
    "quiet_epsilon": "直後の効果の絶対値がこれ以下なら静かな手とする（0以上）。既定は仮の値 #371"
  }
}
*/
struct ReanalysisConfig {
    ForeshadowConfig scoring{};
    std::vector<std::uint64_t> seeds = {1, 2, 3}; // 仮の値 #371
    std::size_t max_alternatives = 3;             // 仮の値 #371
    std::size_t max_replays = 100000;             // 仮の値 #371
    double quiet_epsilon = 30.0;                  // 仮の値 #371
};

/*
{
  "責務": { "StopReason": "処理が止まった理由を表す" },
  "補足": [ "completed 以外の時、出力は途中までの結果である" ]
}
*/
enum class StopReason : std::uint8_t {
    completed,
    budget_exhausted,
    cancelled,
    terminal_position,
    no_candidates,
};

/*
{
  "責務": { "PayoffStatus": "着手の伏線の回収状況を表す（未回収も記録する）" },
  "補足": [
    "realized: 期限内に正の寄与があった",
    "unrealized: 期限まで対局が続き、正の寄与が無かった",
    "pending: 期限より前に対局が終わり、判定できない（打ち切り）"
  ]
}
*/
enum class PayoffStatus : std::uint8_t {
    realized,
    unrealized,
    pending,
};

/*
{
  "責務": { "ExampleLabel": "学習データの正例と、負例の理由を表す" },
  "補足": [
    "positive: 後で効き、即効性を差し引いても価値が残る",
    "never_used: 比較できる将来事象が無かった",
    "same_without: 代替手でも将来の価値が変わらないか、上回った",
    "delayed_bad: 直後に損をし、後でも効かなかった",
    "immediately_valuable: 直後の価値が遅延寄与以上",
    "opponent_dependent: 相手の特定の応手でだけ効く偽伏線"
  ]
}
*/
enum class ExampleLabel : std::uint8_t {
    positive,
    never_used,
    same_without,
    delayed_bad,
    immediately_valuable,
    opponent_dependent,
};

/*
{
  "責務": { "MoveAnalysis": "1手の再解析の結果（記録・内訳・期限・回収状況・ラベル）を保持する" },
  "フィールド": {
    "trace": "着手側の視点の MoveCreditTrace",
    "breakdown": "安全下限の罰則を含まない伏線評価の内訳",
    "deadline_ply": "回収の期限（着手の手数 + max_delay）",
    "status": "回収状況",
    "label": "学習データのラベル",
    "quiet": "直後の効果が小さい静かな手なら true"
  }
}
*/
struct MoveAnalysis {
    MoveCreditTrace trace{};
    ForeshadowBreakdown breakdown{};
    std::size_t deadline_ply = 0;
    PayoffStatus status = PayoffStatus::pending;
    ExampleLabel label = ExampleLabel::never_used;
    bool quiet = false;
};

/*
{
  "責務": { "ReanalysisResult": "1局の再解析の出力を保持する" },
  "フィールド": {
    "game_id": "対局の識別子",
    "game_length": "棋譜の手数",
    "moves": "解析した手の一覧（手数の順）",
    "graph": "着手・事象・連鎖のグラフ",
    "replays": "反事実の再生回数（計算コスト）",
    "stop_reason": "停止理由"
  }
}
*/
struct ReanalysisResult {
    std::string game_id;
    std::size_t game_length = 0;
    std::vector<MoveAnalysis> moves;
    ForeshadowGraph graph{};
    std::size_t replays = 0;
    StopReason stop_reason = StopReason::completed;
};

/*
{
  "責務": { "label_example": "内訳と直後の効果から学習データのラベルを決める" },
  "引数": { "breakdown": "伏線評価の内訳", "immediate_effect": "着手側視点の直後の効果", "has_observation": "採用できる比較があるか" },
  "戻り値": { "label": "ExampleLabel（opponent_dependent は返さない。応手の評価で付ける）" }
}
*/
ExampleLabel label_example(const ForeshadowBreakdown& breakdown, double immediate_effect, bool has_observation);

/*
{
  "責務": { "reanalyze_game": "完了した棋譜を後解析し、各手の反事実と遅延 credit を求める（offline reanalysis pipeline）" },
  "処理": [
    "1: 事象を検出し、各手について遅延区間内の事象だけを対象にする",
    "2: 代替手を max_alternatives まで取り、同じ seed 列で実際と代替の価値を比べて平均する",
    "3: 着手側にとって最も良い代替手との差を因果にする（過大評価を避ける）",
    "4: 記録・内訳・回収状況・ラベル・グラフ（連鎖の辺を含む）を作る"
  ],
  "引数": {
    "game": "棋譜", "port": "接続口", "config": "再解析の設定",
    "cancelled": "true を返すと打ち切る取消の確認（空なら取消なし）"
  },
  "戻り値": { "result": "解析の結果。予算切れや取消の時は途中までの手を返す" },
  "副作用": "port の呼び出しのみ",
  "エラー": "設定や棋譜、port の値が不正な時は std::invalid_argument",
  "補足": [ "手の途中で予算が尽きた場合、その手は結果に含めない（不完全な比較で判定しないため）" ]
}
*/
ReanalysisResult reanalyze_game(const GameRecord& game, ReanalysisPort& port, const ReanalysisConfig& config,
                                const std::function<bool()>& cancelled = {});

/*
{
  "責務": { "TrainingExample": "予測器の学習データ1件を保持する" },
  "フィールド": {
    "features": "着手する直前の局面と手の特徴（将来の情報を含めない）",
    "positive_delays": "正の寄与があった事象の遅延の一覧（負例は空）",
    "observed_horizon": "対局で観測できた遅延の上限（打ち切りの判定に使う）"
  }
}
*/
struct TrainingExample {
    std::vector<double> features;
    std::vector<std::size_t> positive_delays;
    std::size_t observed_horizon = 0;
};

/*
{
  "責務": { "make_training_examples": "再解析の結果を予測器の学習データへ変換する" },
  "引数": {
    "result": "再解析の結果",
    "features_at": "手数を受けて直前の局面と手の特徴を返す関数（特徴抽出の接続口）",
    "config": "遅延区間の設定"
  },
  "戻り値": { "examples": "学習データ。opponent_dependent の手は負例にする" },
  "エラー": "features_at が空なら std::invalid_argument"
}
*/
std::vector<TrainingExample> make_training_examples(const ReanalysisResult& result,
                                                    const std::function<std::vector<double>(std::size_t)>& features_at,
                                                    const ForeshadowConfig& config);

/*
{
  "責務": { "PredictorConfig": "予測器の区間数・学習率・反復を設定する" },
  "フィールド": {
    "buckets": "遅延区間の分割数（1以上）。既定は仮の値 #371",
    "learning_rate": "勾配の刻み（正）。既定は仮の値 #371",
    "epochs": "学習データを順に使う回数（1以上）。既定は仮の値 #371"
  }
}
*/
struct PredictorConfig {
    std::size_t buckets = 4;    // 仮の値 #371
    double learning_rate = 0.1; // 仮の値 #371
    std::size_t epochs = 200;   // 仮の値 #371
};

/*
{
  "責務": { "ForeshadowPredictor": "P(遅延区間 k で回収 | 局面, 手) を区間ごとのロジスティック回帰で予測する" },
  "補足": [ "乱数を使わず、同じ学習データから同じ重みを作る" ]
}
*/
class ForeshadowPredictor {
  public:
    /*
    {
      "責務": { "ForeshadowPredictor": "特徴の次元と遅延区間を決めて重みを 0 で作る" },
      "引数": { "feature_count": "特徴の次元（1以上）", "scoring": "遅延区間", "config": "学習の設定" },
      "エラー": "値が不正なら std::invalid_argument"
    }
    */
    ForeshadowPredictor(std::size_t feature_count, const ForeshadowConfig& scoring, const PredictorConfig& config);

    /*
    {
      "責務": { "train": "学習データで重みを更新する" },
      "処理": [ "1: 観測が区間の上端まで届かず正例も無い組は打ち切りとして除く", "2: 残りを順に勾配降下する" ],
      "引数": { "examples": "学習データ" },
      "エラー": "次元の違いや非有限の特徴は std::invalid_argument"
    }
    */
    void train(std::span<const TrainingExample> examples);

    /*
    {
      "責務": { "predict": "区間ごとの回収確率（payoff 曲線）を返す" },
      "引数": { "features": "着手する直前の特徴" },
      "戻り値": { "probabilities": "区間の数の確率（遅延の短い順）" },
      "エラー": "次元の違いや非有限の特徴は std::invalid_argument"
    }
    */
    std::vector<double> predict(std::span<const double> features) const;

    /*
    {
      "責務": { "priority": "確率と区間の遅延の係数の積和を、候補の並べ替えの優先度として返す" },
      "引数": { "features": "着手する直前の特徴" },
      "戻り値": { "priority": "大きいほど先に深く調べる" }
    }
    */
    double priority(std::span<const double> features) const;

    /*
    {
      "責務": { "brier_by_bucket": "区間ごとの予測の校正（Brier score）を返す" },
      "引数": { "examples": "評価用の学習データ（学習に使っていないもの）" },
      "戻り値": { "scores": "区間ごとの二乗誤差の平均。評価できる例が無い区間は未設定" }
    }
    */
    std::vector<std::optional<double>> brier_by_bucket(std::span<const TrainingExample> examples) const;

  private:
    /*
    { "責務": { "bucket_range": "区間の番号から遅延の下端と上端を返す" }, "引数": { "bucket": "区間の番号" }, "戻り値": { "range": "下端と上端（両端を含む）" } }
    */
    std::pair<std::size_t, std::size_t> bucket_range(std::size_t bucket) const;

    /*
    {
      "責務": { "label_of": "学習データの区間ごとの正解を返す" },
      "引数": { "example": "学習データ", "bucket": "区間の番号" },
      "戻り値": { "label": "1 は回収、0 は回収なし、未設定は打ち切り" }
    }
    */
    std::optional<double> label_of(const TrainingExample& example, std::size_t bucket) const;

    ForeshadowConfig scoring_;
    PredictorConfig config_;
    std::size_t feature_count_;
    std::vector<std::vector<double>> weights_; // 区間ごとの重み。末尾は切片。
};

} // namespace kadoka::foreshadow
