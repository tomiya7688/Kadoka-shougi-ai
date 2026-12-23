#pragma once

/*
{
  "責務": "迷宮の入口の複雑性指標・安全帯・勝ち帯・予算・候補選択・失敗分類・変換率を、局面に依存しない純粋な計算として提供する",
  "依存": ["標準ライブラリのみ（Core・探索器には依存しない）"]
}
*/

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string_view>
#include <vector>

namespace kadoka::maze {

// 迷宮の入口の公式版と、比較用の純粋版（Issue #326 の Pure/Reference 変種）
enum class MazeVariant : std::uint8_t {
    Official,
    PureComplexityMaximizer,
    PureSafeComplexitySelector,
    PureAsymmetricSearchComplexity,
};

// 局面ごとの複雑化の予算（Complexity Budget）
enum class MazeBudget : std::uint8_t {
    Ahead,
    Equal,
    Behind,
    ProvenWin,
};

/*
{
  "責務": { "SafetyConfig": "安全帯と勝ち帯の閾値を保持する（単位はcp）" },
  "フィールド": {
    "safety_cap_cp": "最善手からこの値より下の根手は、どの予算でも選ばない（安全の上限。既定値 #326）",
    "winning_cp": "この値以上の評価を勝ちの局面とみなす（既定値 #326）",
    "proven_win_cp": "この値以上を決着済みの勝ちとみなし、複雑化より変換を優先する（既定値 #326）",
    "forced_loss_score_cp": "この値以下を詰みや千日手による負けの評価とみなす（Core の詰み点 -1000000 の近傍）"
  },
  "補足": ["既定値は調整前の設定（#326）。対局試験で変わり得るため、変えた時は設定の hash も変える"]
}
*/
struct SafetyConfig {
    int safety_cap_cp = 300;            // 既定値 #326
    int winning_cp = 300;               // 既定値 #326
    int proven_win_cp = 1500;           // 既定値 #326
    int forced_loss_score_cp = -500000; // 既定値 #326
};

/*
{
  "責務": { "PredictorWeights": "複雑性の予測に使う線形モデルの重みを保持する（学習前の固定値）" },
  "フィールド": {
    "opponent_plausible": "相手の有力応手1つ当たりの重み",
    "opponent_replies": "相手の合法応手1つ当たりの重み",
    "tactical": "戦術的な要素1つ当たりの重み",
    "reply_instability": "相手の有力応手の評価の標準偏差（cp）1つ当たりの重み",
    "method_disagreement": "別手法と最善手が食い違った数1つ当たりの重み",
    "self_per_reply": "未分析の子局面で自分が必要な相手応手数1つ当たりの自分の負荷の重み",
    "overpay_per_100cp": "最善手より下げた評価100cp当たりの損失の重み（複雑化の支払い）"
  },
  "補足": ["学習データがまだ無いため、既定値は調整前の固定重み（#326）。学習型の重みは別途の承認で入れる"]
}
*/
struct PredictorWeights {
    double opponent_plausible = 1.0;  // 既定値 #326
    double opponent_replies = 0.02;   // 既定値 #326
    double tactical = 0.5;            // 既定値 #326
    double reply_instability = 0.01;  // 既定値 #326
    double method_disagreement = 1.0; // 既定値 #326
    double self_per_reply = 0.03;     // 既定値 #326
    double overpay_per_100cp = 0.5;   // 既定値 #326
};

/*
{
  "責務": { "RootCandidateSample": "根手1つ分の、探索と分析で得た入力を保持する" },
  "フィールド": {
    "score_cp": "根手の評価（手番側の視点）",
    "forced_loss": "読みで自分の負けが確定している（詰みや千日手の負け）",
    "opponent_replies": "指した後の相手の合法応手数",
    "opponent_plausible": "相手の有力応手数（1手読みで最善に近い応手）",
    "tactical": "戦術的な要素の数（駒取り・王手・成り・打ち・相手応手の駒取りと王手）",
    "reply_score_stddev": "相手の有力応手の評価の標準偏差（cp）",
    "method_disagreement": "別手法の最善手と食い違った数（0から2）",
    "cached": "Maze Memory に分析済みの子局面があるか"
  }
}
*/
struct RootCandidateSample {
    int score_cp = 0;
    bool forced_loss = false;
    std::uint32_t opponent_replies = 0;
    std::uint32_t opponent_plausible = 0;
    std::uint32_t tactical = 0;
    double reply_score_stddev = 0.0;
    std::uint32_t method_disagreement = 0;
    bool cached = false;
};

/*
{
  "責務": { "ComplexityVector": "複雑性を単一の値へ潰さず、成分ごとに保持する" },
  "フィールド": {
    "branch": "相手の有力応手と合法応手に由来する分岐の成分",
    "evaluation": "相手の有力応手の評価の揺れに由来する成分",
    "method": "別手法との不一致に由来する成分",
    "tactical": "戦術的な要素に由来する成分",
    "opponent_difficulty": "相手にとっての難しさ（上記の和）",
    "self_difficulty": "自分にとっての難しさ（未分析の子局面ほど大きい）",
    "asymmetric": "相手の難しさから自分の難しさを引いた値（迷宮の主指標）"
  }
}
*/
struct ComplexityVector {
    double branch = 0.0;
    double evaluation = 0.0;
    double method = 0.0;
    double tactical = 0.0;
    double opponent_difficulty = 0.0;
    double self_difficulty = 0.0;
    double asymmetric = 0.0;
};

/*
{
  "責務": { "MazeEpisode": "1回の迷宮の作成と、その後の対局結果を失敗分類へ渡す入力を保持する" },
  "フィールド": {
    "won_before": "迷宮を作る前に勝ちの局面だったか",
    "self_lost": "迷宮の後に自分が負けたか",
    "drew_from_winning": "勝ちの局面から引き分けへ落ちたか",
    "score_drop_cp": "迷宮の作成で下げた評価（cp。負の値は0として扱う）",
    "overpay_threshold_cp": "複雑化の支払いが大きいとみなす評価の下げ幅（cp。既定値 #326）",
    "high_complexity": "迷宮の複雑性が上位にあったか",
    "legal_moves": "迷宮の局面の合法手数",
    "plausible_moves": "迷宮の局面の有力手数",
    "collapsed": "迷宮の後の局面で有力な分岐が1つ以下に収束したか",
    "self_extra_nodes": "迷宮の作成で自分が余計に使ったノード数",
    "opponent_extra_nodes": "相手が迷宮で余計に使ったノード数（推定）",
    "cache_lookups": "Maze Memory を引いた回数",
    "cache_hits": "Maze Memory が分析済みだった回数",
    "overfit_only_one_method": "効果が特定の探索方式だけに現れたか"
  }
}
*/
struct MazeEpisode {
    bool won_before = false;
    bool self_lost = false;
    bool drew_from_winning = false;
    int score_drop_cp = 0;
    int overpay_threshold_cp = 200;
    bool high_complexity = false;
    std::uint32_t legal_moves = 0;
    std::uint32_t plausible_moves = 0;
    bool collapsed = false;
    double self_extra_nodes = 0.0;
    double opponent_extra_nodes = 0.0;
    std::uint64_t cache_lookups = 0;
    std::uint64_t cache_hits = 0;
    bool overfit_only_one_method = false;
};

// 迷宮の失敗分類（Failure taxonomy）。None は失敗なし
enum class MazeFailure : std::uint8_t {
    None,
    SelfLostInMaze,
    UnsoundComplexity,
    FakeComplexity,
    EasyForOpponent,
    ComplexityOverpay,
    DrawMaze,
    MazeCollapse,
    CacheStale,
    OpponentOverfit,
    ComputeNegative,
    WinConversionLoss,
};

/*
{
  "責務": { "ConversionSample": "複雑性が高かった局面で勝ったかを、変換率の入力として保持する" },
  "フィールド": {
    "high_complexity": "複雑性が上位にあったか",
    "won": "その後に勝ったか"
  }
}
*/
struct ConversionSample {
    bool high_complexity = false;
    bool won = false;
};

/*
{
  "責務": { "variant_registry_id": "変種の Registry ID（個体 ID の元になる名前）を返す" },
  "引数": { "variant": "変種" },
  "戻り値": { "id": "固定の識別子" },
  "副作用": { "なし": true },
  "エラー": { "なし": true }
}
*/
[[nodiscard]] std::string_view variant_registry_id(MazeVariant variant);

/*
{
  "責務": { "failure_name": "失敗分類の名前を返す" },
  "引数": { "failure": "失敗分類" },
  "戻り値": { "name": "固定の英語名" },
  "副作用": { "なし": true },
  "エラー": { "なし": true }
}
*/
[[nodiscard]] std::string_view failure_name(MazeFailure failure);

/*
{
  "責務": { "tolerance_for_budget": "予算ごとに、最善手からどれだけ下がる根手まで複雑化の候補にするかを返す" },
  "引数": { "budget": "予算" },
  "戻り値": { "tolerance_cp": "許容する評価の下げ幅（cp）。safety_cap_cp 以下の値を返す（既定値 #326）" },
  "副作用": { "なし": true },
  "エラー": { "なし": true }
}
*/
[[nodiscard]] int tolerance_for_budget(MazeBudget budget);

/*
{
  "責務": { "budget_for_score": "根の最善評価から予算を決める" },
  "引数": { "best_score_cp": "根の最善評価（手番側の視点）", "config": "安全帯と勝ち帯の閾値" },
  "戻り値": { "budget": "予算" },
  "副作用": { "なし": true },
  "エラー": { "なし": true }
}
*/
[[nodiscard]] MazeBudget budget_for_score(int best_score_cp, const SafetyConfig& config);

/*
{
  "責務": { "safety_mask": "各根手が安全帯と勝ち帯に入るかを決める" },
  "処理": [
    "自分の負けが確定した根手を候補から除く",
    "最善の評価を求める",
    "予算の許容幅と安全上限の小さい方の内側に残す",
    "残りが無ければ評価の最大の根手だけを残す"
  ],
  "引数": { "samples": "根手の入力", "budget": "予算", "config": "閾値" },
  "戻り値": { "mask": "候補として使えるかの一覧。少なくとも1つは true" },
  "副作用": { "なし": true },
  "エラー": { "samples が空": "std::invalid_argument" }
}
*/
[[nodiscard]] std::vector<bool> safety_mask(const std::vector<RootCandidateSample>& samples, MazeBudget budget,
                                            const SafetyConfig& config);

/*
{
  "責務": { "effective_branching": "評価値を温度つきの softmax にした分布の実効分岐（exp(エントロピー)）を求める" },
  "引数": { "scores_cp": "候補の評価値（cp）", "temperature_cp": "温度（cp）" },
  "戻り値": { "branching": "1以上の実効分岐。空なら0" },
  "副作用": { "なし": true },
  "エラー": { "temperature_cp が0以下": "std::invalid_argument" }
}
*/
[[nodiscard]] double effective_branching(const std::vector<int>& scores_cp, double temperature_cp);

/*
{
  "責務": { "plausible_count": "最善の評価から許容幅以内の候補数を数える" },
  "引数": { "scores_cp": "候補の評価値（cp）", "tolerance_cp": "許容幅（cp）" },
  "戻り値": { "count": "有力な候補数（最善を含む）。空なら0" },
  "副作用": { "なし": true },
  "エラー": { "tolerance_cp が負": "std::invalid_argument" }
}
*/
[[nodiscard]] std::size_t plausible_count(const std::vector<int>& scores_cp, int tolerance_cp);

/*
{
  "責務": { "complexity_of": "根手1つの入力から複雑性ベクトルを作る" },
  "処理": [
    "相手の難しさを分岐・評価の揺れ・別手法・戦術の和にする",
    "未分析の子局面なら自分の難しさを足す",
    "相手の難しさから自分の難しさを引く"
  ],
  "引数": { "sample": "根手の入力", "weights": "線形モデルの重み" },
  "戻り値": { "vector": "成分ごとの複雑性" },
  "副作用": { "なし": true },
  "エラー": { "なし": true }
}
*/
[[nodiscard]] ComplexityVector complexity_of(const RootCandidateSample& sample, const PredictorWeights& weights);

/*
{
  "責務": { "choose_candidate": "安全帯の中で、変種の目的を最大にする根手を選ぶ" },
  "処理": [
    "候補ごとに変種の目的値を作る",
    "安全帯の外は選ばない",
    "目的値が同じなら評価が高い方を選び、それも同じなら添字の小さい方を選ぶ"
  ],
  "引数": {
    "samples": "根手の入力",
    "mask": "安全帯の一覧（samples と同じ長さ）",
    "variant": "変種",
    "best_score_cp": "根の最善評価（手番側の視点）",
    "weights": "線形モデルの重み"
  },
  "戻り値": { "index": "選んだ根手の添字" },
  "副作用": { "なし": true },
  "エラー": { "samples が空・mask の長さ不一致・mask が全て false": "std::invalid_argument" }
}
*/
[[nodiscard]] std::size_t choose_candidate(const std::vector<RootCandidateSample>& samples,
                                           const std::vector<bool>& mask, MazeVariant variant, int best_score_cp,
                                           const PredictorWeights& weights);

/*
{
  "責務": { "classify_failure": "迷宮の1回の記録を失敗分類へ振り分ける" },
  "処理": [
    "勝ちの局面からの負けや引き分けを先に分類する",
    "自分の負けを分類する",
    "評価の下げ過ぎ・偽の複雑さ・収束・計算の損得・キャッシュ・過適合の順に判定する"
  ],
  "引数": { "episode": "1回の記録" },
  "戻り値": { "failure": "該当する分類。該当が無ければ None" },
  "副作用": { "なし": true },
  "エラー": { "なし": true }
}
*/
[[nodiscard]] MazeFailure classify_failure(const MazeEpisode& episode);

/*
{
  "責務": { "compute_exchange_rate": "相手の余計な計算を自分の余計な計算で割った計算交換率を求める" },
  "引数": { "opponent_extra_nodes": "相手の余計なノード数（推定）", "self_extra_nodes": "自分の余計なノード数" },
  "戻り値": { "rate": "自分の余計な計算が0なら空。それ以外は割った値" },
  "副作用": { "なし": true },
  "エラー": { "負の値": "std::invalid_argument" }
}
*/
[[nodiscard]] std::optional<double> compute_exchange_rate(double opponent_extra_nodes, double self_extra_nodes);

/*
{
  "責務": { "conversion_rate": "指定した複雑性の区分で勝った割合（複雑性から勝ちへの変換率）を求める" },
  "引数": { "samples": "記録", "high_complexity": "true なら上位の区分の割合を求める" },
  "戻り値": { "rate": "該当する記録が無ければ空。それ以外は勝った割合" },
  "副作用": { "なし": true },
  "エラー": { "なし": true }
}
*/
[[nodiscard]] std::optional<double> conversion_rate(const std::vector<ConversionSample>& samples, bool high_complexity);

/*
{
  "責務": { "opponent_time_scarcity": "相手の残り時間から、時間の希少さ（OpponentTimeScarcity）を求める。残りが基準より少ないほど大きい" },
  "処理": [
    "基準時間を残り時間で割った値を求める（残り時間は 1ms 以上に切り上げて0除算を防ぐ）",
    "既定の下限と上限の間に収める"
  ],
  "引数": {
    "opponent_remaining_ms": "相手の残り時間（ミリ秒。0以上）",
    "reference_ms": "時間の希少さが1になる基準時間（ミリ秒。正の値）"
  },
  "戻り値": { "scarcity": "下限以上・上限以下の希少さ。残りと基準が等しければ 1.0" },
  "副作用": { "なし": true },
  "エラー": { "残り時間が負・基準時間が0以下": "std::invalid_argument" },
  "補足": ["下限と上限は既定値（#326）。対局の時計が無い対局では呼ばず、希少さを 1.0 とする（時計を使わない比較のため）"]
}
*/
[[nodiscard]] double opponent_time_scarcity(std::int64_t opponent_remaining_ms, std::int64_t reference_ms);

/*
{
  "責務": { "maze_pressure": "非対称な複雑性に相手の時間の希少さを掛け、迷宮の圧力（MazePressure）を求める" },
  "処理": [
    "複雑性と希少さの積を返す"
  ],
  "引数": {
    "asymmetric": "非対称な複雑性（ComplexityVector::asymmetric）",
    "scarcity": "相手の時間の希少さ（opponent_time_scarcity の値。時計を使わない時は 1.0）"
  },
  "戻り値": { "pressure": "迷宮の圧力。希少さが1なら複雑性と同じ値" },
  "副作用": { "なし": true },
  "エラー": { "希少さが0以下または有限でない": "std::invalid_argument" }
}
*/
[[nodiscard]] double maze_pressure(double asymmetric, double scarcity);

} // namespace kadoka::maze
