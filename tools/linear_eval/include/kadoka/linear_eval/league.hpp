#pragma once
/* {
  "責務": ["固定探索の先後交換対局、Champion 昇格と rollback、リーグ登録、速度計測と ablation を提供する（Issue #439）"],
  "依存": ["learning.hpp", "kadoka_shogi_champion_gate", "kadoka_shogi_best_manifest", "kadoka_shogi_rating_store"]
} */

#include "kadoka/best/champion_gate.hpp"
#include "kadoka/best/participant_registry.hpp"
#include "kadoka/league/rating_store.hpp"
#include "kadoka/linear_eval/learning.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace kadoka::linear_eval {

/* {
  "責務": ["MatchOptions: 両者で同じ固定探索の対局条件"],
  "フィールド": ["max_depth: 深さ", "node_limit: 1手のノード上限", "time_limit_ms: 1手の時間上限（空ならノードだけ）", "max_plies: 引き分けにする手数"]
} */
struct MatchOptions {
    int max_depth = 2;
    std::int64_t node_limit = 20000;
    std::optional<std::int64_t> time_limit_ms{};
    std::size_t max_plies = 256;
};

/* {
  "責務": ["play_game: 固定重みの2モデルで1局指す"],
  "処理": ["1: 合法手が無い側は負け 2: 千日手は core の判定に従う 3: 手数上限は引き分け"],
  "引数": ["black: 先手の重み", "white: 後手の重み", "start_sfen: 開始局面", "options: 条件"],
  "戻り値": ["結果"]
} */
league::GameResult play_game(const LinearModel& black, const LinearModel& white, const std::string& start_sfen,
                             const MatchOptions& options);

/* {
  "責務": ["play_paired_match: 開始局面ごとに先後を入れ替えて対局する"],
  "引数": ["candidate: 候補", "champion: 現 Champion", "openings: 開始局面", "options: 条件"],
  "戻り値": ["候補視点の対局結果"]
} */
std::vector<best::MatchOutcome> play_paired_match(const LinearModel& candidate, const LinearModel& champion,
                                                  const std::vector<std::string>& openings,
                                                  const MatchOptions& options);

/* {
  "責務": ["make_participant: モデルと探索条件からリーグ個体を作る"],
  "引数": ["model: 重み", "version: モデル版（ASCII）", "options: 対局条件"],
  "戻り値": ["個体"]
} */
best::Participant make_participant(const LinearModel& model, const std::string& version, const MatchOptions& options);

/* {
  "責務": ["ChampionEntry: Champion の版と重み"],
  "フィールド": ["version: 版", "model: 重みのバイト列"]
} */
struct ChampionEntry {
    std::string version;
    std::vector<std::uint8_t> model;
};

/* {
  "責務": ["ChampionLineage: Champion の昇格履歴と rollback"],
  "フィールド": ["stack_: 昇格順（末尾が現 Champion）"]
} */
class ChampionLineage {
  public:
    /* {
      "責務": ["コンストラクタ: 初代 Champion を置く"],
      "引数": ["version: 版", "model: 重み"],
      "戻り値": ["なし"]
    } */
    ChampionLineage(const std::string& version, const LinearModel& model);

    /* {
      "責務": ["current: 現 Champion を返す"],
      "引数": ["なし"],
      "戻り値": ["現 Champion"]
    } */
    [[nodiscard]] const ChampionEntry& current() const noexcept;

    /* {
      "責務": ["promote: 判定が promote の時だけ候補を Champion にする"],
      "引数": ["decision: 昇格ゲートの判定", "version: 新しい版", "model: 候補の重み"],
      "戻り値": ["昇格したら true"],
      "エラー": ["版の重複は invalid_argument"]
    } */
    bool promote(const best::GateDecision& decision, const std::string& version, const LinearModel& model);

    /* {
      "責務": ["rollback: 1つ前の Champion へ戻す"],
      "引数": ["なし"],
      "戻り値": ["戻せたら true（初代は false）"]
    } */
    bool rollback() noexcept;

  private:
    std::vector<ChampionEntry> stack_;
};

/* {
  "責務": ["PromotionOutcome: 昇格評価の結果"],
  "フィールド": ["evaluation: ゲートの判定と問題", "promoted: 昇格したか"]
} */
struct PromotionOutcome {
    best::GateEvaluation evaluation;
    bool promoted = false;
};

/* {
  "責務": ["evaluate_and_promote: 両者をリーグ登録し、独立開始局面の対局と昇格ゲートで Champion を更新する"],
  "処理": ["1: 個体を Registry に登録する 2: 先後交換対局を行い rating を記録する 3: ゲート判定し promote なら昇格する"],
  "引数": ["lineage: 昇格履歴", "registry: リーグ Registry", "candidate: 候補", "version: 候補の版", "openings: 学習に使っていない開始局面", "options: 対局条件", "thresholds: pilot 後に固定する閾値", "policy: 昇格方針"],
  "戻り値": ["判定と昇格の有無"],
  "副作用": ["registry と lineage を変更する"]
} */
PromotionOutcome evaluate_and_promote(ChampionLineage& lineage, best::ParticipantRegistry& registry,
                                      const LinearModel& candidate, const std::string& version,
                                      const std::vector<std::string>& openings, const MatchOptions& options,
                                      const best::GateThresholds& thresholds, const best::GatePolicy& policy);

/* {
  "責務": ["SpeedReport: 評価速度と大きさ"],
  "フィールド": ["evaluations_per_second: 毎秒の全再計算の評価回数", "parameters: 重みの個数", "model_bytes: 保存時のバイト数"]
} */
struct SpeedReport {
    double evaluations_per_second = 0.0;
    std::size_t parameters = 0;
    std::size_t model_bytes = 0;
};

/* {
  "責務": ["measure_speed: 局面列を繰り返し評価して速度を測る"],
  "引数": ["model: 重み", "positions: 局面（空でない）", "iterations: 繰り返し数（1以上）"],
  "戻り値": ["計測値"],
  "エラー": ["空や0回は invalid_argument"]
} */
SpeedReport measure_speed(const LinearModel& model, const std::vector<shogi::Position>& positions,
                          std::size_t iterations);

/* {
  "責務": ["AblationRow: 特徴群1通りの結果"],
  "フィールド": ["groups: 特徴群", "validation: 再探索した選抜データの指標", "speed: 速度と大きさ"]
} */
struct AblationRow {
    FeatureGroups groups;
    SampleMetrics validation;
    SpeedReport speed;
};

/* {
  "責務": ["run_ablation: 同じ棋譜・探索・学習条件で特徴群だけを変えて比べる"],
  "引数": ["variants: 比べる特徴群", "split: 分割済みの棋譜", "options: runner 条件（checkpoint は保存しない）"],
  "戻り値": ["variants の順の結果"]
} */
std::vector<AblationRow> run_ablation(const std::vector<FeatureGroups>& variants, const DataSplit& split,
                                      RunnerOptions options);

} /* namespace kadoka::linear_eval */
