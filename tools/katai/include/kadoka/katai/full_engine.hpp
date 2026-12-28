#pragma once

/*
{
  "責務": { "full_engine.hpp": "かたいやつ Full Engine の設定値・着手選択の統合点・manifest 生成を提供する" },
  "依存": ["kadoka_shogi_bad_move_evaluator（BadMoveEvaluator・安全手選択）", "kadoka_shogi_best_manifest（manifest・設定hash）", "kadoka_shogi_core（Position・Move）"]
}
*/

#include "kadoka/bad_move/bad_move_evaluator.hpp"
#include "kadoka/best/manifest.hpp"
#include "kadoka/position.hpp"
#include "kadoka/types.hpp"

#include <map>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace kadoka::katai {

using shogi::Move;

/*
{
  "責務": { "SelectionReason": "着手が選ばれた理由を区別する" },
  "補足": [
    "safe_candidate: 危険閾値未満の有効な手を選んだ",
    "least_bad_fallback: 全候補が危険閾値以上のため、最も悪さの小さい手（least-bad）を選んだ",
    "low_confidence_fallback: 信頼度の下限を満たす評価が無かったため、下限を外して least-bad を選んだ",
    "no_legal_move: 合法手が無いため着手は無い（投了の判断は呼び出し側）"
  ]
}
*/
enum class SelectionReason { safe_candidate, least_bad_fallback, low_confidence_fallback, no_legal_move };

/*
{
  "責務": { "selection_reason_name": "着手理由をログ・manifest用の固定文字列へ変換する" },
  "引数": { "reason": "変換する着手理由" },
  "戻り値": { "name": "snake_case の固定名（safe_candidate 等）" },
  "副作用": {},
  "エラー": {},
  "補足": ["全 enum 値に固定名を対応付ける"]
}
*/
[[nodiscard]] std::string_view selection_reason_name(SelectionReason reason) noexcept;

/*
{
  "責務": { "FullEngineConfig": "Full Engine の再現に必要な設定（評価器名・安全閾値・プロファイル）を保持する" },
  "フィールド": {
    "profile": "実行プロファイル名。v1 は deterministic のみ受け付ける（randomizer は未実装）",
    "evaluator_name": "使う BadMoveEvaluator の name()。実際の評価器と一致しなければ拒否する",
    "safety": "安全手選択の閾値（unsafe_threshold と min_confidence）",
    "risk_strategy": "応手の集約方式。worst_case か cvar",
    "cvar_alpha": "cvar の下側の割合 (0, 1]。worst_case では使わない",
    "badness_weight": "統合で badness に掛ける重み（正）",
    "risk_weight": "統合で risk に掛ける重み（0 以上）",
    "full_loss_value": "risk が 1.0 になる駒の損失（点）"
  },
  "補足": ["既定値は既存の SafetySelectionConfig の既定（0.5 / 0.0）と、参照評価器の名前に合わせる"]
}
*/
struct FullEngineConfig {
    std::string profile = "deterministic";
    std::string evaluator_name = "rule_based_material_loss";
    bad_move::SafetySelectionConfig safety{}; // 既定の閾値 0.5 は実測前の仮値（#200）
    std::string risk_strategy = "worst_case";
    double cvar_alpha = 0.1;       // 実測前の仮値（#200）
    double badness_weight = 1.0;   // 合成局面で確認した仮値（#199）
    double risk_weight = 1.0;      // 合成局面で確認した仮値（#199）
    double full_loss_value = 10.0; // 参照評価器の既定に合わせた仮値（#200）
};

/*
{
  "責務": { "validate_full_engine_config": "Full Engine 設定の制約を検査する" },
  "引数": { "config": "検査する設定" },
  "戻り値": { "errors": "問題の一覧。問題がなければ空" },
  "副作用": {},
  "エラー": {},
  "処理": [
    "profile が deterministic か確かめる",
    "evaluator_name が空でないか確かめる",
    "unsafe_threshold と min_confidence が [0, 1] の有限値か確かめる",
    "risk_strategy・cvar_alpha・重み・full_loss_value の範囲を確かめる"
  ]
}
*/
[[nodiscard]] std::vector<std::string> validate_full_engine_config(const FullEngineConfig& config);

/*
{
  "責務": { "to_config_map": "設定を manifest の config 用の文字列 map へ変換する（hash の入力になる）" },
  "引数": { "config": "変換する設定（検査済みであること）" },
  "戻り値": { "config_map": "キーと値の文字列 map。値は shortest round-trip の数値表記" },
  "副作用": {},
  "エラー": {},
  "処理": ["profile・evaluator・unsafe_threshold・min_confidence の4キーを作る", "数値は std::to_chars で固定表記にする"]
}
*/
[[nodiscard]] std::map<std::string, std::string> to_config_map(const FullEngineConfig& config);

/*
{
  "責務": { "KataiDecision": "1手の選択結果（手・悪さ・信頼度・理由・評価器名）を保持する" },
  "フィールド": {
    "move": "選んだ手。合法手が無ければ nullopt",
    "badness": "選んだ手の badness（合法手が無ければ 0）",
    "confidence": "選んだ手の confidence（合法手が無ければ 0）",
    "reason": "着手が選ばれた理由",
    "evaluator_name": "使った評価器の名前"
  }
}
*/
struct KataiDecision {
    std::optional<Move> move{};
    double badness = 0.0;
    double confidence = 0.0;
    SelectionReason reason = SelectionReason::no_legal_move;
    std::string evaluator_name{};
};

/*
{
  "責務": { "select_katai_move": "合法手を悪手評価器で評価し、危険手を除外して安全な手（全危険時は least-bad）を選ぶ統合点" },
  "処理": [
    "設定を検査し、評価器名が一致するか確かめる",
    "合法手が無ければ no_legal_move を返す",
    "評価器で合法手ごとの評価を得て、契約を検査する",
    "安全手選択（閾値未満の有効な手、無ければ least-bad）で手を選ぶ",
    "有効な評価が無ければ信頼度の下限を外して least-bad を選ぶ",
    "選んだ手の評価から理由を決める"
  ],
  "引数": {
    "position": "評価の基準となる局面（変更しない）",
    "legal_moves": "合法手の列（順序は同点時の優先順になる）",
    "evaluator": "BadMoveEvaluator の実装",
    "config": "Full Engine の設定"
  },
  "戻り値": { "decision": "選択結果" },
  "副作用": {},
  "エラー": {
    "std::invalid_argument": "設定が不正、評価器名が不一致、または評価の契約違反"
  },
  "補足": ["応手探索と Score Fusion は、評価器に FullEngineEvaluator を渡すと適用される"]
}
*/
[[nodiscard]] KataiDecision select_katai_move(const shogi::Position& position, std::span<const Move> legal_moves,
                                              const bad_move::BadMoveEvaluator& evaluator,
                                              const FullEngineConfig& config);

/*
{
  "責務": { "build_full_engine_manifest": "Full Engine の構成を kadoka_best の Full 層 manifest として作る" },
  "引数": {
    "config": "Full Engine の設定（検査済みであること）",
    "package_version": "AI Package の版（空なら検査で拒否される）"
  },
  "戻り値": { "manifest": "orchestrator と evaluation の構成要素と、設定 hash を持つ Full 層 manifest" },
  "副作用": {},
  "エラー": {
    "std::invalid_argument": "設定が不正、または manifest の検査に失敗した場合（理由を文字列に含む）"
  },
  "処理": [
    "設定を検査する",
    "orchestrator（katai_full_engine）と evaluation（評価器名）の構成要素を入れる",
    "設定 map を入れて config_hash を計算し、manifest を検査する"
  ]
}
*/
[[nodiscard]] best::KadokaBestManifest build_full_engine_manifest(const FullEngineConfig& config,
                                                                  std::string package_version);

} // namespace kadoka::katai
