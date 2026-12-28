#pragma once

// {
//   "責務": "Lv別 Human Policy の学習・着手・held-out 評価・自己評価の分離・表示データ・Pure登録を提供する（Issue #361）"
// }

#include "kadoka/human_policy/games.hpp"
#include "kadoka/position.hpp"
#include "kadoka/preset_catalog/preset_catalog.hpp"

namespace kadoka::human_policy {

/* {
  "責務": { "TrainConfig": "学習の設定" },
  "フィールド": { "epochs": "学習データを回る回数", "learning_rate": "SGD の学習率", "seed": "順序の seed" }
} */
struct TrainConfig {
    std::size_t epochs = 5;     // 仮の値。実データの検証損失で決める (#361)
    double learning_rate = 0.1; // 仮の値 (#361)
    std::uint64_t seed = 0;
};

/* {
  "責務": { "HumanPolicy": "1つの棋力帯の合法手上の線形softmax方策（帯ごとに独立した checkpoint）" },
  "フィールド": {
    "level_": "棋力帯の添字", "dataset_version_": "学習データの版", "weights_": "ハッシュ化した特徴の重み"
  },
  "補足": "target_level を条件入力する共通モデルにはしない（Issue #361）"
} */
class HumanPolicy {
  public:
    /* {
      "責務": { "level": "棋力帯の添字を返す" },
      "戻り値": { "level": "0始まり" }
    } */
    [[nodiscard]] std::size_t level() const noexcept {
        return level_;
    }

    /* {
      "責務": { "dataset_version": "学習データの版を返す" },
      "戻り値": { "version": "版" }
    } */
    [[nodiscard]] const std::string& dataset_version() const noexcept {
        return dataset_version_;
    }

    /* {
      "責務": { "score": "合法手ごとの logit を返す" },
      "引数": { "position": "局面" },
      "戻り値": { "moves": "合法手の順の logit。合法手が無ければ空" }
    } */
    [[nodiscard]] std::vector<move_selector::ScoredMove> score(const shogi::Position& position) const;

    /* {
      "責務": { "probabilities": "合法手ごとの確率を返す" },
      "引数": { "position": "局面" },
      "戻り値": { "probabilities": "score と同じ順の確率" }
    } */
    [[nodiscard]] std::vector<double> probabilities(const shogi::Position& position) const;

    /* {
      "責務": { "serialize": "checkpoint を文字列にする" },
      "戻り値": { "text": "版付きの行形式（非0の重みだけ）" }
    } */
    [[nodiscard]] std::string serialize() const;

    /* {
      "責務": { "deserialize": "checkpoint を復元する" },
      "引数": { "text": "serialize の出力" },
      "戻り値": { "policy": "方策" },
      "エラー": { "std::invalid_argument": "形式が壊れている場合" }
    } */
    static HumanPolicy deserialize(const std::string& text);

  private:
    /* {
      "責務": { "HumanPolicy": "学習と復元だけが空の方策を作れるようにする" }
    } */
    HumanPolicy() = default;
    friend HumanPolicy train_human_policy(const HumanDataset&, const TrainConfig&);
    std::size_t level_ = 0;
    std::string dataset_version_;
    std::vector<double> weights_;
};

/* {
  "責務": { "train_human_policy": "人間が指した手の交差エントロピーで1つの帯の方策を学習する" },
  "処理": [ "training 分割だけを使う", "合法手上の softmax を SGD で更新する" ],
  "引数": { "data": "1つの帯のデータセット", "config": "学習の設定" },
  "戻り値": { "policy": "学習した方策" },
  "エラー": { "std::invalid_argument": "設定が不正、または training のサンプルが無い場合" }
} */
HumanPolicy train_human_policy(const HumanDataset& data, const TrainConfig& config);

/* {
  "責務": { "observe_policy": "データの局面で、方策の分布と人間の手の位置を作る" },
  "引数": { "policy": "方策", "data": "データ", "split": "使う分割", "max_ply": "この手数未満だけを使う" },
  "戻り値": { "observations": "compute_policy_metrics の入力" }
} */
std::vector<PolicyObservation> observe_policy(const HumanPolicy& policy, const HumanDataset& data,
                                              dataset::SplitName split,
                                              std::size_t max_ply = std::numeric_limits<std::size_t>::max());

/* {
  "責務": { "move_distribution_distance": "人間の指し手の分布と方策の期待分布の全変動距離を測る" },
  "処理": "指し手の USI ごとに、人間の頻度と方策の平均確率を集め、差の絶対値の和の半分を返す",
  "引数": {
    "policy": "方策", "data": "データ", "split": "使う分割", "max_ply": "序盤だけを測る場合の手数の上限"
  },
  "戻り値": { "distance": "0〜1。対象の局面が無ければ nullopt" }
} */
std::optional<double> move_distribution_distance(const HumanPolicy& policy, const HumanDataset& data,
                                                 dataset::SplitName split,
                                                 std::size_t max_ply = std::numeric_limits<std::size_t>::max());

/* {
  "責務": { "CrossLevelReport": "帯の方策×帯のデータの指標" },
  "フィールド": {
    "cells": "[データの帯][方策の帯]。データの held-out 局面が無い行は空",
    "policy_distance": "[データの帯][方策の帯] の、対角の方策との手の確率の平均全変動距離（帯間の差）"
  }
} */
struct CrossLevelReport {
    std::array<std::array<std::optional<PolicyMetrics>, kLevelCount>, kLevelCount> cells{};
    std::array<std::array<std::optional<double>, kLevelCount>, kLevelCount> policy_distance{};

    /* {
      "責務": { "own_level_is_best": "その帯のデータを、同じ帯の方策が最もよく予測したかを返す" },
      "引数": { "level": "データの帯（0〜3）" },
      "戻り値": { "best": "交差エントロピーが他の全帯より小さければ true。held-out が無ければ nullopt" },
      "エラー": { "std::out_of_range": "level が範囲外の場合" }
    } */
    [[nodiscard]] std::optional<bool> own_level_is_best(std::size_t level) const;
};

/* {
  "責務": { "evaluate_levels": "4つの方策を同じ held-out 局面へ掛けて比較する" },
  "引数": { "policies": "添字と帯が一致する4方策", "build": "データセット", "split": "評価する分割" },
  "戻り値": { "report": "帯の組ごとの指標と分布距離" },
  "エラー": { "std::invalid_argument": "方策の並びと帯が一致しない場合" }
} */
CrossLevelReport evaluate_levels(std::span<const HumanPolicy> policies, const DatasetBuild& build,
                                 dataset::SplitName split);

/* {
  "責務": { "SelfEvaluationRecord": "自分の対局で指した手の評価記録（教師データではない）" },
  "フィールド": { "level": "帯", "dataset_version": "使った checkpoint の学習データ版", "moves": "USI", "score": "勝1・分0.5・負0" }
} */
struct SelfEvaluationRecord {
    std::size_t level = 0;
    std::string dataset_version;
    std::vector<std::string> moves;
    double score = 0.0;
};

/* {
  "責務": { "SelfEvaluationLog": "自己評価を人間由来の教師と別の場所に蓄える" },
  "補足": "HumanGame や HumanDataset へ変換する手段を持たない（Human Policy の教師を自己対局で置き換えない）"
} */
class SelfEvaluationLog {
  public:
    /* {
      "責務": { "add": "1局の自己評価を追加する" },
      "引数": { "record": "記録" },
      "エラー": { "std::invalid_argument": "帯・版・score が不正な場合" }
    } */
    void add(SelfEvaluationRecord record);

    /* {
      "責務": { "mean_score": "1つの checkpoint の平均成績を返す" },
      "引数": { "level": "帯", "dataset_version": "版" },
      "戻り値": { "score": "記録が無ければ nullopt" }
    } */
    [[nodiscard]] std::optional<double> mean_score(std::size_t level, const std::string& dataset_version) const;

  private:
    std::vector<SelfEvaluationRecord> records_;
};

/* {
  "責務": { "make_view_json": "#323 の League GUI が表示する1局面分のデータを作る" },
  "引数": {
    "policy": "方策", "position": "局面", "selected_usi": "選んだ手", "heldout": "held-out の指標（無ければ null）",
    "top_n": "出す候補手の数"
  },
  "戻り値": { "json": "schema kadoka.human_policy_view v1。playing_rating はリーグ接続まで null" },
  "エラー": { "std::invalid_argument": "selected_usi がこの局面の合法手に無い場合" }
} */
std::string make_view_json(const HumanPolicy& policy, const shogi::Position& position, const std::string& selected_usi,
                           const std::optional<PolicyMetrics>& heldout, std::size_t top_n);

/* {
  "責務": { "register_human_policy_presets": "Lv1〜Lv4 と sampling の Pure Preset を登録する" },
  "引数": { "catalog": "登録先" },
  "副作用": "catalog に5件を追加する",
  "エラー": { "std::invalid_argument": "同じ ID が登録済みの場合" }
} */
void register_human_policy_presets(shogi::preset_catalog::PresetCatalog& catalog);

} // namespace kadoka::human_policy
