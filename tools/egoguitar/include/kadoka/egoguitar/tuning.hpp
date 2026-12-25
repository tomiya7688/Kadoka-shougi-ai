#pragma once

#include "kadoka/egoguitar/gumbel_root.hpp"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace kadoka::shogi::egoguitar {

// チェックポイントの文書形式名です。
inline constexpr std::string_view kTuningCheckpointFormat = "kadoka.egoguitar_checkpoint";

// チェックポイントの版です。この版以外は読み込みを拒否します。
inline constexpr int kTuningCheckpointVersion = 1;

/*
{
  "責務": { "TunableNumbers": "リーグ世代で自動調整する 4 つの数値を保持する（#312）" },
  "フィールド": {
    "initial_candidates": "根で Gumbel 選抜に残す候補数の上限。1 以上",
    "rollout_cap": "rollout の打ち切り手数。1 以上",
    "c_visit": "completed Q のスケールの c_visit。0 以上の有限値",
    "c_scale": "completed Q のスケールの c_scale。正の有限値"
  },
  "補足": ["seed・budget・score_scale_cp は自動調整の対象外"]
}
*/
struct TunableNumbers {
    std::size_t initial_candidates{16};
    std::uint32_t rollout_cap{64};
    double c_visit{50.0};
    double c_scale{1.0};
};

/*
{
  "責務": { "TuningCheckpoint": "数値と世代番号の組。保存と読込の単位" },
  "フィールド": {
    "generation": "完了したリーグ世代の数。採用の有無に関わらず 1 世代ごとに 1 増える",
    "numbers": "現在採用されている自動調整の数値"
  }
}
*/
struct TuningCheckpoint {
    std::uint64_t generation{0};
    TunableNumbers numbers{};
};

/*
{
  "責務": { "TuningOptions": "1 世代の対局数と採用の判定の定数を保持する" },
  "フィールド": {
    "games": "1 世代の有効局数 N。既定 200（仮の値、#312）。有効局がこの数に届かない世代は採用しない",
    "z_value": "信頼区間の z 値。既定 1.96（両側 95 % 相当）",
    "adoption_threshold": "採用に必要な得点率の信頼区間の下限。既定 0.5（この値を超えたら採用）"
  }
}
*/
struct TuningOptions {
    std::uint64_t games{200}; // 仮の値 #312
    double z_value{1.96};
    double adoption_threshold{0.5};
};

/*
{
  "責務": { "GameKind": "1 局の結果の種類を表す。違法手と例外は結果に数えない" },
  "値": {
    "win": "候補の勝ち（投了を含む）",
    "draw": "千日手または手数上限による引き分け（得点 0.5）",
    "loss": "候補の負け（投了を含む）",
    "illegal_move": "違法手。結果に数えず、件数だけ記録する",
    "exception": "対局中の例外。結果に数えず、件数だけ記録する"
  }
}
*/
enum class GameKind {
    win,
    draw,
    loss,
    illegal_move,
    exception,
};

/*
{
  "責務": { "LeagueTally": "1 世代の対局結果の集計を保持する" },
  "フィールド": {
    "wins・draws・losses": "有効な結果の件数",
    "illegal_moves・exceptions": "結果に数えなかった件数"
  },
  "補足": ["valid_games は wins + draws + losses を返す"]
}
*/
struct LeagueTally {
    std::uint64_t wins{0};
    std::uint64_t draws{0};
    std::uint64_t losses{0};
    std::uint64_t illegal_moves{0};
    std::uint64_t exceptions{0};

    /*
    {
      "責務": { "valid_games": "有効な結果（勝ち・引き分け・負け）の件数を返す" },
      "戻り値": { "games": "有効局数" }
    }
    */
    [[nodiscard]] std::uint64_t valid_games() const;
};

/*
{
  "責務": { "AdoptionDecision": "候補の数値を採用したかと、その根拠の数値を保持する" },
  "フィールド": {
    "adopted": "採用したかどうか",
    "mean": "候補の得点率（勝ち 1、引き分け 0.5、負け 0 の有効局の平均）",
    "lower_bound": "得点率の信頼区間の下限（平均 − z × 標準誤差）。有効局が 2 未満なら 0",
    "valid_games": "判定に使った有効局数",
    "reason": "採用・不採用の理由（adopted・below_threshold・insufficient_games のいずれか）"
  }
}
*/
struct AdoptionDecision {
    bool adopted{false};
    double mean{0.0};
    double lower_bound{0.0};
    std::uint64_t valid_games{0};
    std::string reason;
};

/*
{
  "責務": { "GamePlayer": "候補と現在の数値の対局を 1 局進める処理の型。対局の配線（ai_league など）は呼び出し側が与える" },
  "引数": {
    "candidate": "候補の数値",
    "current": "現在の数値",
    "game_index": "この世代で何局目か（0 から。先後の入れ替えに使う）"
  },
  "戻り値": { "kind": "1 局の結果" },
  "エラー": { "例外": "対局中の例外は run_tuning_generation が exception として数える" }
}
*/
using GamePlayer =
    std::function<GameKind(const TunableNumbers& candidate, const TunableNumbers& current, std::uint64_t game_index)>;

/*
{
  "責務": { "GenerationReport": "1 世代の結果（次の版、候補、集計、判定）を保持する" },
  "フィールド": {
    "next": "世代の後の版。採用なら数値を候補へ差し替え、世代番号を 1 増やす",
    "candidate": "この世代で試した候補の数値",
    "tally": "対局結果の集計（違法手と例外の件数を含む）",
    "decision": "採用の判定"
  }
}
*/
struct GenerationReport {
    TuningCheckpoint next;
    TunableNumbers candidate;
    LeagueTally tally;
    AdoptionDecision decision;
};

/*
{
  "責務": { "candidate_for_generation": "世代番号から、固定規則で候補の数値を決める（乱数は使わない）" },
  "処理": [
    "世代番号 mod 8 で 1 つの規則を選ぶ。規則は 4 つの数値それぞれに増やす向きと減らす向きがある",
    "initial_candidates は ±2、rollout_cap は ±16、c_visit は ±10、c_scale は ×1.25 か ÷1.25",
    "範囲の下限と上限で切る（initial_candidates は 1 から 64、rollout_cap は 1 から 256、c_visit は 0 から 1000、c_scale は 0.01 から 100）"
  ],
  "引数": {
    "current": "現在の数値",
    "generation": "完了済みの世代数"
  },
  "戻り値": { "candidate": "候補の数値。範囲の切り取りで現在と同じになることがある" },
  "エラー": { "std::invalid_argument": "current の値が範囲外（validate_tunable_numbers と同じ条件）" }
}
*/
[[nodiscard]] TunableNumbers candidate_for_generation(const TunableNumbers& current, std::uint64_t generation);

/*
{
  "責務": { "decide_adoption": "有効局の得点率の信頼区間の下限が閾値を超えたときだけ候補を採用する" },
  "処理": [
    "有効局が options.games に届かない場合は採用しない（insufficient_games）",
    "得点率の平均と標本分散から標準誤差を求め、下限 = 平均 − z × 標準誤差 を作る",
    "下限が adoption_threshold を超えたら採用。点推定だけでは採用しない"
  ],
  "引数": {
    "tally": "対局結果の集計",
    "options": "対局数と判定の定数"
  },
  "戻り値": { "decision": "採用の判定" },
  "エラー": { "std::invalid_argument": "options.games が 2 未満、z_value が正の有限値でない、adoption_threshold が有限でない" }
}
*/
[[nodiscard]] AdoptionDecision decide_adoption(const LeagueTally& tally, const TuningOptions& options);

/*
{
  "責務": { "run_tuning_generation": "1 世代のリーグ対局を行い、候補の採用を判定して次の版を作る" },
  "処理": [
    "候補を candidate_for_generation で決める",
    "有効局が options.games に届くか、試行数が 2 × games に達するまで play を呼ぶ",
    "play が例外を投げたら exception、違法手は illegal_move として数え、有効局には数えない",
    "decide_adoption で判定し、採用なら候補の数値を、不採用なら現在の数値を次の版に入れる",
    "採用の有無に関わらず世代番号を 1 増やす"
  ],
  "引数": {
    "current": "現在の版",
    "options": "対局数と判定の定数",
    "play": "1 局を進める処理"
  },
  "戻り値": { "report": "次の版、候補、集計、判定" },
  "副作用": { "なし": "current は変更しない。対局の副作用は play が持つ" },
  "エラー": { "std::invalid_argument": "options が不正、または current の数値が範囲外" }
}
*/
[[nodiscard]] GenerationReport run_tuning_generation(const TuningCheckpoint& current, const TuningOptions& options,
                                                     const GamePlayer& play);

/*
{
  "責務": { "serialize_tuning_checkpoint": "チェックポイントをテキスト形式（版番号付き）に変換する" },
  "処理": [
    "1 行目は「文書形式名 版番号」。以降は「項目名 値」を generation、initial_candidates、rollout_cap、c_visit、c_scale の順に書く",
    "実数は 17 桁で書き、読み直すと同じ値になる（ロケールに依らない）"
  ],
  "引数": { "checkpoint": "保存する版" },
  "戻り値": { "text": "テキスト形式の内容" },
  "エラー": { "std::invalid_argument": "数値が範囲外" }
}
*/
[[nodiscard]] std::string serialize_tuning_checkpoint(const TuningCheckpoint& checkpoint);

/*
{
  "責務": { "deserialize_tuning_checkpoint": "テキスト形式のチェックポイントを読む。読めない版は読み込まない" },
  "処理": [
    "1 行目が文書形式名と版番号 1 でなければ拒否する（未知の版）",
    "項目が欠ける・順序が違う・余分な行がある・数値として読めない・範囲外の場合は拒否する"
  ],
  "引数": { "text": "テキスト形式の内容" },
  "戻り値": { "checkpoint": "読み込んだ版" },
  "エラー": { "std::invalid_argument": "上の拒否の条件のいずれかに当たる場合（理由を含む）" }
}
*/
[[nodiscard]] TuningCheckpoint deserialize_tuning_checkpoint(std::string_view text);

/*
{
  "責務": { "apply_tuning": "基の探索規則へ自動調整の数値を反映した規則を作る" },
  "処理": ["基の規則をコピーし、4 つの数値だけを差し替える。seed・budget・score_scale_cp は変えない"],
  "引数": {
    "base": "基の探索規則",
    "numbers": "反映する数値"
  },
  "戻り値": { "config": "反映後の探索規則" },
  "エラー": { "std::invalid_argument": "数値が範囲外" }
}
*/
[[nodiscard]] EgoGuitarConfig apply_tuning(const EgoGuitarConfig& base, const TunableNumbers& numbers);

/*
{
  "責務": { "visit_teacher": "根の探索が各手に割り当てた訪問回数を、合計 1 の分布（教師）に正規化する" },
  "処理": [
    "各手の visits を合計で割る。手の順は outcome.arms と同じ",
    "合計が 0（予算 0、終局、合法手なし）なら空を返す。空の教師の局面は学習に使わない"
  ],
  "引数": { "outcome": "根探索の結果" },
  "戻り値": { "teacher": "手ごとの教師の確率。空なら学習に使わない" },
  "副作用": { "なし": "outcome は変更しない" }
}
*/
[[nodiscard]] std::vector<double> visit_teacher(const GumbelOutcome& outcome);

/*
{
  "責務": { "PriorSample": "1 局面の学習データ。手ごとの素性と、探索の訪問分布の教師を保持する" },
  "フィールド": {
    "features": "手ごとの素性ベクトル（合法手の順。各行の長さは学習の次元と同じ）",
    "teacher": "手ごとの教師の確率（合計 1）。空なら学習に使わない"
  }
}
*/
struct PriorSample {
    std::vector<std::vector<double>> features;
    std::vector<double> teacher;
};

/*
{
  "責務": { "PriorTrainOptions": "学習の決定的な設定を保持する" },
  "フィールド": {
    "seed": "初期重みを作る種。同じ入力と seed なら同じ重みになる",
    "epochs": "全サンプルを回す回数。0 なら学習しない",
    "learning_rate": "勾配降下の学習率。正の有限値"
  }
}
*/
struct PriorTrainOptions {
    std::uint64_t seed{1};
    unsigned epochs{20};
    double learning_rate{0.1};
};

/*
{
  "責務": { "PriorTrainResult": "学習の結果（重みと、学習の前後の損失の平均）を保持する" },
  "フィールド": {
    "weights": "学習後の重み（素性の次元と同じ長さ）",
    "loss_before": "学習前の損失の平均（有効なサンプルについて）",
    "loss_after": "学習後の損失の平均"
  }
}
*/
struct PriorTrainResult {
    std::vector<double> weights;
    double loss_before{0.0};
    double loss_after{0.0};
};

/*
{
  "責務": { "visit_cross_entropy": "手ごとの logit から softmax を作り、教師との交差エントロピーを返す" },
  "処理": ["log-softmax を最大値で安定に計算し、−Σ teacher × log p を返す"],
  "引数": {
    "logits": "手ごとの logit",
    "teacher": "手ごとの教師の確率（合計 1）"
  },
  "戻り値": { "loss": "交差エントロピー（0 以上）" },
  "副作用": { "なし": "引数は変更しない" },
  "エラー": { "std::invalid_argument": "長さが違う、教師が負・非有限・合計 1 でない、logit が非有限" }
}
*/
[[nodiscard]] double visit_cross_entropy(std::span<const double> logits, std::span<const double> teacher);

/*
{
  "責務": { "train_prior_by_visits": "探索の訪問分布を教師として、線形 softmax の事前分布を決定的に学習する" },
  "処理": [
    "重みを seed から小さな値で初期化する",
    "各エポックで全サンプルの勾配（softmax − 教師）を足し、サンプル数で割って重みを減らす（全体の勾配降下）",
    "教師が空のサンプルは学習にも損失の平均にも使わない",
    "サンプルの順は渡された順のまま。乱数は初期化だけに使う"
  ],
  "引数": {
    "samples": "学習データ",
    "dimension": "素性の次元",
    "options": "学習の設定"
  },
  "戻り値": { "result": "学習後の重みと損失" },
  "副作用": { "なし": "samples は変更しない" },
  "エラー": { "std::invalid_argument": "次元が 0、素性や教師の長さが不一致、値が非有限、学習率が正でない" }
}
*/
[[nodiscard]] PriorTrainResult train_prior_by_visits(std::span<const PriorSample> samples, std::size_t dimension,
                                                     const PriorTrainOptions& options);

} // namespace kadoka::shogi::egoguitar
