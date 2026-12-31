#pragma once

// 技能判定つき探索器（Issue #335 の「探索者」）を提供する。
// 要約: 局面ごとに、時間管理・局面評価・深読み・実行の各段階で技能判定を行い、
// 成功した認知ツールの結果だけを知識状態へ入れて手を選ぶ。合法手は Core が保証する。
// 判定はダイス（seed 付き）で行い、同じ局面・seed・設定なら同じ手と同じ思考経路を返す。

#include "kadoka/engine.hpp"
#include "kadoka/skill_check/skill_check.hpp"

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace kadoka::shogi::skill_check {

/*
{
  "責務": { "SkillCheckReasonerConfig": "探索者の seed・技能表・判定規則・計算量予算・ゲートの有無を保持する" },
  "フィールド": {
    "seed": "ダイスの seed。同じ seed なら同じ出目列",
    "skills": "技能表（既定は汎用技能すべて 50、暫定値 #335）",
    "rules": "判定規則と難易度表",
    "node_budget": "1 手あたりの計算量（評価回数）の上限（暫定値、#335）。node_limit があれば小さい方を使う",
    "critical_bonus_nodes": "致命判定で追加される計算量（暫定値、#335）",
    "gate_tools": "false なら認知ツールをダイスなしで常に利用可能にする（研究用の A/B）",
    "gate_execution": "false なら実行判定を行わず、最善手をそのまま指す（研究用の A/B）"
  },
  "補足": ["既定値はすべて Issue #335 の初期候補に基づく暫定値。実測後に定義する"]
}
*/
struct SkillCheckReasonerConfig {
    std::uint64_t seed{1};
    SkillSheet skills{SkillSheet::make_default()};
    CheckRules rules{};
    std::uint64_t node_budget{256};
    std::uint64_t critical_bonus_nodes{32};
    bool gate_tools{true};
    bool gate_execution{true};
};

/*
{
  "責務": { "SkillCheckReport": "直近の 1 手の判定記録・思考経路・知識・計算量・寄与を保持する（#323 の詳細表示の入力）" },
  "フィールド": {
    "thought_path": "思考経路の段の列",
    "grants": "認知ツールのゲート結果の列",
    "knowledge": "今回の意思決定に使えた知識",
    "compute": "計算量の計上",
    "credits": "技能の寄与（credit assignment）の推定",
    "dice_log": "今回振った出目の履歴（seed replay の検証用）",
    "stop_reason": "停止理由（no_legal_moves・executed・fallback のいずれか）"
  }
}
*/
struct SkillCheckReport {
    std::vector<ThoughtStep> thought_path;
    std::vector<ToolGrant> grants;
    KnowledgeState knowledge;
    ComputeLedger compute;
    std::vector<SkillCredit> credits;
    std::vector<DiceRollRecord> dice_log;
    std::string stop_reason;
};

/*
{
  "責務": { "make_reasoner_config": "参照個体の名前から、その既定の設定を返す（Pure / Reference 節）" },
  "処理": [
    "pure_skill_check_reasoner_v1 は全判定を有効にする",
    "pure_dice_gated_search_v1 は認知ツールだけダイスで判定し、実行は最善手をそのまま指す",
    "pure_stochastic_cognitive_access_v1 は認知ツールだけダイスで判定し、致命を無効にする",
    "それ以外の名前は例外にする"
  ],
  "引数": { "reference": "参照個体の名前", "seed": "ダイスの seed" },
  "戻り値": { "config": "設定" },
  "エラー": { "std::invalid_argument": "未知の参照個体名の場合" }
}
*/
SkillCheckReasonerConfig make_reasoner_config(std::string_view reference, std::uint64_t seed);

/*
{
  "責務": { "derive_dice_seed": "設定の seed と局面から、その 1 手で使うダイスの seed を作る" },
  "処理": ["局面の SFEN を FNV-1a で 64bit 値にする", "seed と混ぜて splitmix64 の仕上げ関数で拡散する"],
  "引数": { "seed": "設定の seed", "position": "探索対象の局面" },
  "戻り値": { "dice_seed": "同じ seed と局面なら同じ値" },
  "補足": ["seed をそのまま使うと 1 局の全手で同じ出目列になるため、局面ごとに変える（Issue #335）"]
}
*/
std::uint64_t derive_dice_seed(std::uint64_t seed, const Position& position);

/*
{
  "責務": { "SkillCheckReasoner": "技能判定に従って手を選ぶ探索器。Engine を派生し、履歴なしの探索として動く" },
  "処理": [
    "合法手を列挙し、時間管理の判定（時間制限がある時）を行う",
    "局面評価ツールを判定し、成功なら合法手ごとに静的評価を求める（失敗なら合法手の列挙順）",
    "深読みツールを判定し、成功なら 2 手読みの評価で置き換える（時間切れの恐れがあれば省く）",
    "評価の高い順に、実行判定に成功した手を指す。失敗なら次の候補へ、ファンブルなら誤った（最低評価の）合法手を指す",
    "全候補が失敗した時は最善手へ戻す（安全側の既定、#335）"
  ],
  "フィールド": {
    "config_": "判定規則や予算などの設定",
    "report_": "直近の 1 手の記録"
  },
  "補足": ["Core の合法手生成と終局判定だけを使い、違法手は返さない"]
}
*/
class SkillCheckReasoner final : public Engine {
  public:
    /*
    {
      "責務": { "SkillCheckReasoner": "設定を受けて探索器を作る" },
      "引数": { "config": "探索器の設定" }
    }
    */
    explicit SkillCheckReasoner(SkillCheckReasonerConfig config);

    /*
    {
      "責務": { "name": "参照個体の名前 pure_skill_check_reasoner_v1 を返す" },
      "戻り値": { "name": "探索器の名前" }
    }
    */
    [[nodiscard]] std::string name() const override;

    /*
    {
      "責務": { "search": "局面と制限から、技能判定を経て 1 手を選ぶ" },
      "処理": [
        "node_limit があれば、予算を min(node_budget, node_limit) にする",
        "判定の出目は derive_dice_seed(config の seed, 局面) から振る",
        "結果の info に思考経路を入れる"
      ],
      "引数": { "position": "探索対象の局面", "limits": "探索の上限。time_limit があれば時間管理の判定を行う" },
      "戻り値": { "result": "選んだ手と停止理由を含む探索結果。合法手が無い時は Move{} を返す" },
      "副作用": { "report_": "直近の 1 手の記録を作り直す" }
    }
    */
    [[nodiscard]] SearchResult search(const Position& position, const SearchLimits& limits) override;

    using Engine::search;

    /*
    {
      "責務": { "last_report": "直近の 1 手の判定記録を読み取り専用で返す" },
      "戻り値": { "report": "直近の 1 手の記録" }
    }
    */
    [[nodiscard]] const SkillCheckReport& last_report() const noexcept;

  private:
    SkillCheckReasonerConfig config_;
    SkillCheckReport report_;
};

} // namespace kadoka::shogi::skill_check
