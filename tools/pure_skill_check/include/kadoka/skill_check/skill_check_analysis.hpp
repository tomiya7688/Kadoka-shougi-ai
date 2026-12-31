#pragma once

// 技能判定探索器の分析層（Issue #335）。
// 要約: 技能成長（世代 checkpoint）、同一局面の多 seed 調査、#323 の詳細表示へ渡す JSON を提供する。
// 画面の描画と Rating の算出は含めない（#323、#302 の担当）。

#include "kadoka/position.hpp"
#include "kadoka/skill_check/skill_check_engine.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace kadoka::shogi::skill_check {

/*
{
  "責務": { "SkillGeneration": "技能成長の 1 世代分の checkpoint を保持する" },
  "フィールド": {
    "generation": "世代番号（0 は成長前）",
    "experience": "成功して寄与が正だった技能使用の累計（XP）",
    "skills": "この世代の終了時点の技能表",
    "deltas": "この世代で変化した技能値の合計"
  }
}
*/
struct SkillGeneration {
    std::size_t generation{0};
    std::uint64_t experience{0};
    SkillSheet skills;
    std::map<std::string, int> deltas;
};

/*
{
  "責務": { "run_skill_growth": "局面の列で探索し、寄与の記録から技能表を世代ごとに成長させる" },
  "処理": [
    "世代 0 に現在の技能表を置く",
    "世代ごとに seed を世代番号だけずらし、各局面を探索して apply_growth を適用する",
    "勝敗は使わず、判定の成功と寄与（失敗の結果を含む）だけで更新する"
  ],
  "引数": {
    "config": "開始時の設定（技能表を含む）",
    "positions": "成長に使う局面",
    "rule": "成長規則",
    "generations": "世代数",
    "limits": "各探索の上限"
  },
  "戻り値": { "timeline": "世代 0 を含む checkpoint の列（generations + 1 件）" },
  "エラー": { "std::invalid_argument": "positions が空の場合" }
}
*/
std::vector<SkillGeneration> run_skill_growth(const SkillCheckReasonerConfig& config,
                                              const std::vector<Position>& positions, const GrowthRule& rule,
                                              std::size_t generations, const SearchLimits& limits);

/*
{
  "責務": { "serialize_skill_sheet": "技能表を「id=値」の行（id 順）にする（checkpoint の保存形式）" },
  "引数": { "sheet": "技能表" },
  "戻り値": { "text": "保存形式の文字列" }
}
*/
std::string serialize_skill_sheet(const SkillSheet& sheet);

/*
{
  "責務": { "parse_skill_sheet": "serialize_skill_sheet の形式から技能表を復元する" },
  "引数": { "text": "保存形式の文字列" },
  "戻り値": { "sheet": "技能表" },
  "エラー": { "std::invalid_argument": "行に = が無い、値が整数でない、範囲外、id が空か重複の場合" }
}
*/
SkillSheet parse_skill_sheet(std::string_view text);

/*
{
  "責務": { "SeedSurvey": "同一局面を複数 seed で探索した分布を保持する" },
  "フィールド": {
    "samples": "調べた seed の数",
    "move_counts": "指し手（USI 表記）ごとの回数",
    "move_entropy_bits": "指し手分布のエントロピー（bit）",
    "outcome_counts": "技能ごとの判定回数。順は成功・失敗・致命・ファンブル",
    "requested": "要求計算量の合計",
    "granted": "付与計算量の合計",
    "denied": "拒否計算量の合計",
    "critical_bonus": "致命の追加計算量の合計",
    "granted_variance": "付与計算量の母分散"
  }
}
*/
struct SeedSurvey {
    std::size_t samples{0};
    std::map<std::string, std::size_t> move_counts;
    double move_entropy_bits{0.0};
    std::map<std::string, std::array<std::size_t, 4>> outcome_counts;
    std::uint64_t requested{0};
    std::uint64_t granted{0};
    std::uint64_t denied{0};
    std::uint64_t critical_bonus{0};
    double granted_variance{0.0};
};

/*
{
  "責務": { "survey_seeds": "config.seed から samples 個の連続する seed で同じ局面を探索し、分布を集計する" },
  "引数": { "config": "設定", "position": "局面", "samples": "seed の数", "limits": "探索の上限" },
  "戻り値": { "survey": "分布" },
  "エラー": { "std::invalid_argument": "samples が 0 の場合" }
}
*/
SeedSurvey survey_seeds(const SkillCheckReasonerConfig& config, const Position& position, std::size_t samples,
                        const SearchLimits& limits);

/*
{
  "責務": { "skill_report_json": "技能表と直近 1 手の記録を #323 向けの JSON にする" },
  "処理": ["技能表、思考経路、判定、要求・付与されたツール、計算量、寄与、出目、停止理由を書き出す"],
  "引数": { "sheet": "判定に使った技能表", "report": "直近 1 手の記録" },
  "戻り値": { "json": "schema が kadoka.skill_check.report.v1 の JSON" }
}
*/
std::string skill_report_json(const SkillSheet& sheet, const SkillCheckReport& report);

/*
{
  "責務": { "seed_survey_json": "seed 調査の結果を #323 向けの JSON にする（個体の比較は複数件を並べる）" },
  "引数": { "sheet": "調査に使った技能表", "survey": "分布" },
  "戻り値": { "json": "schema が kadoka.skill_check.seed_survey.v1 の JSON" }
}
*/
std::string seed_survey_json(const SkillSheet& sheet, const SeedSurvey& survey);

/*
{
  "責務": { "growth_timeline_json": "成長の世代列を #323 向けの JSON にする" },
  "引数": { "timeline": "run_skill_growth の結果" },
  "戻り値": { "json": "schema が kadoka.skill_check.growth.v1 の JSON" }
}
*/
std::string growth_timeline_json(const std::vector<SkillGeneration>& timeline);

} // namespace kadoka::shogi::skill_check
