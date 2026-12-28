#pragma once

// {
//   責務: [酒酔いアメーバの設定（identity・段階・時間方針・適応リスク）、着手の選択、参照変種と manifest を提供する（#325 段12・段15・完了条件の manifest と checkpoint/config identity）],
//   依存: [kadoka_shogi_population（評価・探索・PVS）, kadoka_shogi_alpha_beta, kadoka_shogi_core]
// }

#include "kadoka/population/learned_evaluator.hpp"
#include "kadoka/population/population.hpp"
#include "kadoka/position.hpp"
#include "kadoka/types.hpp"

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace kadoka::population {

// 段階の境界。#325 仮の値。
inline constexpr int kOpeningMaxPly = 24;
inline constexpr int kEndgameMaxBoardPieces = 12;
// 適応リスクの補正割合。#325 仮の値。
inline constexpr int kAdaptiveCorrectionBehind = 50;
inline constexpr int kAdaptiveCorrectionNeutral = 20;
inline constexpr int kAdaptiveCorrectionAhead = 0;

/* {
  "責務": "SearchKind: 着手の探索方法の種類",
  "補足": "PureCountGreedy は1手読み（比較の基準）、AlphaBeta と Pvs は個体数評価を葉にする探索"
} */
enum class SearchKind : std::uint8_t {
    PureCountGreedy,
    AlphaBeta,
    Pvs,
};

/* {
  "責務": "RiskMode: 個体数と駒価値の補正の使い方",
  "補足": "Fixed は設定の割合をそのまま使う。Adaptive は個体数の先行の度合いで割合を決める"
} */
enum class RiskMode : std::uint8_t {
    Fixed,
    Adaptive,
};

/* {
  "責務": "EvaluatorKind: 葉の評価関数の種類",
  "補足": "Population は個体数の式、Learned は学習済みの予測モデル（テキスト形式の重み）"
} */
enum class EvaluatorKind : std::uint8_t {
    Population,
    Learned,
};

/* {
  "責務": "Phase: 対局の段階（序盤・中盤・終盤）",
  "補足": "段階の境界は kOpeningMaxPly と kEndgameMaxBoardPieces（#325 仮の値）"
} */
enum class Phase : std::uint8_t {
    Opening,
    Middlegame,
    Endgame,
};

/* {
  "責務": "SakeyoiConfig: 公式AIの設定一式を保持する。identity の材料になる",
  "フィールド": {
    "search": "探索方法",
    "evaluator": "葉の評価関数の種類",
    "base_depth": "基準の探索の深さ（段階で ±1 される、1以上）",
    "time_budget_ms": "1手の時間の基準（ミリ秒。空なら時間制限なし）",
    "weights": "個体数評価の重み",
    "risk": "補正の使い方",
    "node_limit": "1手のノード数の上限（再現性のため既定は十分大きい値）",
    "phase_depth": "段階で深さを ±1 するか（参照変種は false）",
    "king_safety_percent": "玉安全点の差に掛ける割合（％、0 で無効。#325 仮の値）"
  }
} */
struct SakeyoiConfig {
    SearchKind search{SearchKind::Pvs};
    EvaluatorKind evaluator{EvaluatorKind::Population};
    int base_depth{3};
    std::optional<std::int64_t> time_budget_ms{};
    PopulationWeights weights{};
    RiskMode risk{RiskMode::Fixed};
    std::int64_t node_limit{1000000};
    bool phase_depth{true};
    int king_safety_percent{0};
};

/* {
  "責務": "config_identity: 設定から、チェックポイントと League 参加者を結ぶ identity 文字列を作る",
  "処理": ["1: 公式AIの識別子を先頭に置く", "2: 探索・評価・重み・リスク・時間・ノード上限を固定順で連結する", "3: 実際には使わない評価器・玉安全の項は none と書く（純粋な個体数の greedy、学習型の探索では玉安全を使わない）", "4: 学習型で評価器を使う時だけ重みの digest を入れる"],
  "引数": {"config": "設定", "model_digest": "学習型のモデルの digest（使わない場合は空）"},
  "戻り値": "同じ設定なら同じ identity",
  "副作用": "なし",
  "エラー": "なし"
} */
[[nodiscard]] std::string config_identity(const SakeyoiConfig& config, std::string_view model_digest);

/* {
  "責務": "phase_of: 局面の段階を決める",
  "処理": ["1: 手数が kOpeningMaxPly 以下なら序盤", "2: 盤上の玉以外の駒が kEndgameMaxBoardPieces 以下なら終盤", "3: それ以外は中盤"],
  "引数": {"position": "局面（変更しない）"},
  "戻り値": "段階",
  "副作用": "なし",
  "エラー": "なし"
} */
[[nodiscard]] Phase phase_of(const shogi::Position& position);

/* {
  "責務": "adaptive_correction_percent: 手番側の個体数の先行の度合いから、駒価値補正の割合を決める（適応リスク）",
  "処理": ["1: 先行が kAheadMarginPieces 以上なら kAdaptiveCorrectionAhead（個体数を守る）", "2: 遅れが kAheadMarginPieces 以上なら kAdaptiveCorrectionBehind（駒価値も見る）", "3: それ以外は kAdaptiveCorrectionNeutral"],
  "引数": {"lead": "手番側の個体数 − 相手の個体数"},
  "戻り値": "補正の割合（％）",
  "副作用": "なし",
  "エラー": "なし"
} */
[[nodiscard]] int adaptive_correction_percent(int lead);

/* {
  "責務": "SakeyoiEngine: 設定と（学習型なら）モデルを持ち、局面から着手を選ぶ公式AI本体",
  "フィールド": {
    "config_": "設定",
    "model_": "学習型の予測モデル（学習型でなければ空）",
    "learned_": "学習型の評価関数（学習型のときだけ生成時に一度作り、手ごとに作り直さない）"
  },
  "補足": "詰みと手詰まりは探索が優先する。評価値は kPopulationScoreLimit 以内"
} */
class SakeyoiEngine {
  public:
    /* {
      "責務": "SakeyoiEngine: 設定を検証して公式AIを作る",
      "処理": ["1: 基準の深さ・ノード上限・時間を検証する", "2: 学習型なのにモデルが無ければ拒否する", "3: 学習型の評価関数を一度だけ作って保持する（手ごとの複製を無くす）"],
      "引数": {"config": "設定", "model": "学習型の予測モデル（学習型のときだけ必要）"},
      "戻り値": "作った公式AI",
      "副作用": "なし",
      "エラー": "設定が不正、または学習型でモデルが無ければ std::invalid_argument"
    } */
    explicit SakeyoiEngine(SakeyoiConfig config, std::optional<ForecastModel> model = std::nullopt);

    /* {
      "責務": "choose_move: 局面の段階・リスクに応じた設定で、手番側の着手を1手選ぶ",
      "処理": ["1: 段階から深さと時間を決める", "2: 適応リスクなら補正の割合を決める", "3: 設定された探索で最善手を求める"],
      "引数": {"position": "局面（変更しない）"},
      "戻り値": "選んだ手（合法手が無ければ空）",
      "副作用": "なし",
      "エラー": "なし"
    } */
    [[nodiscard]] std::optional<shogi::Move> choose_move(const shogi::Position& position) const;

    /* {
      "責務": "identity: この公式AIの identity 文字列を返す",
      "処理": ["1: 設定と学習型のモデルの digest から config_identity を作る"],
      "引数": {},
      "戻り値": "identity",
      "副作用": "なし",
      "エラー": "なし"
    } */
    [[nodiscard]] std::string identity() const;

    /* {
      "責務": "config: 設定を返す",
      "処理": ["1: 保持している設定を返す"],
      "引数": {},
      "戻り値": "設定",
      "副作用": "なし",
      "エラー": "なし"
    } */
    [[nodiscard]] const SakeyoiConfig& config() const noexcept {
        return config_;
    }

  private:
    SakeyoiConfig config_;
    std::optional<ForecastModel> model_;
    // 学習型の評価関数。学習型のときだけ生成時に作り、choose_move で再利用する
    std::optional<LearnedPopulationEvaluator> learned_;
};

/* {
  "責務": "ReferenceVariant: 参照変種（#317 の候補名）の名前と、対応する設定を保持する",
  "フィールド": {"name": "登録名", "config": "対応する設定"}
} */
struct ReferenceVariant {
    std::string name;
    SakeyoiConfig config;
};

/* {
  "責務": "reference_variants: 参照変種（pure_piece_population_maximizer_v1、pure_capture_growth_search_v1）の一覧を返す",
  "処理": ["1: 1手読みの個体数 greedy を pure_piece_population_maximizer_v1 とする", "2: 深さ2の個体数探索を pure_capture_growth_search_v1 とする"],
  "引数": {},
  "戻り値": "参照変種の一覧（登録名の順）",
  "副作用": "なし",
  "エラー": "なし"
} */
[[nodiscard]] std::vector<ReferenceVariant> reference_variants();

/* {
  "責務": "SakeyoiManifest: 公式AIの manifest（識別子・名前・版・identity）を保持する",
  "フィールド": {
    "id": "公式AIの識別子", "name": "表示名", "version": "版",
    "participant_identity": "League 参加者の identity（設定の identity と同じ）",
    "registration": "League への登録状態（未登録・依存 #323 / #205）"
  }
} */
struct SakeyoiManifest {
    std::string id;
    std::string name;
    std::string version;
    std::string participant_identity;
    std::string registration;
};

/* {
  "責務": "make_manifest: エンジンから manifest を作る",
  "処理": ["1: 識別子・名前・版を固定値で入れる", "2: identity を入れる", "3: League 登録は未登録と記録する（依存 #323）"],
  "引数": {"engine": "公式AI"},
  "戻り値": "manifest",
  "副作用": "なし",
  "エラー": "なし"
} */
[[nodiscard]] SakeyoiManifest make_manifest(const SakeyoiEngine& engine);

/* {
  "責務": "manifest_json: manifest を1行の JSON 風テキストにする",
  "処理": ["1: 項目を固定順に並べる", "2: 文字列を JSON の書式で出す"],
  "引数": {"manifest": "manifest"},
  "戻り値": "JSON テキスト",
  "副作用": "なし",
  "エラー": "なし"
} */
[[nodiscard]] std::string manifest_json(const SakeyoiManifest& manifest);

} // namespace kadoka::population
