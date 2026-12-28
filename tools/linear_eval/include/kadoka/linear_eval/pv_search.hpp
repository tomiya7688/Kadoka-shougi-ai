#pragma once

/* {
  "責務": ["教師手と代替手の PV 末端を同じ評価器・同じ深さで求め、比較学習の標本にする。固定探索の Engine と Registry 参加者も提供する"],
  "依存": ["kadoka_shogi_core", "kadoka_shogi_alpha_beta", "kadoka_shogi_best_manifest", "position_features.hpp"],
  "補足": ["Issue #439"]
} */

#include "kadoka/alpha_beta/alpha_beta_search.hpp"
#include "kadoka/best/participant_registry.hpp"
#include "kadoka/engine.hpp"
#include "kadoka/linear_eval/position_features.hpp"

#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace kadoka::linear_eval {

/* {
  "責務": ["LinearSearchEvaluator: 線形評価を共通の αβ 探索の評価関数にする"],
  "フィールド": ["weights_: 重み（対局中は固定。呼び出し側が生存を保証）", "spec_: 特徴の指定"]
} */
class LinearSearchEvaluator final : public alpha_beta::Evaluator {
  public:
    /* {
      "責務": ["コンストラクタ: 重みと特徴の指定を保持する"],
      "引数": ["weights: 重み", "spec: 特徴の指定"],
      "エラー": ["重みの個数が特徴数と違えば invalid_argument"]
    } */
    LinearSearchEvaluator(const LinearEvaluator& weights, const FeatureSpec& spec);

    /* {
      "責務": ["evaluate: 手番側の視点の整数の評価値を返す"],
      "引数": ["position: 局面"],
      "戻り値": ["詰み点に達しない範囲へ丸めた評価値"]
    } */
    [[nodiscard]] int evaluate(const shogi::Position& position) const override;

  private:
    const LinearEvaluator* weights_;
    FeatureSpec spec_;
};

/* {
  "責務": ["ExtractionConfig: 候補手の PV 抽出の条件を保持する"],
  "フィールド": ["depth: 候補手を含む探索の深さ（1以上）", "node_limit: 1候補あたりの局面数の上限",
                 "max_alternatives: 残す代替手の最大数（評価値が高い順。1以上）"],
  "補足": ["既定値は仮の値で、比較の後に見直す（Issue #439）"]
} */
struct ExtractionConfig {
    int depth = 2;
    std::uint64_t node_limit = 200000;
    std::size_t max_alternatives = 8;
};

/* {
  "責務": ["ExclusionReason: 標本を作れなかった理由を表す"],
  "フィールド": ["none: 除外なし", "illegal_teacher: 教師手が不合法", "no_alternative: 代替手が無い",
                 "incomplete: 局面数の上限で探索が未完了", "mate_score: 教師手または全代替手が詰み値",
                 "low_confidence: 教師の信頼度が0"]
} */
enum class ExclusionReason : std::uint8_t {
    none,
    illegal_teacher,
    no_alternative,
    incomplete,
    mate_score,
    low_confidence,
};

/* {
  "責務": ["CandidateLeaf: 1候補手の PV 末端の特徴と値を保持する"],
  "フィールド": ["move: 根の候補手", "features: 末端の特徴（根の手番視点。内積が評価値になる）", "value: 根の手番視点の値"]
} */
struct CandidateLeaf {
    shogi::Move move{};
    SparseFeatures features;
    double value = 0.0;
};

/* {
  "責務": ["TrainingSample: 教師手と代替手の比較1局面分を保持する"],
  "フィールド": ["excluded: 除外理由（none 以外は学習に使わない）", "teacher: 教師手の末端",
                 "alternatives: 代替手の末端（評価値の高い順）", "legal_alternatives: 教師手以外の合法手数",
                 "weight: 教師の信頼度", "depth: 探索の深さ", "game_id: 由来の対局"]
} */
struct TrainingSample {
    ExclusionReason excluded = ExclusionReason::none;
    CandidateLeaf teacher;
    std::vector<CandidateLeaf> alternatives;
    std::size_t legal_alternatives = 0;
    double weight = 1.0;
    int depth = 0;
    std::string game_id;
};

/* {
  "責務": ["extract_sample: 同一の重みと探索条件で教師手と代替手の PV 末端を求める"],
  "処理": ["1: 合法手を作り教師手を確認する 2: 各候補を全幅の窓で αβ 探索する 3: 末端特徴を根の手番視点にする 4: 代替手を値の高い順に絞る"],
  "引数": ["weights: 重み", "spec: 特徴の指定", "history: 対局開始から根までの局面列（千日手判定に使う）",
           "teacher_move: 教師手", "config: 抽出条件"],
  "戻り値": ["標本（作れない場合は excluded に理由）"],
  "エラー": ["history が空、または条件が不正なら invalid_argument"]
} */
[[nodiscard]] TrainingSample extract_sample(const LinearEvaluator& weights, const FeatureSpec& spec,
                                            std::span<const shogi::Position> history, const shogi::Move& teacher_move,
                                            const ExtractionConfig& config);

/* {
  "責務": ["KirikawaEngine: 重みを固定し、共通の反復深化 αβ 探索で着手する桐川南の baseline Engine"],
  "フィールド": ["weights_: 重みの複製", "spec_: 特徴の指定", "max_depth_: 既定の深さ上限"]
} */
class KirikawaEngine final : public shogi::Engine {
  public:
    /* {
      "責務": ["コンストラクタ: 重みを複製して固定する"],
      "引数": ["weights: 重み", "spec: 特徴の指定", "max_depth: 深さ上限（1以上）"],
      "エラー": ["重みの個数か深さが不正なら invalid_argument"]
    } */
    KirikawaEngine(LinearEvaluator weights, const FeatureSpec& spec, int max_depth);

    /* {
      "責務": ["name: Engine の名前を返す"],
      "戻り値": ["kirikawa_minami"]
    } */
    [[nodiscard]] std::string name() const override;

    /* {
      "責務": ["search: 期限前に合法手を確保して最善手を返す"],
      "処理": ["1: 合法手が無ければ投了する 2: 反復深化で探索する 3: 深さ1も完了しなければ先頭の合法手を返す"],
      "引数": ["position: 局面", "limits: 時間・局面数・深さの制限"],
      "戻り値": ["着手と停止理由（info）を含む結果"]
    } */
    [[nodiscard]] shogi::SearchResult search(const shogi::Position& position,
                                             const shogi::SearchLimits& limits) override;

  private:
    LinearEvaluator weights_;
    FeatureSpec spec_;
    int max_depth_;
};

/* {
  "責務": ["make_kirikawa_participant: 桐川南を共通 ParticipantRegistry へ登録する参加者情報を作る"],
  "引数": ["spec: 特徴の指定", "model_version: 重みの版（checkpoint の hash など）", "max_depth: 深さ上限"],
  "戻り値": ["検証済みの参加者情報"],
  "エラー": ["情報が登録条件を満たさなければ invalid_argument"]
} */
[[nodiscard]] best::Participant make_kirikawa_participant(const FeatureSpec& spec, const std::string& model_version,
                                                          int max_depth);

} /* namespace kadoka::linear_eval */
