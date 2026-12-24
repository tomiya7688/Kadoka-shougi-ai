#pragma once

/* {
  "責務": "ブザービーターの終局性評価（終了理由の分類・Endability・終局圧力・プリセットと Outcome Floor・手数統計）を提供する。勝敗の評価とは独立に終局への接近を数値にする",
  "依存": ["kadoka_shogi_core（TerminalPositionStatus・RepetitionStatus）"]
} */

#include "kadoka/repetition.hpp"
#include "kadoka/terminal.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

namespace kadoka::specialty {

/* {
  "責務": "TerminalReason: 局面と探索から分かる終了理由の分類を表す。ルール上の終了と探索の打切りを区別する",
  "値": {
    "Ongoing": "終了していない",
    "Checkmate": "詰みによる終了（ルール上の終了）",
    "NoLegalMoves": "合法手が無いことによる終了（ルール上の終了）",
    "Repetition": "千日手または連続王手の反則によるルール上の終了",
    "SearchCutoff": "探索の打切りによる終了。ルール上の終了ではない"
  },
  "副作用": "なし",
  "エラー": "なし"
} */
enum class TerminalReason : std::uint8_t {
    Ongoing,
    Checkmate,
    NoLegalMoves,
    Repetition,
    SearchCutoff,
};

/* {
  "責務": "is_rule_terminal: 終了理由がルール上の終了かを判定する",
  "処理": [
    "1: Checkmate・NoLegalMoves・Repetition の時だけ true を返す",
    "2: Ongoing と SearchCutoff は false を返す"
  ],
  "引数": ["reason: 判定する終了理由"],
  "戻り値": "ルール上の終了なら true",
  "副作用": "なし",
  "エラー": "なし"
} */
[[nodiscard]] bool is_rule_terminal(TerminalReason reason) noexcept;

/* {
  "責務": "classify_terminal_reason: canonical core の終局事実を TerminalReason に写す",
  "処理": [
    "1: 局面の終局状態が Checkmate なら Checkmate を返す",
    "2: 局面の終局状態が NoLegalMoves なら NoLegalMoves を返す",
    "3: 千日手・連続王手の判定が None 以外なら Repetition を返す",
    "4: それ以外は Ongoing を返す"
  ],
  "引数": ["status: 局面単独の終局判定の結果", "repetition: 履歴による千日手判定の結果"],
  "戻り値": "終了理由",
  "副作用": "なし",
  "エラー": "なし（不明な値は含まれない前提。列挙の既定の分岐は Ongoing）"
} */
[[nodiscard]] TerminalReason classify_terminal_reason(shogi::TerminalPositionStatus status,
                                                      shogi::RepetitionStatus repetition) noexcept;

/* {
  "責務": "TerminationPreset: 勝敗と終局性の重みの組み合わせを表す。PureEndGame は勝敗の重みが0の参照用",
  "値": {
    "Sane": "勝敗を第一にし、Outcome Floor 内の候補から終局性が最大のものを選ぶ",
    "Balanced": "勝敗と終局性を加重和で合わせる",
    "EndIt": "終局性の重みが大きく、負けの方向でも短い終局を選び得る",
    "PureEndGame": "勝敗の重みを0にする参照用（終わることだけを見る）"
  },
  "副作用": "なし",
  "エラー": "なし"
} */
enum class TerminationPreset : std::uint8_t {
    Sane,
    Balanced,
    EndIt,
    PureEndGame,
};

/* {
  "責務": "PresetWeights: プリセットの勝敗重み・終局性重み・Outcome Floor の有無を表す",
  "フィールド": {
    "outcome_weight": "勝敗（基準評価）の重み。[0,1]",
    "termination_weight": "終局性の重み。[0,1]",
    "outcome_floor": "true なら基準評価が最善から epsilon 以内の候補だけを対象にする"
  },
  "副作用": "なし",
  "エラー": "なし"
} */
struct PresetWeights {
    double outcome_weight{0.0};
    double termination_weight{0.0};
    bool outcome_floor{false};
};

/* {
  "責務": "preset_weights: プリセットの重みを返す",
  "処理": [
    "1: Sane は勝敗1・終局性1・Outcome Floor あり",
    "2: Balanced は勝敗1・終局性1",
    "3: EndIt は勝敗0.25・終局性1（初期値。実測後に調整する。#405）",
    "4: PureEndGame は勝敗0・終局性1"
  ],
  "引数": ["preset: プリセット"],
  "戻り値": "重みの組",
  "副作用": "なし",
  "エラー": "なし"
} */
[[nodiscard]] PresetWeights preset_weights(TerminationPreset preset) noexcept;

/* {
  "責務": "TerminationConfig: 終局性評価の設定値を表す。初期値は実測前の提案で、設定として差し替え可能",
  "フィールド": {
    "horizon_ply": "探索の終局判定の打切り手数 H（既定 32。#405 の Termination Horizon の最大値）",
    "alpha": "終局確率の係数 [0,1]（既定 1。#405 の初期値）",
    "beta": "期待残り手数の係数 [0,1]（既定 1。#405 の初期値）",
    "floor_epsilon_cp": "Outcome Floor の許容幅（センチポーン、既定 50。#405 の初期値）",
    "base_cp_scale": "基準評価の正規化幅（センチポーン、既定 1000。#405 の初期値）"
  },
  "副作用": "なし",
  "エラー": "validate_termination_config で検査する"
} */
struct TerminationConfig {
    std::uint32_t horizon_ply{32};
    double alpha{1.0};
    double beta{1.0};
    double floor_epsilon_cp{50.0};
    double base_cp_scale{1000.0};
};

/* {
  "責務": "validate_termination_config: 設定値が範囲内かを検査する",
  "処理": [
    "1: horizon_ply が 1 以上かを確かめる",
    "2: alpha と beta が有限かつ [0,1] かを確かめる",
    "3: floor_epsilon_cp が有限かつ 0 以上かを確かめる",
    "4: base_cp_scale が有限かつ正かを確かめる"
  ],
  "引数": ["config: 検査する設定"],
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "範囲外なら std::invalid_argument"
} */
void validate_termination_config(const TerminationConfig& config);

/* {
  "責務": "SearchTerminationEvidence: 探索（H 手以内）から得た終局の証拠を表す。探索器の出力から作る",
  "フィールド": {
    "searched_nodes": "探索した節点数（1以上）",
    "terminal_nodes": "H 手以内に終局が見つかった節点数（searched_nodes 以下）",
    "mean_terminal_depth_ply": "終局が見つかった節点の平均手数（terminal_nodes が 0 の時は無視し、0 以上 H 以下）",
    "legal_replies": "応手の合法手数",
    "forcing_replies": "王手・駒取りなど強制性のある応手の数（legal_replies 以下）"
  },
  "副作用": "なし",
  "エラー": "なし（検査は TerminationAnalyzer::analyze が行う）"
} */
struct SearchTerminationEvidence {
    std::uint32_t searched_nodes{0};
    std::uint32_t terminal_nodes{0};
    double mean_terminal_depth_ply{0.0};
    std::uint32_t legal_replies{0};
    std::uint32_t forcing_replies{0};
};

/* {
  "責務": "TerminationAnalysis: 終局性の分析結果を表す",
  "フィールド": {
    "terminal_density": "P_terminal_within_H の代理値。終局が見つかった節点の割合 [0,1]",
    "forcing_reply_ratio": "強制応手の割合 [0,1]（合法手が0なら0）",
    "endability": "終局へ導きやすさ [0,1]。密度・強制応手・終局の早さの均等平均",
    "terminal_found": "H 手以内に終局が見つかったか",
    "expected_remaining_plies": "期待残り手数。見つからない時は H（打切り値）",
    "urgency": "終局圧力 alpha * density - beta * (期待残り手数 / H)。[-1,1]"
  },
  "副作用": "なし",
  "エラー": "なし"
} */
struct TerminationAnalysis {
    double terminal_density{0.0};
    double forcing_reply_ratio{0.0};
    double endability{0.0};
    bool terminal_found{false};
    double expected_remaining_plies{0.0};
    double urgency{0.0};
};

/* {
  "責務": "TerminationAnalyzer: 探索の証拠から Endability・期待残り手数・終局圧力を計算する（状態を持たない）",
  "処理": [
    "1: 設定を検査して保持する",
    "2: 証拠を検査する",
    "3: 終局密度と強制応手の割合を計算する",
    "4: 終局が見つかれば平均手数を H で打ち切り、見つからなければ H を期待残り手数にする",
    "5: Endability を密度・強制応手・終局の早さ（1 - 手数 / H）の均等平均にする",
    "6: 終局圧力を alpha * 密度 - beta * (期待残り手数 / H) にする"
  ],
  "フィールド": {
    "config_": "終局性評価の設定（検査済み）"
  },
  "副作用": "なし",
  "エラー": "設定が範囲外、または証拠の不整合（節点0・終局数が節点数超過・手数が H 超過など）なら std::invalid_argument"
} */
class TerminationAnalyzer {
  public:
    /* {
      "責務": "TerminationAnalyzer: 設定を検査して保持する",
      "引数": ["config: 終局性評価の設定"],
      "戻り値": "なし",
      "副作用": "なし",
      "エラー": "設定が範囲外なら std::invalid_argument"
    } */
    explicit TerminationAnalyzer(TerminationConfig config);

    /* {
      "責務": "analyze: 探索の証拠から終局性の分析結果を作る",
      "引数": ["evidence: 探索の証拠"],
      "戻り値": "分析結果（urgency は [-1,1]）",
      "副作用": "なし",
      "エラー": "証拠が不整合なら std::invalid_argument"
    } */
    [[nodiscard]] TerminationAnalysis analyze(const SearchTerminationEvidence& evidence) const;

    /* {
      "責務": "config: 保持している設定を返す",
      "引数": [],
      "戻り値": "設定への参照",
      "副作用": "なし",
      "エラー": "なし"
    } */
    [[nodiscard]] const TerminationConfig& config() const noexcept;

  private:
    TerminationConfig config_;
};

/* {
  "責務": "TerminationCandidate: 候補1手の選択に使う値を表す",
  "フィールド": {
    "base_score_cp": "基準評価（センチポーン）。勝敗の重みが0より大きい、または Outcome Floor を使う時は必須",
    "urgency": "終局圧力 [-1,1]"
  },
  "副作用": "なし",
  "エラー": "なし"
} */
struct TerminationCandidate {
    std::optional<int> base_score_cp{};
    double urgency{0.0};
};

/* {
  "責務": "select_termination_candidate: プリセットに従って候補の添字を1つ選ぶ",
  "処理": [
    "1: 候補が空なら例外にする",
    "2: 勝敗の重みが0より大きい、または Outcome Floor を使う時は、全候補に基準評価が必要かを確かめる",
    "3: Outcome Floor を使う時は、基準評価の最大値から epsilon 以内の候補に絞り、終局圧力が最大のものを選ぶ",
    "4: それ以外は 勝敗重み * clamp(基準評価 / base_cp_scale, -1, 1) + 終局重み * 終局圧力 が最大のものを選ぶ",
    "5: 同点は添字が小さい方を選ぶ"
  ],
  "引数": ["candidates: 候補の一覧", "preset: プリセット", "config: 終局性評価の設定（検査済み）"],
  "戻り値": "選んだ候補の添字",
  "副作用": "なし",
  "エラー": "候補が空、設定が範囲外、必要な基準評価が無い時は std::invalid_argument"
} */
[[nodiscard]] std::size_t select_termination_candidate(const std::vector<TerminationCandidate>& candidates,
                                                       TerminationPreset preset, const TerminationConfig& config);

/* {
  "責務": "GameLengthSummary: 対局手数の平均と中央値を表す（Avg/Median game length metrics）",
  "フィールド": {
    "average": "平均手数",
    "median": "中央値の手数（偶数個の時は中央2つの平均）"
  },
  "副作用": "なし",
  "エラー": "なし"
} */
struct GameLengthSummary {
    double average{0.0};
    double median{0.0};
};

/* {
  "責務": "summarize_game_lengths: 対局手数の一覧から平均と中央値を求める",
  "処理": [
    "1: 一覧が空なら例外にする",
    "2: 合計を平均で割って平均にする",
    "3: 複製を昇順に並べ、中央値を求める"
  ],
  "引数": ["lengths: 対局の手数の一覧（終局済みの対局のみ）"],
  "戻り値": "平均と中央値",
  "副作用": "なし",
  "エラー": "一覧が空なら std::invalid_argument"
} */
[[nodiscard]] GameLengthSummary summarize_game_lengths(const std::vector<std::uint32_t>& lengths);

/* {
  "責務": "is_earlier_termination: 候補側の対局が基準側より終局が早まっているかを判定する（Buzzer vs Snail の判定の部品。#405）",
  "処理": [
    "1: 両方の一覧について平均手数を求める（空の一覧は例外）",
    "2: 候補側の平均手数が基準側より厳密に小さい時だけ true を返す",
    "3: 判定の閾値（許容差）は実測後に定義するため、現時点では厳密な比較のみを行う（#405 の数値閾値は実測後）"
  ],
  "引数": ["candidate_lengths: 候補側（例: Buzzer）の終局済み対局の手数", "baseline_lengths: 基準側（例: Snail）の終局済み対局の手数"],
  "戻り値": "候補側の平均手数が基準側より小さければ true",
  "副作用": "なし",
  "エラー": "どちらかの一覧が空なら std::invalid_argument"
} */
[[nodiscard]] bool is_earlier_termination(const std::vector<std::uint32_t>& candidate_lengths,
                                          const std::vector<std::uint32_t>& baseline_lengths);

/* {
  "責務": "RemainingPliesRecord: 対局の各局面について、実際の終局までの残り手数を表す（remaining plies telemetry）",
  "フィールド": {
    "ply_index": "対局開始からの手数（0 が開始局面、total_plies が終局局面）",
    "remaining_plies": "実際の終局までの残り手数（total_plies - ply_index）",
    "terminal_reason": "対局の終了理由（ルール上の終了）"
  },
  "副作用": "なし",
  "エラー": "なし"
} */
struct RemainingPliesRecord {
    std::uint32_t ply_index{0};
    std::uint32_t remaining_plies{0};
    TerminalReason terminal_reason{TerminalReason::Ongoing};
};

/* {
  "責務": "make_remaining_plies_records: 終局した対局から、各局面の実際の残り手数の記録を作る（#405 の remaining plies telemetry）",
  "処理": [
    "1: 終了理由がルール上の終了でなければ例外にする（探索打切りでは実際の終局ではない）",
    "2: ply_index を 0 から total_plies まで並べ、残り手数を total_plies - ply_index にする",
    "3: 記録の一覧（total_plies + 1 件）を返す"
  ],
  "引数": ["total_plies: 対局の総手数", "reason: 対局の終了理由（ルール上の終了であること）"],
  "戻り値": "各局面の残り手数の記録",
  "副作用": "なし",
  "エラー": "終了理由がルール上の終了でなければ std::invalid_argument"
} */
[[nodiscard]] std::vector<RemainingPliesRecord> make_remaining_plies_records(std::uint32_t total_plies,
                                                                             TerminalReason reason);

} /* namespace kadoka::specialty */
