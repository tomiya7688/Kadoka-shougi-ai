#pragma once

// 技能判定（TRPG型の確率的な認知アクセス）の純粋ロジックを提供する（Issue #335）。
// 要約: d100 のダイス、技能表、難易度、成功・失敗・致命・ファンブルの判定、
// 認知ツールのゲート、知識状態と思考経路、技能成長とクレジット割当、
// 予算（compute）の計上を、盤面に依存しない形で定義する。
// 探索器（Engine）への組み込みは skill_check_engine.hpp が担当する。

#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <random>
#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace kadoka::shogi::skill_check {

// 参照個体の名前（Issue #335 の Pure / Reference 節）。
inline constexpr std::string_view kReferenceSkillCheckReasonerV1 = "pure_skill_check_reasoner_v1";
inline constexpr std::string_view kReferenceDiceGatedSearchV1 = "pure_dice_gated_search_v1";
inline constexpr std::string_view kReferenceStochasticCognitiveAccessV1 = "pure_stochastic_cognitive_access_v1";

/*
{
  "責務": { "Difficulty": "判定の難しさの段階を表す。成功に必要な目標値を補正する" },
  "補足": ["補正値は CheckRules の DifficultyTable で設定する（設定値、#335）"]
}
*/
enum class Difficulty : std::uint8_t {
    Easy,
    Normal,
    Hard,
    Extreme,
};

/*
{
  "責務": { "CheckOutcome": "技能判定の結果区分。成功・失敗と、極端な成功（致命）・極端な失敗（ファンブル）を分ける" },
  "補足": ["Fumble は単なる Failure とは別の研究用区分（誤情報・探索事故の候補）"]
}
*/
enum class CheckOutcome : std::uint8_t {
    Success,
    Failure,
    Critical,
    Fumble,
};

/*
{
  "責務": { "DiceRollRecord": "1 回のダイスの出目と、その振られた順番を記録する（seed replay の検証に使う）" },
  "フィールド": {
    "index": "同じ DiceRoller 内での振り番号（0 始まり）",
    "sides": "面数",
    "value": "出目（1 以上 sides 以下）"
  }
}
*/
struct DiceRollRecord {
    std::uint64_t index{0};
    unsigned sides{0};
    unsigned value{0};
};

/*
{
  "責務": { "DiceExpression": "NdM+K 形式のダイス式を表す（configurable dice expression）" },
  "フィールド": {
    "count": "振る個数（1 以上）",
    "sides": "面数（1 以上）",
    "modifier": "合計に加える定数"
  },
  "補足": ["d100 の基準判定は roll(100) で行い、式は補助の設定値として使う"]
}
*/
struct DiceExpression {
    unsigned count{1};
    unsigned sides{100};
    int modifier{0};
};

/*
{
  "責務": { "DiceRoller": "seed から決まる乱数列で出目を返す独立コンポーネント。同じ seed なら同じ出目列を返す" },
  "処理": [
    "std::mt19937_64 を seed で初期化する",
    "剰余の偏りを避けるため、割り切れない端の値は棄却して引き直す",
    "振った出目を log_ に記録する"
  ],
  "フィールド": {
    "seed_": "初期化に使った seed。記録して再現に使う",
    "engine_": "乱数列の状態",
    "log_": "振った出目の履歴"
  },
  "補足": ["std::uniform_int_distribution は処理系依存のため使わない（決定性の保証）"]
}
*/
class DiceRoller {
  public:
    /*
    {
      "責務": { "DiceRoller": "seed を受けて乱数列を初期化する" },
      "引数": { "seed": "乱数の種" },
      "副作用": { "engine_": "seed で初期化される" }
    }
    */
    explicit DiceRoller(std::uint64_t seed);

    /*
    {
      "責務": { "roll": "[1, sides] の一様な出目を 1 つ振り、履歴へ記録する" },
      "処理": ["棄却法で偏りなく [0, sides) を作り、1 を足す", "log_ に振り番号・面数・出目を追加する"],
      "引数": { "sides": "面数。1 以上であること" },
      "戻り値": { "value": "出目" },
      "副作用": { "engine_": "乱数列を進める", "log_": "1 件追加する" },
      "エラー": { "std::invalid_argument": "sides が 0 の場合" }
    }
    */
    unsigned roll(unsigned sides);

    /*
    {
      "責務": { "roll_expression": "NdM+K のダイス式を振り、合計を返す" },
      "処理": ["count 回 roll(sides) を振って合計し、modifier を足す", "結果は 1 未満にならないよう 1 で下限を切る"],
      "引数": { "expression": "振るダイス式" },
      "戻り値": { "total": "合計値（1 以上）" },
      "副作用": { "engine_": "乱数列を進める", "log_": "count 件追加する" },
      "エラー": { "std::invalid_argument": "count か sides が 0 の場合" }
    }
    */
    int roll_expression(const DiceExpression& expression);

    /*
    {
      "責務": { "seed": "初期化に使った seed を返す" },
      "戻り値": { "seed": "乱数の種" }
    }
    */
    [[nodiscard]] std::uint64_t seed() const noexcept;

    /*
    {
      "責務": { "log": "振った出目の履歴を読み取り専用で返す" },
      "戻り値": { "records": "振り番号順の履歴" }
    }
    */
    [[nodiscard]] const std::vector<DiceRollRecord>& log() const noexcept;

  private:
    std::uint64_t seed_;
    std::mt19937_64 engine_;
    std::vector<DiceRollRecord> log_;
};

/*
{
  "責務": { "parse_dice_expression": "NdM または NdM+K（K は負も可）の文字列を DiceExpression に変換する" },
  "引数": { "text": "ダイス式の文字列。例: 2d6+1" },
  "戻り値": { "expression": "解析済みのダイス式" },
  "エラー": { "std::invalid_argument": "形式が合わない、または count か sides が 0 の場合" }
}
*/
DiceExpression parse_dice_expression(std::string_view text);

/*
{
  "責務": { "generic_skill_ids": "汎用技能（認知・行動）の識別子の一覧を返す" },
  "戻り値": { "ids": "汎用技能 id の列（search・deep_read など）" },
  "補足": ["技能表の既定の初期項目として使う。ゲーム固有の技能は SkillAdapter で汎用技能へ写す"]
}
*/
const std::vector<std::string>& generic_skill_ids();

/*
{
  "責務": { "SkillSheet": "技能名から 0-100 の技能値への表を保持する。技能値は明示的な parameter" },
  "フィールド": { "values_": "技能 id から技能値（0-100）への対応" },
  "補足": ["範囲外の値は設定時に拒否する", "学習で変わる中心 parameter は技能値"]
}
*/
class SkillSheet {
  public:
    /*
    {
      "責務": { "set": "技能値を設定する。既存の値は上書きする" },
      "処理": ["value が 0 未満または 100 を超えれば拒否する", "values_ に格納する"],
      "引数": { "id": "技能 id。空文字は不可", "value": "技能値（0-100）" },
      "副作用": { "values_": "1 件設定される" },
      "エラー": { "std::invalid_argument": "id が空、または value が範囲外の場合" }
    }
    */
    void set(const std::string& id, int value);

    /*
    {
      "責務": { "get": "技能値を返す" },
      "引数": { "id": "技能 id" },
      "戻り値": { "value": "技能値（0-100）" },
      "エラー": { "std::out_of_range": "id が未登録の場合" }
    }
    */
    [[nodiscard]] int get(const std::string& id) const;

    /*
    {
      "責務": { "has": "技能が登録されているかを返す" },
      "引数": { "id": "技能 id" },
      "戻り値": { "exists": "登録されていれば true" }
    }
    */
    [[nodiscard]] bool has(const std::string& id) const;

    /*
    {
      "責務": { "values": "技能表を読み取り専用で返す" },
      "戻り値": { "values": "技能 id から技能値への表" }
    }
    */
    [[nodiscard]] const std::map<std::string, int>& values() const noexcept;

    /*
    {
      "責務": { "make_default": "汎用技能すべてを既定値 50 で持つ技能表を作る（設定値、#335）" },
      "戻り値": { "sheet": "既定の技能表" },
      "補足": ["既定値 50 は Issue #335 の初期値候補に合わせた設定値"]
    }
    */
    [[nodiscard]] static SkillSheet make_default();

  private:
    std::map<std::string, int> values_;
};

/*
{
  "責務": { "character_build_names": "探索者の型（構成）の名前の一覧を返す（Character Build Diversity 節）" },
  "戻り値": { "names": "型の名前の列（all_round・high_search_low_tactics など）" },
  "補足": ["型の数と名前は設定値（#335）。学習や対局評価で型の効果を測るのは別の作業"]
}
*/
const std::vector<std::string>& character_build_names();

/*
{
  "責務": { "make_character_build": "探索者の型の名前から、その技能表を作る（Character Build Diversity 節）" },
  "処理": [
    "既定の技能表（汎用技能すべて 50）を作る",
    "型ごとに高める技能と下げる技能を設定する（値は設定値、#335）",
    "未知の型名は例外にする"
  ],
  "引数": { "build": "型の名前（character_build_names の要素）" },
  "戻り値": { "sheet": "型に対応する技能表" },
  "エラー": { "std::invalid_argument": "未知の型名の場合" },
  "補足": ["型は技能値の組み合わせだけで表す。思考経路の生成規則は変えない"]
}
*/
SkillSheet make_character_build(std::string_view build);

/*
{
  "責務": { "DifficultyTable": "難易度ごとの目標値の補正（effective_target = skill + modifier）を保持する" },
  "フィールド": {
    "easy": "Easy の補正（設定値、#335）",
    "normal": "Normal の補正（設定値、#335）",
    "hard": "Hard の補正（設定値、#335）",
    "extreme": "Extreme の補正（設定値、#335）"
  }
}
*/
struct DifficultyTable {
    int easy{20};
    int normal{0};
    int hard{-20};
    int extreme{-40};
};

/*
{
  "責務": { "CheckRules": "成功・致命・ファンブルの判定規則と難易度表を保持する。研究用に各区分を無効化できる" },
  "フィールド": {
    "critical_max_roll": "この出目以下で、かつ成功なら Critical（設定値、#335）",
    "fumble_min_roll": "この出目以上なら Fumble（設定値、#335）",
    "critical_enabled": "false なら Critical を Success として扱う",
    "fumble_enabled": "false なら Fumble を作らない",
    "difficulties": "難易度の補正表"
  }
}
*/
struct CheckRules {
    unsigned critical_max_roll{5};
    unsigned fumble_min_roll{96};
    bool critical_enabled{true};
    bool fumble_enabled{true};
    DifficultyTable difficulties{};
};

/*
{
  "責務": { "difficulty_modifier": "難易度に対応する補正値を返す" },
  "引数": { "table": "補正表", "difficulty": "難易度" },
  "戻り値": { "modifier": "補正値" }
}
*/
int difficulty_modifier(const DifficultyTable& table, Difficulty difficulty);

/*
{
  "責務": { "effective_target": "技能値と難易度補正から判定の目標値を求める" },
  "処理": ["skill + modifier を求め、0 以上 100 以下に丸める"],
  "引数": { "skill": "技能値（0-100）", "modifier": "難易度補正" },
  "戻り値": { "target": "目標値（0-100）" }
}
*/
int effective_target(int skill, int modifier);

/*
{
  "責務": { "CheckResult": "1 回の技能判定の入力と結果を記録する" },
  "フィールド": {
    "skill": "判定に使った技能 id",
    "difficulty": "難易度",
    "target": "効果のある目標値（0-100）",
    "roll": "d100 の出目",
    "outcome": "判定の区分"
  },
  "補足": ["roll <= target で成功。Critical と Success は成功として扱う"]
}
*/
struct CheckResult {
    std::string skill;
    Difficulty difficulty{Difficulty::Normal};
    int target{0};
    unsigned roll{0};
    CheckOutcome outcome{CheckOutcome::Failure};

    /*
    {
      "責務": { "succeeded": "成功（Success または Critical）かを返す" },
      "戻り値": { "succeeded": "成功なら true" }
    }
    */
    [[nodiscard]] bool succeeded() const noexcept;
};

/*
{
  "責務": { "resolve_check": "d100 を振って技能判定の区分を決める（roll <= target で成功、規則に従って Critical と Fumble を分ける）" },
  "処理": [
    "難易度補正を加えた目標値を求める",
    "d100 を 1 回振る",
    "fumble_enabled かつ roll >= fumble_min_roll なら Fumble",
    "roll <= target なら、critical_enabled かつ roll <= critical_max_roll なら Critical、それ以外は Success",
    "それ以外は Failure"
  ],
  "引数": {
    "roller": "出目を振る DiceRoller",
    "sheet": "技能表",
    "skill": "判定する技能 id",
    "difficulty": "難易度",
    "rules": "判定規則"
  },
  "戻り値": { "result": "判定の記録" },
  "副作用": { "roller": "出目を 1 回振り、乱数列を進める" },
  "エラー": { "std::out_of_range": "技能 id が技能表に無い場合" }
}
*/
CheckResult resolve_check(DiceRoller& roller, const SkillSheet& sheet, const std::string& skill, Difficulty difficulty,
                          const CheckRules& rules);

/*
{
  "責務": { "CognitiveTool": "探索 module を、技能判定に成功した時だけ使える認知ツールとして表す" },
  "フィールド": {
    "id": "ツール id（例: deep_read）",
    "skill": "ゲートに使う技能 id",
    "difficulty": "ゲートの難易度",
    "cost_nodes": "ツールを使うときに要る計算量（評価回数）"
  }
}
*/
struct CognitiveTool {
    std::string id;
    std::string skill;
    Difficulty difficulty{Difficulty::Normal};
    std::uint64_t cost_nodes{0};
};

/*
{
  "責務": { "ToolGrant": "認知ツールのゲート結果を保持する" },
  "フィールド": {
    "tool_id": "ツール id",
    "check": "ゲートの判定記録",
    "granted": "利用可能になったか（Success と Critical と Fumble で true、Failure で false）",
    "misleading": "Fumble のとき true。ツールは使えるが結果が誤る（探索器は評価を反転する）",
    "bonus_nodes": "Critical のときに得る追加の計算量（設定値、#335）"
  },
  "補足": ["Fumble は利用可能だが誤情報（inverted confidence）として扱う。Core の合法手は変えない"]
}
*/
struct ToolGrant {
    std::string tool_id;
    CheckResult check{};
    bool granted{false};
    bool misleading{false};
    std::uint64_t bonus_nodes{0};
};

/*
{
  "責務": { "ComputeLedger": "1 手の探索で要求・付与・拒否された計算量と、致命による追加分を計上する" },
  "フィールド": {
    "remaining": "残りの計算量（評価回数）",
    "requested": "要求された計算量の合計",
    "granted": "付与された計算量の合計",
    "denied": "失敗判定などで拒否された計算量の合計",
    "critical_bonus": "致命判定で追加された計算量の合計"
  }
}
*/
struct ComputeLedger {
    std::uint64_t remaining{0};
    std::uint64_t requested{0};
    std::uint64_t granted{0};
    std::uint64_t denied{0};
    std::uint64_t critical_bonus{0};

    /*
    {
      "責務": { "request": "計算量を要求し、残量の範囲で付与する" },
      "処理": ["requested に加える", "付与量は min(cost, remaining)", "残りを超えた分は denied に加える"],
      "引数": { "cost": "要求する計算量" },
      "戻り値": { "amount": "付与された計算量" },
      "副作用": { "remaining": "付与量だけ減る", "granted": "付与量を加える", "denied": "不足分を加える" }
    }
    */
    std::uint64_t request(std::uint64_t cost);

    /*
    {
      "責務": { "deny": "判定の失敗などで使えなかった計算量を要求分として拒否計上する" },
      "引数": { "cost": "拒否する計算量" },
      "副作用": { "requested": "加算される", "denied": "加算される", "remaining": "変化しない" }
    }
    */
    void deny(std::uint64_t cost);

    /*
    {
      "責務": { "add_bonus": "致命判定の追加計算量を残量へ加える" },
      "引数": { "bonus": "追加する計算量" },
      "副作用": { "remaining": "加算される", "critical_bonus": "加算される" }
    }
    */
    void add_bonus(std::uint64_t bonus);
};

/*
{
  "責務": { "KnowledgeState": "今回の意思決定に使える知識（成功した認知結果）と、残りの予算・計画を保持する" },
  "フィールド": {
    "checks": "すべての判定記録（成功・失敗・致命・ファンブル）",
    "unavailable_tools": "今回使えなかったツール id の集合",
    "acquired_evidence": "成功した認知結果の要約（ツール id）",
    "confidence": "確信度（0-100）。成功した判定の割合から計算する",
    "current_plan": "現在の意図（指す手の説明）"
  },
  "補足": ["失敗した認知結果は知識の view に作用するだけで、Core の局面は変えない"]
}
*/
struct KnowledgeState {
    std::vector<CheckResult> checks;
    std::set<std::string> unavailable_tools;
    std::set<std::string> acquired_evidence;
    int confidence{0};
    std::string current_plan;

    /*
    {
      "責務": { "record_check": "判定記録を知識へ追加し、確信度を更新する" },
      "引数": { "check": "追加する判定記録" },
      "副作用": { "checks": "1 件追加される", "confidence": "成功割合へ更新される" }
    }
    */
    void record_check(const CheckResult& check);

    /*
    {
      "責務": { "record_grant": "ツールのゲート結果を知識へ反映する" },
      "処理": ["granted なら acquired_evidence に加える", "granted でなければ unavailable_tools に加える"],
      "引数": { "grant": "ゲート結果" },
      "副作用": { "acquired_evidence": "または unavailable_tools が更新される" }
    }
    */
    void record_grant(const ToolGrant& grant);
};

/*
{
  "責務": { "ThoughtStep": "思考経路の 1 段（判定名と結果）を表す" },
  "フィールド": {
    "label": "段の名前（例: 危険察知）",
    "outcome": "判定の区分。判定を伴わない段は Success として記録する",
    "detail": "補足（例: 対象の手）"
  }
}
*/
struct ThoughtStep {
    std::string label;
    CheckOutcome outcome{CheckOutcome::Success};
    std::string detail;
};

/*
{
  "責務": { "outcome_name": "判定区分を英語の名前（SUCCESS など）へ変換する" },
  "引数": { "outcome": "判定区分" },
  "戻り値": { "name": "SUCCESS・FAILURE・CRITICAL・FUMBLE のいずれか" }
}
*/
std::string outcome_name(CheckOutcome outcome);

/*
{
  "責務": { "format_thought_path": "思考経路を「段 OUTCOME -> 段 OUTCOME」の 1 行へ整形する" },
  "処理": ["段を順に「label OUTCOME」にし、「 -> 」で連結する", "detail は括弧で添える"],
  "引数": { "steps": "思考経路の段の列" },
  "戻り値": { "line": "整形済みの 1 行" }
}
*/
std::string format_thought_path(const std::vector<ThoughtStep>& steps);

/*
{
  "責務": { "SkillCredit": "技能の使用が勝ちへ寄与した量の推定（credit assignment）を表す" },
  "フィールド": {
    "skill": "技能 id",
    "contribution": "leave-one-tool-out で求めた寄与（with - without、評価値の差）",
    "successful_use": "その技能の判定が成功して使われたか",
    "harmful": "ファンブルなど、有害な結果が起きたか"
  }
}
*/
struct SkillCredit {
    std::string skill;
    double contribution{0.0};
    bool successful_use{false};
    bool harmful{false};
};

/*
{
  "責務": { "leave_one_tool_out": "ツールを使った場合と使わない場合の評価の差を返す（反事実の寄与）" },
  "引数": { "value_with": "ツールを使った時の評価", "value_without": "ツールを使わなかった時の評価" },
  "戻り値": { "contribution": "差（value_with - value_without）" }
}
*/
double leave_one_tool_out(double value_with, double value_without);

/*
{
  "責務": { "GrowthRule": "技能成長の規則（技能値の増分の上限と係数）を保持する（設定値、#335）" },
  "フィールド": {
    "gain_per_unit": "寄与 1.0 あたりの増分（設定値、#335）",
    "max_step": "1 回の成長で増やせる上限（設定値、#335）",
    "harm_penalty": "有害な使用で減らす量（設定値、#335）"
  },
  "補足": ["勝敗だけでは上げない。成功した使用で寄与が正の時だけ上げる"]
}
*/
struct GrowthRule {
    double gain_per_unit{2.0};
    int max_step{2};
    int harm_penalty{1};
};

/*
{
  "責務": { "apply_growth": "寄与の記録から技能値を成長させ、変化量の表を返す" },
  "処理": [
    "successful_use かつ contribution > 0 の技能は、gain_per_unit を掛けて切り捨てた増分（1 以上、max_step 以下）を加える",
    "harmful の技能は harm_penalty だけ減らす",
    "値は 0 以上 100 以下に収める"
  ],
  "引数": { "sheet": "更新する技能表", "credits": "寄与の記録", "rule": "成長規則" },
  "戻り値": { "deltas": "技能 id から変化量への表（変化なしは含めない）" },
  "副作用": { "sheet": "技能値が更新される" },
  "エラー": { "std::out_of_range": "寄与の技能 id が技能表に無い場合" }
}
*/
std::map<std::string, int> apply_growth(SkillSheet& sheet, const std::vector<SkillCredit>& credits,
                                        const GrowthRule& rule);

/*
{
  "責務": { "SkillAdapter": "ゲーム固有の技能名を汎用技能 id へ写す（cross-game skill mapping）" },
  "フィールド": {
    "game": "対象ゲームの名前（例: shogi）",
    "mapping": "ゲーム固有の技能名から汎用技能 id への対応"
  }
}
*/
struct SkillAdapter {
    std::string game;
    std::map<std::string, std::string> mapping;

    /*
    {
      "責務": { "to_generic": "ゲーム固有の技能名を汎用技能 id へ写す" },
      "引数": { "game_skill": "ゲーム固有の技能名" },
      "戻り値": { "generic": "対応する汎用技能 id。対応が無ければ空文字" }
    }
    */
    [[nodiscard]] std::string to_generic(const std::string& game_skill) const;
};

/*
{
  "責務": { "shogi_adapter": "将棋の技能名（王手・駒打ち など）を汎用技能へ写す対応表を返す" },
  "戻り値": { "adapter": "将棋用の SkillAdapter" }
}
*/
SkillAdapter shogi_adapter();

/*
{
  "責務": { "chess_adapter": "チェスの技能名（check・castling など）を汎用技能へ写す対応表を返す" },
  "戻り値": { "adapter": "チェス用の SkillAdapter" }
}
*/
SkillAdapter chess_adapter();

/*
{
  "責務": { "othello_adapter": "オセロの技能名（corner・flip など）を汎用技能へ写す対応表を返す" },
  "戻り値": { "adapter": "オセロ用の SkillAdapter" }
}
*/
SkillAdapter othello_adapter();

/*
{
  "責務": { "CheckGranularity": "技能判定を行う粒度（Issue #335 の判定の粒度 Fine・Medium・Coarse）を表す" },
  "値": {
    "Fine": "局面評価・深読み・実行の各段階に加え、実行の候補ごとに判定する",
    "Medium": "局面評価・深読み・実行の段階ごとに判定する（League 標準候補。#335）",
    "Coarse": "1 手につき実行の段階だけで 1 回判定する（#335）"
  },
  "補足": ["粒度ごとの判定点の定義だけを持つ。探索器への組み込みは探索に依存するため未実装"]
}
*/
enum class CheckGranularity : std::uint8_t {
    Fine,
    Medium,
    Coarse,
};

/*
{
  "責務": { "CheckPlan": "粒度に対応する判定点の有無を保持する" },
  "フィールド": {
    "evaluation": "局面評価の段階で判定するか",
    "deep_read": "深読みの段階で判定するか",
    "execution": "実行の段階で判定するか",
    "per_candidate": "実行の候補ごとに判定するか"
  },
  "補足": ["既定は Medium 相当（局面評価・深読み・実行）。値は設定値（#335）"]
}
*/
struct CheckPlan {
    bool evaluation{true};
    bool deep_read{true};
    bool execution{true};
    bool per_candidate{false};
};

/*
{
  "責務": { "check_plan_for": "判定の粒度から判定点の有無を求める" },
  "引数": { "granularity": "判定の粒度" },
  "戻り値": { "plan": "判定点の有無" }
}
*/
CheckPlan check_plan_for(CheckGranularity granularity);

/*
{
  "責務": { "checkpoint_count": "判定計画の固定の判定段階（局面評価・深読み・実行）の数を数える" },
  "引数": { "plan": "判定計画" },
  "戻り値": { "count": "有効な固定段階の数（0 から 3）。候補ごとの判定は含まない" }
}
*/
int checkpoint_count(const CheckPlan& plan);

/*
{
  "責務": { "granularity_name": "判定の粒度の名前（fine・medium・coarse）を返す" },
  "引数": { "granularity": "判定の粒度" },
  "戻り値": { "name": "粒度の名前" }
}
*/
std::string_view granularity_name(CheckGranularity granularity);

} // namespace kadoka::shogi::skill_check
