#pragma once

/* {
  "責務": ["特急レモン号: 勝率を第一、勝利までの残り手数を第二に最小化するCore専用の公式AIのEngineと、評価・選択・検証の部品を提供する（Issue #343）"],
  "依存": ["kadoka_shogi_core（合法手・終局・千日手）", "kadoka_shogi_alpha_beta（駒得の評価と詰み点）", "kadoka_shogi_best_manifest（Registryの個体）"]
} */

#include "kadoka/best/participant_registry.hpp"
#include "kadoka/engine.hpp"
#include "kadoka/position.hpp"
#include "kadoka/types.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace kadoka::express_lemon {

// 特急レモン号の版番号。設定の hash と個体 ID に入れる（Issue #343 の v1）
inline constexpr const char* kExpressLemonVersion = "v1";

/*
{
  "責務": { "ExpressMode": "特急レモン号の選択方式を表す。既定と安全版、速度報酬なし版、参照用の4方式" },
  "値": {
    "Express": "既定。勝率の許容帯の中で残り手数を最小化する（辞書式）",
    "SafeExpress": "勝率の下限を safe_win_floor に上げた版",
    "NoSpeedControl": "速度報酬なし。勝率だけで選ぶ",
    "PureWinDistanceValue": "参照。勝率から残り手数の線形和を引く（辞書式にしない比較用）",
    "PureLexicographicSpeed": "参照。勝率の許容帯の中で残り手数だけを見る",
    "PureForcingness": "参照。勝率と強制度で選ぶ",
    "PureSurvivalHorizon": "参照。勝率と相手の粘りの少なさで選ぶ"
  }
}
*/
enum class ExpressMode : std::uint8_t {
    Express,
    SafeExpress,
    NoSpeedControl,
    PureWinDistanceValue,
    PureLexicographicSpeed,
    PureForcingness,
    PureSurvivalHorizon,
};

/*
{
  "責務": { "ExpressOptions": "特急レモン号の設定を保持する。既定値は暫定で、変えたら設定の hash も変える（#343）" },
  "フィールド": {
    "mode": "選択方式",
    "seed": "同点の並べ替えに使う seed",
    "epsilon_win": "勝率の許容差。0 なら最大勝率の手だけを候補にする（暫定 #343）",
    "win_confidence_floor": "速度報酬を与える勝率の下限（暫定 #343）",
    "safe_win_floor": "SafeExpress の勝率の下限（暫定 #343）",
    "win_score_scale_cp": "評価値から勝率へ換算する sigmoid の尺度（暫定 #343）",
    "long_tail_plies": "詰みが読めていない勝ちの残り手数の上限の目安（暫定 #343）",
    "pure_speed_weight": "PureWinDistanceValue で1手あたりに引く重み（暫定 #343）",
    "minimax_depth": "各根手を評価する固定深さ（暫定 #343）",
    "default_node_limit": "search の node_limit が無い時の minimax のノード上限（暫定 #343）",
    "mate_attacker_moves": "詰み探索で数える攻め手の上限（暫定 #343）",
    "mate_node_limit": "根手ごとの詰み探索のノード上限（暫定 #343）"
  },
  "補足": ["既定値は対局試験の結果で変わり得る。変えた時は config hash も変える"]
}
*/
struct ExpressOptions {
    ExpressMode mode = ExpressMode::Express;
    std::uint64_t seed = 0;
    double epsilon_win = 0.0;                  // 暫定 #343
    double win_confidence_floor = 0.6;         // 暫定 #343
    double safe_win_floor = 0.9;               // 暫定 #343
    double win_score_scale_cp = 600.0;         // 暫定 #343
    double long_tail_plies = 60.0;             // 暫定 #343
    double pure_speed_weight = 0.005;          // 暫定 #343
    int minimax_depth = 2;                     // 暫定 #343
    std::uint64_t default_node_limit = 100000; // 暫定 #343
    int mate_attacker_moves = 3;               // 暫定 #343
    std::uint64_t mate_node_limit = 2000;      // 暫定 #343
};

/*
{
  "責務": { "registry_id": "選択方式に対応する Registry ID を返す" },
  "引数": { "mode": "選択方式" },
  "戻り値": { "id": "Registry ID（例 express_lemon_v1）" },
  "副作用": "なし",
  "エラー": "なし"
}
*/
[[nodiscard]] std::string_view registry_id(ExpressMode mode);

/*
{
  "責務": { "OutcomeHead": "候補手の結果の確率（勝ち・引き分け・負け）を保持する" },
  "フィールド": {
    "p_win": "勝つ確率（詰みが読めた時は1、負けが読めた時は0）",
    "p_draw": "引き分けの確率（千日手の判定に使う）",
    "p_loss": "負ける確率"
  }
}
*/
struct OutcomeHead {
    double p_win = 0.0;
    double p_draw = 0.0;
    double p_loss = 0.0;
};

/*
{
  "責務": { "WinDistanceHead": "勝ちに限った残り手数の分布を保持する" },
  "フィールド": {
    "p_within_10": "残り手数が10手以内である確率（条件は勝ち）",
    "p_within_20": "20手以内である確率",
    "p_within_40": "40手以内である確率",
    "p_long_tail": "40手を超える確率",
    "expected_plies": "勝ちに限った残り手数の期待値"
  }
}
*/
struct WinDistanceHead {
    double p_within_10 = 0.0;
    double p_within_20 = 0.0;
    double p_within_40 = 0.0;
    double p_long_tail = 0.0;
    double expected_plies = 0.0;
};

/*
{
  "責務": { "TerminalKind": "終局の種類を盤上の事実とゲーム上の事実に分けて表す" },
  "値": {
    "Ongoing": "終局ではない",
    "BoardCheckmate": "盤上の詰み（Coreの終局判定）",
    "BoardNoLegalMoves": "合法手が無い（Coreの終局判定）",
    "RepetitionDraw": "千日手による引き分け（Coreの千日手判定）",
    "PerpetualCheckLoss": "連続王手の千日手による負け（Coreの千日手判定）",
    "Resignation": "投了。棋譜の終了であり、詰み手数とは別に扱う"
  }
}
*/
enum class TerminalKind : std::uint8_t {
    Ongoing,
    BoardCheckmate,
    BoardNoLegalMoves,
    RepetitionDraw,
    PerpetualCheckLoss,
    Resignation,
};

/*
{
  "責務": { "CandidateTrace": "根手1つの評価結果と、選択と説明に使う中間値を保持する（固有trace）" },
  "フィールド": {
    "move": "根手",
    "evaluated": "予算内で評価が終わったか",
    "outcome": "勝率の頭",
    "win_distance": "勝ちに限った残り手数の頭",
    "proven_win": "詰みや終局で勝ちが確定したか",
    "mate_plies": "確定した勝ちまでの手数（確定していなければ0）",
    "terminal": "終局の種類",
    "forcingness": "相手の選択肢を狭める度合い（0から1）",
    "survival_horizon": "相手が粘れる量の近似（合法応手数の対数）",
    "opponent_replies": "根手の後の相手の合法手数",
    "route_variance": "探索値と静的評価の差（ポーン単位）。経路の不安定さの近似",
    "material_cp": "探索値（手番側の視点の評価値）",
    "compute_nodes": "根手の評価に使った探索ノード数（minimax と詰み探索の合計）。Victory Route の計算量の近似"
  }
}
*/
struct CandidateTrace {
    shogi::Move move{};
    bool evaluated = false;
    OutcomeHead outcome{};
    WinDistanceHead win_distance{};
    bool proven_win = false;
    std::uint32_t mate_plies = 0;
    TerminalKind terminal = TerminalKind::Ongoing;
    double forcingness = 0.0;
    double survival_horizon = 0.0;
    std::uint32_t opponent_replies = 0;
    double route_variance = 0.0;
    int material_cp = 0;
    std::uint64_t compute_nodes = 0;
};

/* {
  "責務": ["classify_terminal: 局面の終局の種類を、盤上の終局と投了を分けて返す"],
  "引数": ["position: 判定する局面", "resigned: 棋譜が投了で終わったか"],
  "戻り値": ["kind: 終局の種類。投了ならResignation、盤上の終局はCoreの判定に従う"],
  "副作用": ["なし"],
  "エラー": ["なし"]
} */
[[nodiscard]] TerminalKind classify_terminal(const shogi::Position& position, bool resigned);

/* {
  "責務": ["find_forced_mate: 手番側が攻め手として、指定した攻め手数以内に詰ませられるかを予算付きで調べる"],
  "処理": ["1: 攻め手数が1未満なら無し", "2: 各合法手を試し、即詰みなら1手とする", "3: 攻め手数が残っていれば全応手の詰みを調べ、最大値を取る", "4: 最短の詰み手数を返す"],
  "引数": ["position: 手番側が攻め手の局面", "attacker_moves: 攻め手の上限", "budget: 残りのノード数（探索の度に減る）"],
  "戻り値": ["plies: 詰みまでの手数（局面からの手数）。確定しなければ無し"],
  "副作用": ["budget を減らす"],
  "エラー": ["なし。予算が尽きた時は無しを返す"]
} */
[[nodiscard]] std::optional<int> find_forced_mate(const shogi::Position& position, int attacker_moves,
                                                  std::uint64_t& budget);

/* {
  "責務": ["select_candidate: 根手の評価から、選択方式に従って1手を選ぶ（辞書式の勝率・残り手数の選択）"],
  "処理": ["1: 評価済みの候補だけを見る", "2: 方式ごとの許容帯を決める（Expressは勝率の下限より下に速度報酬を与えない）", "3: 方式ごとの順序で最小の候補を取る", "4: 同点は seed から作る順序で決める"],
  "引数": ["candidates: 根手の評価", "options: 選択方式と閾値"],
  "戻り値": ["index: 選んだ候補の番号。評価済みが無ければ無し"],
  "副作用": ["なし"],
  "エラー": ["なし"]
} */
[[nodiscard]] std::optional<std::size_t> select_candidate(const std::vector<CandidateTrace>& candidates,
                                                          const ExpressOptions& options);

/*
{
  "責務": { "ExpressLemonEngine": "特急レモン号の根手探索をCoreのEngineとして動かす。合法手・終局・千日手はCoreに従う" },
  "処理": [
    "合法手を生成し、無ければ終局を示す（最善手は空）",
    "各根手について、盤上の終局・千日手・詰み探索・固定深さminimaxで結果の頭を作る",
    "評価済みの候補から select_candidate で1手を選ぶ",
    "評価が1つも終わらなければ合法手の先頭を返す（合法fallback）"
  ],
  "フィールド": { "options_": "設定（構築時に固定）" },
  "補足": [
    "評価器は alpha_beta::MaterialEvaluator に固定する",
    "履歴つき search は千日手を判定する。履歴無しの search は千日手を判定しない",
    "投了は探索が返さない（EngineAction::Move のみ）"
  ]
}
*/
class ExpressLemonEngine final : public shogi::Engine {
  public:
    using shogi::Engine::search;

    /* {
      "責務": ["ExpressLemonEngine: 設定を保持して探索器を作る"],
      "引数": ["options: 特急レモン号の設定"],
      "戻り値": ["engine: 作った探索器"],
      "副作用": ["なし"],
      "エラー": ["minimax_depth が1未満、default_node_limit・mate_node_limit が0、mate_attacker_moves が1未満、win_score_scale_cp が正でない、勝率の閾値が0から1の外ならinvalid_argument"]
    } */
    explicit ExpressLemonEngine(ExpressOptions options = {});

    /* {
      "責務": ["name: Engineの表示名（Registry ID）を返す"],
      "戻り値": ["name: 選択方式に対応する Registry ID"],
      "副作用": ["なし"],
      "エラー": ["なし"]
    } */
    [[nodiscard]] std::string name() const override;

    /* {
      "責務": ["search: 履歴無しで根手を選ぶ（千日手は判定しない）"],
      "引数": ["position: 探索する局面（変更しない）", "limits: 探索の制限（node_limit・time_limit・depth_limit）"],
      "戻り値": ["result: 選んだ合法手・評価値・ノード数・深さ・停止理由と固有traceを含む説明"],
      "副作用": ["なし"],
      "エラー": ["なし"]
    } */
    [[nodiscard]] shogi::SearchResult search(const shogi::Position& position,
                                             const shogi::SearchLimits& limits) override;

    /* {
      "責務": ["history_aware: 履歴を使うかを返す"],
      "戻り値": ["aware: 千日手判定のため常に true"],
      "副作用": ["なし"],
      "エラー": ["なし"]
    } */
    [[nodiscard]] bool history_aware() const override;

    /* {
      "責務": ["search: 履歴つきで根手を選ぶ。千日手を Core で判定する"],
      "処理": ["1: 履歴が空、または末尾が局面と一致しなければ拒否する", "2: 履歴を使って根手の千日手を判定する", "3: 探索本体に渡す"],
      "引数": ["request: 局面・制限・履歴"],
      "戻り値": ["result: 探索結果"],
      "副作用": ["なし"],
      "エラー": ["std::invalid_argument: 履歴が空、または末尾が局面と一致しない"]
    } */
    [[nodiscard]] shogi::SearchResult search(const shogi::SearchRequest& request) override;

  private:
    ExpressOptions options_;
};

/*
{
  "責務": { "CounterfactualCandidate": "同じ局面で別の手を選んだ時の結果（手数と勝率）を保持する" },
  "フィールド": { "plies": "勝ちまでの残り手数", "p_win": "勝率" }
}
*/
struct CounterfactualCandidate {
    std::uint32_t plies = 0;
    double p_win = 0.0;
};

/*
{
  "責務": { "SpeedLabel": "実戦の手の勝ち方の速さの教師ラベル" },
  "値": {
    "NotWinning": "実戦の手の勝率が勝率の下限より低い",
    "FastestSafe": "実戦の手が、勝率の下限を満たす手の中で最短",
    "SlowWin": "勝率の下限を満たすが、より短い勝ち手があった"
  }
}
*/
enum class SpeedLabel : std::uint8_t {
    NotWinning,
    FastestSafe,
    SlowWin,
};

/*
{
  "責務": { "CounterfactualRelabel": "反事実の再解析で得た速さのラベルと、最短の安全な勝ちとの差を保持する" },
  "フィールド": {
    "label": "速さのラベル",
    "gap_plies": "実戦の手の残り手数から最短の安全な勝ちの残り手数を引いた差（安全な勝ちが無ければ0）",
    "trap_shorter_exists": "勝率の下限未満で、最短の安全な勝ちより短い別手（罠）があるか"
  }
}
*/
struct CounterfactualRelabel {
    SpeedLabel label = SpeedLabel::NotWinning;
    int gap_plies = 0;
    bool trap_shorter_exists = false;
};

/* {
  "責務": ["relabel_counterfactual: 実戦の手と別手の結果から速さのラベルを作る（勝敗だけでは学べない勝ち方の速さを教師化する）"],
  "処理": ["1: 勝率の下限未満の実戦の手は NotWinning", "2: 下限以上の手の最短を求める", "3: 全候補の最短が下限未満なら罠として記録する", "4: 実戦の手と最短の差を計算する"],
  "引数": ["played: 実戦の手の結果", "alternatives: 別手の結果（実戦の手を含んでよい）", "floor: 勝率の下限"],
  "戻り値": ["relabel: ラベルと差"],
  "副作用": ["なし"],
  "エラー": ["なし"]
} */
[[nodiscard]] CounterfactualRelabel relabel_counterfactual(const CounterfactualCandidate& played,
                                                           const std::vector<CounterfactualCandidate>& alternatives,
                                                           double floor);

/*
{
  "責務": { "GateSample": "昇格判定に使う対局の集計を保持する" },
  "フィールド": {
    "wins": "勝ち数", "draws": "引き分け数", "losses": "負け数",
    "catastrophic_losses": "大敗（速さを追って負けた）の数",
    "win_plies": "勝った対局の手数"
  }
}
*/
struct GateSample {
    std::uint32_t wins = 0;
    std::uint32_t draws = 0;
    std::uint32_t losses = 0;
    std::uint32_t catastrophic_losses = 0;
    std::vector<std::uint32_t> win_plies{};
};

/*
{
  "責務": { "GateThresholds": "昇格判定の閾値を保持する（暫定値。実測後に定義する。#343）" },
  "フィールド": {
    "score_tolerance": "勝率（勝ち+引き分けの半分）の許容低下（暫定 #343）",
    "max_catastrophic_loss_rate": "大敗率の上限（暫定 #343）",
    "min_games": "判定に必要な最少の対局数（暫定 #343）"
  }
}
*/
struct GateThresholds {
    double score_tolerance = 0.02;            // 暫定 #343
    double max_catastrophic_loss_rate = 0.05; // 暫定 #343
    std::uint32_t min_games = 100;            // 暫定 #343
};

/*
{
  "責務": { "GateVerdict": "昇格判定の結果と、判定に使った数値を保持する" },
  "フィールド": {
    "pass": "昇格してよいか",
    "reason": "判定の理由（失敗した条件の説明）",
    "candidate_score": "候補の勝率（勝ち+引き分けの半分を対局数で割った値）",
    "baseline_score": "基準の勝率",
    "candidate_median_plies": "候補の勝ち手数の中央値",
    "baseline_median_plies": "基準の勝ち手数の中央値",
    "candidate_p90_plies": "候補の勝ち手数の90パーセンタイル",
    "baseline_p90_plies": "基準の勝ち手数の90パーセンタイル"
  }
}
*/
struct GateVerdict {
    bool pass = false;
    std::string reason{};
    double candidate_score = 0.0;
    double baseline_score = 0.0;
    double candidate_median_plies = 0.0;
    double baseline_median_plies = 0.0;
    double candidate_p90_plies = 0.0;
    double baseline_p90_plies = 0.0;
};

/* {
  "責務": ["evaluate_promotion_gate: 候補と基準の対局集計から、勝率を守ったまま勝ち手数が短くなったかを判定する"],
  "処理": ["1: 対局数が足りなければ不合格", "2: 勝率の低下が許容内か調べる", "3: 大敗率が上限以内か調べる", "4: 勝ち手数の中央値と90パーセンタイルが基準より短いか調べる"],
  "引数": ["candidate: 候補の集計", "baseline: 基準の集計", "thresholds: 閾値"],
  "戻り値": ["verdict: 判定結果と数値"],
  "副作用": ["なし"],
  "エラー": ["なし"]
} */
[[nodiscard]] GateVerdict evaluate_promotion_gate(const GateSample& candidate, const GateSample& baseline,
                                                  const GateThresholds& thresholds);

/* {
  "責務": ["make_express_lemon_participant: Registryに登録する特急レモン号の競技個体を作る"],
  "引数": ["options: 個体の設定（mode で Registry ID が決まる）"],
  "戻り値": ["participant: family・設定hash・IDを設定した個体"],
  "副作用": ["なし"],
  "エラー": ["なし"]
} */
[[nodiscard]] kadoka::best::Participant make_express_lemon_participant(const ExpressOptions& options = {});

} // namespace kadoka::express_lemon
