#pragma once

// {
//   責務: [Shougi man（#361）の純粋部分を提供する: 棋力帯の割り当て、合法手上の方策指標、温度付きの着手選択、棋譜・プレイヤー単位の漏洩検査],
//   依存: [kadoka_shogi_move_selector（MoveSelector / ScoredMove）] [kadoka_dataset_splitter（SplitName）]
// }

#include "kadoka/dataset/dataset_splitter.hpp"
#include "kadoka/human_policy/human_game.hpp"
#include "kadoka/move_selector/move_selector.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <random>
#include <span>
#include <string>
#include <vector>

namespace kadoka::human_policy {

/* {
  "責務": { "kLevelCount": "Shougi man の棋力帯の数（Lv1〜Lv4の4段階、Issue #361）" },
  "補足": [
    "境界の数値は取得後のRating分布を見て決めるため、ここには固定値を置かない（Issue #361 完了条件「Lv1〜Lv4境界決定」は未実施）",
    "Lv番号は 1 始まり。割り当て関数の戻り値は 0 始まりの添字（0がLv1）"
  ]
} */
inline constexpr std::size_t kLevelCount = 4;

/* {
  "責務": { "kProbabilitySumTolerance": "方策の確率の合計が1からずれてよい許容誤差" },
  "補足": [
    "既存の正規化検査（normalized weight）と同じ 1e-9 を使う",
    "確率の合計が許容誤差を超える入力は、指標を計算せず例外で拒否する"
  ]
} */
inline constexpr double kProbabilitySumTolerance = 1e-9;

/* {
  "責務": { "assign_strength_level": "1つのRatingを、同じ情報源の境界値で棋力帯の添字へ割り当てる" },
  "処理": [
    "境界が kLevelCount - 1 個で、有限かつ狭義の昇順であることを検査する",
    "Ratingが有限でなければ割り当てず nullopt を返す",
    "Rating 以下の境界の個数を棋力帯の添字とする（Rating が b0 未満なら 0）"
  ],
  "引数": {
    "rating": "割り当てる Rating（対局時点の本人の値）",
    "boundaries": "同じ情報源の境界値の昇順の列（要素数は kLevelCount - 1）"
  },
  "戻り値": { "level_index": "0 始まりの棋力帯の添字。Rating が有限でなければ nullopt" },
  "エラー": { "std::invalid_argument": "境界の個数・有限性・昇順が不正な場合" },
  "補足": [
    "Rating は情報源ごとに尺度が違うため、異なる情報源の Rating を同じ境界値に通してはならない",
    "境界値の具体的な数値は #361 の取得後に決めるので、この関数は値を前提にしない"
  ]
} */
std::optional<std::size_t> assign_strength_level(double rating, std::span<const double> boundaries);

/* {
  "責務": { "assign_mover_level": "着手者本人の棋力で、その手が属する棋力帯を決める" },
  "処理": [
    "手番が先手なら先手の Rating、後手なら後手の Rating を選ぶ",
    "相手の Rating は使わずに assign_strength_level へ渡す"
  ],
  "引数": {
    "sente_to_move": "この手を指したのが先手ならtrue",
    "sente_rating": "先手の対局時点の Rating",
    "gote_rating": "後手の対局時点の Rating",
    "boundaries": "同じ情報源の境界値の昇順の列"
  },
  "戻り値": { "level_index": "着手者の棋力帯の添字。割り当てられなければ nullopt" },
  "エラー": { "std::invalid_argument": "境界の個数・有限性・昇順が不正な場合" },
  "補足": [
    "一局の中で先手と後手が違う棋力帯に入ることがあり、各手は着手者の棋力帯のデータセットへ入る"
  ]
} */
std::optional<std::size_t> assign_mover_level(bool sente_to_move, double sente_rating, double gote_rating,
                                              std::span<const double> boundaries);

/* {
  "責務": { "LevelDatasetCount": "棋力帯1つ分の、Lv別 dataset の件数を保持する" },
  "フィールド": {
    "games": "この帯に1手以上入った教師棋譜の数",
    "moves": "この帯に割り当てられた手の数（着手者の Rating が有限な手）"
  },
  "補足": [
    "件数は境界の決定（Issue #361「Rating分布の調査と境界決定」）の材料であり、学習データ本体ではない"
  ]
} */
struct LevelDatasetCount {
    std::size_t games = 0;
    std::size_t moves = 0;
};

/* {
  "責務": { "LevelDatasetSummary": "Lv別 dataset の件数と、どの帯にも入らなかった手の数を保持する" },
  "フィールド": {
    "levels": "帯の添字順（0がLv1）の件数",
    "unassigned_moves": "着手者の Rating が欠損・非有限で、どの帯にも入らなかった手の数"
  }
} */
struct LevelDatasetSummary {
    std::array<LevelDatasetCount, kLevelCount> levels{};
    std::size_t unassigned_moves = 0;
};

/* {
  "責務": { "count_level_dataset": "人間同士の教師棋譜を、着手者本人の Rating で Lv別（棋力帯別）に件数だけ数える" },
  "処理": [
    "classify_training_use が policy_teacher の棋譜だけを対象にする（自己対局・エンジン対局・AI 棋譜は数えない）",
    "0始まりの手の添字が偶数の手を先手、奇数の手を後手の着手とする",
    "着手者本人の対局時点の Rating を assign_strength_level で帯へ割り当て（相手の Rating は使わない）、その帯の moves を1増やす",
    "その棋譜が帯に1手以上入ったら、その帯の games を1増やす",
    "着手者の Rating が欠損・非有限の手は unassigned_moves に数え、どの帯にも入れない"
  ],
  "引数": {
    "games": "件数を数える棋譜の列",
    "boundaries": "同じ情報源の境界値の昇順の列（要素数は kLevelCount - 1）"
  },
  "戻り値": { "summary": "帯ごとの件数と、帯に入らなかった手の数" },
  "副作用": [ "なし" ],
  "エラー": { "std::invalid_argument": "境界の個数・有限性・昇順が不正な場合（assign_strength_level と同じ）" },
  "補足": [
    "棋譜の手順は先手から始まる前提（将棋の規則）。手順の並びが異なる由来を混ぜる場合は呼び出し側で揃える",
    "各手の合法性は見ない。合法手との照合は Core 側（find_human_move_index）の責務"
  ]
} */
LevelDatasetSummary count_level_dataset(std::span<const HumanGame> games, std::span<const double> boundaries);

/* {
  "責務": { "PolicyObservation":"1局面の合法手上の方策分布と、人間が実際に指した手の位置を組にする" },
  "フィールド": {
    "probabilities": "合法手ごとの方策の確率（呼び出し側の合法手の順。有限かつ0以上で合計が1）",
    "actual_index": "人間が実際に指した手の probabilities 上の添字"
  },
  "補足": [
    "合法手の列挙と人間の手の添字への対応付けは Core（合法手生成）側の責務で、この型は値だけを持つ"
  ]
} */
struct PolicyObservation {
    std::vector<double> probabilities;
    std::size_t actual_index = 0;
};

/* {
  "責務": { "PolicyMetrics": "帯別の人間着手一致の指標を保持する" },
  "フィールド": {
    "count": "評価した局面数",
    "top1_accuracy": "人間の手が方策の1位だった割合",
    "top3_recall": "人間の手が方策の上位3手に入った割合",
    "top5_recall": "人間の手が方策の上位5手に入った割合",
    "mean_cross_entropy": "人間の手の負の対数確率の平均（自然対数）。確率0の手が1つでもあれば +inf"
  },
  "補足": [
    "top3 と top5 は Issue #361 の評価項目（Top-3 / Top-5 recall）に合わせる"
  ]
} */
struct PolicyMetrics {
    std::size_t count = 0;
    double top1_accuracy = 0.0;
    double top3_recall = 0.0;
    double top5_recall = 0.0;
    double mean_cross_entropy = 0.0;
};

/* {
  "責務": { "compute_policy_metrics": "同じ棋力帯の局面列について、人間の手との一致指標を計算する" },
  "処理": [
    "各局面の確率・添字を検査する（空、添字範囲外、非有限、負、合計の誤差超過）",
    "人間の手の順位を数える。同点の手は人間の手より上位として数える（一致を甘く数えない）",
    "順位から top1 / top3 / top5 の該当を数え、負の対数確率を平均する"
  ],
  "引数": { "observations": "評価する局面の列（同じ棋力帯の held-out 局面を想定）" },
  "戻り値": { "metrics": "件数・一致率・平均交差エントロピー" },
  "副作用": [ "なし" ],
  "エラー": {
    "std::invalid_argument": "局面が空、または局面の確率・添字が不正な場合"
  },
  "補足": [
    "確率を平滑化して0を埋めることはしない。人間の手に確率0が付いた事実をそのまま +inf として見せる"
  ]
} */
PolicyMetrics compute_policy_metrics(std::span<const PolicyObservation> observations);

/* {
  "責務": { "LevelCrossEvaluation": "モデルの棋力帯と held-out 局面の棋力帯の組ごとの一致指標と、同じ帯のモデルが他の帯より厳密に当てたかを保持する" },
  "フィールド": {
    "metrics": "[モデルの帯の添字][局面の帯の添字] の一致指標",
    "diagonal_strictly_best": "[局面の帯の添字] ごとに、同じ帯のモデルの top1_accuracy が他の全帯より厳密に大きければ true"
  },
  "補足": [
    "Issue #361 の「Lv1の手をLv1が最もよく予測できるか」を測るための型。Lv間の棋風・ミス差の確認にも使う",
    "同点は『最もよい』と数えない。一致を甘く判定しないため"
  ]
} */
struct LevelCrossEvaluation {
    std::array<std::array<PolicyMetrics, kLevelCount>, kLevelCount> metrics{};
    std::array<bool, kLevelCount> diagonal_strictly_best{};
};

/* {
  "責務": { "compute_level_cross_evaluation": "同じ held-out 局面列に対し、各帯のモデルの一致指標を帯の組ごとに計算し、同じ帯のモデルが最もよく当てたかを判定する" },
  "処理": [
    "observations[model][data] の各列を compute_policy_metrics で評価する（空の列は例外）",
    "同じ局面の帯（data）の列では、モデルごとの件数が一致することを検査する（条件の違う比較を防ぐ）",
    "各 data について、model == data の top1_accuracy が他の全 model より厳密に大きいかを判定する"
  ],
  "引数": {
    "observations": "[モデルの帯の添字][局面の帯の添字] の局面列。同じ局面の帯の列は、モデルごとに同じ人間の手の並びを想定する"
  },
  "戻り値": { "evaluation": "帯の組ごとの指標と、帯ごとの厳密な最良判定" },
  "副作用": [ "なし" ],
  "エラー": {
    "std::invalid_argument": "局面列が空、局面が不正、または同じ局面の帯でモデル間の件数が一致しない場合"
  },
  "補足": [
    "人間の手の並びを揃えることは呼び出し側の責務。この関数は件数の一致だけを検査する"
  ]
} */
LevelCrossEvaluation compute_level_cross_evaluation(
    const std::array<std::array<std::vector<PolicyObservation>, kLevelCount>, kLevelCount>& observations);

/* {
  "責務": { "TemperatureSelector": "学習出力のlogitを温度で割った確率分布から、seedで決まる抽選で1手を選ぶ" },
  "フィールド": {
    "temperature_": "温度（0より大きく有限）。大きいほど分布が平らになる",
    "rng_": "seedで初期化した決定的な乱数源"
  },
  "処理": [
    "有限のスコア（logit）を持つ候補だけを使う",
    "最大値を引いてから exp(score / temperature) で重みを作る（オーバーフロー防止）",
    "重みの合計に対する累積分布で、乱数の位置に当たる候補を選ぶ"
  ],
  "補足": [
    "一様乱数ではなく、人間棋譜から学習した分布を再現するためのサンプリング（Issue #361「Random Family #352と混同しない」）",
    "温度の具体的な値は研究用のプリセットで決める。この型は既定値を持たない"
  ]
} */
class TemperatureSelector final : public move_selector::MoveSelector {
  public:
    /* {
      "責務": { "TemperatureSelector": "温度とseedを指定して抽選器を作る" },
      "処理": [ "温度が0より大きく有限かを検査する", "seedで乱数源を初期化する" ],
      "引数": { "temperature": "温度（0より大きく有限）", "seed": "乱数のseed" },
      "戻り値": { "selector": "作った抽選器" },
      "エラー": { "std::invalid_argument": "温度が0以下または非有限の場合" }
    } */
    TemperatureSelector(double temperature, std::uint64_t seed);

    /* {
      "責務": { "name": "方式の表示名を返す" },
      "戻り値": { "name": "\"temperature\"" }
    } */
    [[nodiscard]] std::string name() const override;

    /* {
      "責務": { "select": "温度付きの分布から乱数で1手を選ぶ" },
      "処理": [ "有限のスコアを持つ候補を残す", "最大値基準の重みを作る", "累積分布で1手を選ぶ" ],
      "引数": { "candidates": "logit付きの候補手（順序は呼び出し側の決めた順）" },
      "戻り値": { "move": "選んだ手。有効な候補が無ければ nullopt" },
      "副作用": [ "乱数源の状態が進む" ],
      "エラー": { "なし": "無効な候補は除外し、例外は送出しない" }
    } */
    [[nodiscard]] std::optional<shogi::Move> select(std::span<const move_selector::ScoredMove> candidates) override;

  private:
    double temperature_;
    std::mt19937_64 rng_;
};

/* {
  "責務": { "PlayerSplitEntry": "分割先が決まった1プレイヤーの識別子を保持する" },
  "フィールド": {
    "player_key": "プレイヤーのハッシュ値（学習datasetに生のIDを残さないための値）",
    "split": "そのプレイヤーの棋譜が入った分割"
  }
} */
struct PlayerSplitEntry {
    std::string player_key;
    dataset::SplitName split = dataset::SplitName::training;
};

/* {
  "責務": { "validate_player_isolation": "同じプレイヤーの棋譜が複数の分割へ入っていないかを検査する" },
  "処理": [
    "プレイヤーのキーが空でないかを検査する",
    "キーごとに最初に見た分割を記録し、別の分割で再び現れたら拒否する"
  ],
  "引数": { "entries": "棋譜ごとのプレイヤーと分割の列（同じ棋譜の重複は同じ分割なら許す）" },
  "戻り値": {},
  "副作用": [ "なし" ],
  "エラー": {
    "std::invalid_argument": "プレイヤーのキーが空の場合",
    "std::runtime_error": "同じプレイヤーが複数の分割に入っている場合（漏洩）"
  },
  "補足": [
    "棋譜単位の分割（dataset::split_by_game）だけでは、同じ人が別の対局で訓練と検証に入る漏洩を防げないため、この検査を併用する"
  ]
} */
void validate_player_isolation(std::span<const PlayerSplitEntry> entries);

} // namespace kadoka::human_policy
