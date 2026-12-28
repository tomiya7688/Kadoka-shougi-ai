#pragma once

/*
{
  "責務": {
    "mei_decision": "固定条件（局面・予算・seed・version）で鳴の着手を1つ決める入口と、Registry への登録を提供する"
  },
  "依存": ["kadoka_shogi_core", "kadoka_shogi_mei_promotion", "core_adapter", "kadoka_shogi_best_manifest（Registry）"],
  "補足": [
    "WinValue と CatastrophicRisk はリーグ側の評価器を呼び出し側が注入する。鳴は成りの項だけを加える",
    "同点は seed から決まる順序で解く。同じ局面・予算・seed・version なら同じ着手になる",
    "リーグの対局ループ（headless_match）への接続は後続単位（#357）"
  ]
}
*/

#include "kadoka/mei/mei_promotion.hpp"
#include "kadoka/position.hpp"
#include "kadoka/types.hpp"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace kadoka::best {
class ParticipantRegistry;
}

namespace kadoka::mei {

/*
{
  "責務": { "MeiStopReason": "着手決定が止まった理由を表す" },
  "補足": [
    "Completed は全候補を評価した。Cancelled は取消要求で止めた。BudgetExhausted は予算で止めた",
    "Terminal は終局の局面。NoCandidates は合法手が無い局面（終局判定と食い違う場合の保険）"
  ]
}
*/
enum class MeiStopReason {
    Completed,
    Cancelled,
    BudgetExhausted,
    Terminal,
    NoCandidates,
};

/*
{
  "責務": { "MeiDecisionRequest": "固定条件の着手決定に渡す入力（予算・seed・version・評価器）を表す" },
  "フィールド": {
    "version": "鳴のバージョン表記。結果とtraceに残す",
    "preference": "重みと地平線を含む PromotionPreference",
    "seed": "同点の解き方を決める seed",
    "candidate_budget": "評価する候補（手または成り組）の上限。1以上",
    "is_cancelled": "呼ぶたびに取消要求の有無を返す。空なら取消されない",
    "win_value": "局面と手番側の色から WinValue を返す（手番側の視点）",
    "catastrophic_risk": "局面と手番側の色から致命的な危険（0以上）を返す"
  },
  "補足": ["win_value と catastrophic_risk は空であってはならない"]
}
*/
struct MeiDecisionRequest {
    std::string version;
    PromotionPreference preference{};
    std::uint64_t seed = 0;
    std::size_t candidate_budget = 1;
    std::function<bool()> is_cancelled{};
    std::function<double(const shogi::Position&, shogi::Color)> win_value{};
    std::function<double(const shogi::Position&, shogi::Color)> catastrophic_risk{};
};

/*
{
  "責務": { "MeiTraceEntry": "評価した1候補の結果（着手・値・成りの区分・決定）を表す。#323 の詳細表示と metrics に使う" },
  "フィールド": {
    "move": "USI 表記の手",
    "value": "MeiValue の値",
    "rule": "成りの区分（任意・強制・なし）",
    "decision": "成るか成らないか",
    "mandatory": "強制成りだったかどうか。任意の決定と混同しない",
    "optional_decision": "鳴が選んだ任意の成り判断かどうか"
  }
}
*/
struct MeiTraceEntry {
    std::string move;
    double value = 0.0;
    PromotionRule rule = PromotionRule::None;
    PromotionDecision decision = PromotionDecision::NonPromote;
    bool mandatory = false;
    bool optional_decision = false;
};

/*
{
  "責務": { "MeiDecision": "固定条件の着手決定の結果（着手・停止理由・version・trace・identity の集計）を表す" },
  "フィールド": {
    "move": "選んだ着手。候補が無い・取消で評価が無い場合は empty",
    "stop_reason": "停止理由",
    "version": "鳴のバージョン表記",
    "trace": "評価した候補の一覧（評価順）",
    "counters": "identity metrics の集計（成り機会と任意の成り判断）"
  }
}
*/
struct MeiDecision {
    std::optional<shogi::Move> move{};
    MeiStopReason stop_reason = MeiStopReason::Completed;
    std::string version;
    std::vector<MeiTraceEntry> trace;
    IdentityCounters counters{};
};

/*
{
  "責務": {
    "decide_fixed": "固定条件（局面・予算・seed・version）で、鳴の着手を1つ決める"
  },
  "処理": [
    "1: 入力（予算・評価器・preference）を検査する",
    "2: 終局の局面なら Terminal で止める",
    "3: 合法手を、成り候補の組と単独の手に分ける",
    "4: 単位の順を seed から決め、予算と取消の範囲で順に評価する",
    "5: 成り候補は choose_promotion で成るかを決め、その手の MeiValue を使う",
    "6: 値が最大の単位を選ぶ（同点は先に評価した単位）"
  ],
  "引数": {
    "position": "指す側の局面",
    "request": "固定条件の入力"
  },
  "戻り値": { "decision": "着手・停止理由・trace・identity の集計" },
  "エラー": {
    "invalid_argument": "preference が不正、評価器が空、または candidate_budget が 0 の場合",
    "Core の例外": "局面や手が不正な場合は、Core の例外をそのまま送出"
  },
  "補足": [
    "取消は単位ごとに確認し、取消の時点で評価済みの最善を返す",
    "強制成りは Mandatory として数え、鳴の決定（任意の判断）の母数に入れない"
  ]
}
*/
[[nodiscard]] MeiDecision decide_fixed(const shogi::Position& position, const MeiDecisionRequest& request);

/*
{
  "責務": {
    "register_mei_presets": "鳴の3つのプリセット（LIGHT・STANDARD・OBSESSED）を、共通の ParticipantRegistry に登録する"
  },
  "処理": [
    "1: プリセットごとに重みの正規化文字列を作り、SHA-256 の構成ハッシュにする",
    "2: 個体の種別・家系・版を入れ、再現可能な ID を計算する",
    "3: Registry に登録する（重複は例外）"
  ],
  "引数": {
    "registry": "登録先の ParticipantRegistry",
    "model_version": "鳴のバージョン表記"
  },
  "戻り値": { "なし": "登録できなかった場合は registry が投げる例外をそのまま送出する" },
  "エラー": { "invalid_argument": "同じ版の登録が既にある場合、または個体の検査に失敗した場合" },
  "補足": ["登録の内容は preset と version だけで決まる"]
}
*/
void register_mei_presets(kadoka::best::ParticipantRegistry& registry, std::string_view model_version);

/*
{
  "責務": { "register_mei_pure_references": "鳴のPure参照5種を、共通の ParticipantRegistry に登録する" },
  "処理": ["1: 参照名を model_id にして、重みの構成ハッシュで登録する"],
  "引数": { "registry": "登録先", "model_version": "鳴のバージョン表記" },
  "戻り値": { "なし": "registry を更新する" },
  "エラー": { "invalid_argument": "同じ版の登録が既にある場合" },
  "補足": ["対局での比較は Game Adapter（#208）が要る"]
}
*/
void register_mei_pure_references(kadoka::best::ParticipantRegistry& registry, std::string_view model_version);

} // namespace kadoka::mei
