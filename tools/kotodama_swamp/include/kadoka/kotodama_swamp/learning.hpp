#pragma once

#include "kadoka/kotodama_swamp/decision.hpp"
#include "kadoka/kotodama_swamp/logic.hpp"

#include <cstdint>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <vector>

namespace kadoka::shogi::kotodama {

/*
{
  "責務": "Example: 学習例1件。局面・着手・良否・出典の種類を持つ",
  "フィールド": {
    "id": "例のID", "game_id": "対局系列のID(分割の単位)", "position_sfen": "局面", "move": "着手(USI)", "positive": "良い手なら true",
    "provenance": "teacher / outcome / counter_attack / independent_search。teacher は絶対正解ではなく弱い証拠として数える"
  }
}
*/
struct Example {
    std::string id;
    std::string game_id;
    std::string position_sfen;
    std::string move;
    bool positive{true};
    std::string provenance;
};

/*
{
  "責務": "PreparedExample: Core事実と導出事実から、着手の特徴(述語名と定数)を取り出した学習例",
  "フィールド": { "example": "元の例", "features": "着手に成り立つ特徴(例 is_capture, piece_moved(rook))" }
}
*/
struct PreparedExample {
    Example example;
    std::set<std::string> features;
};

/*
{
  "責務": "Evaluation: 規則の経験的な適用結果",
  "フィールド": { "target_covered": "規則が狙う側の例のうち適用された数", "counter_covered": "反対側の例に適用された数(反例)", "target_total": "狙う側の総数", "strong_target": "強い出典(teacher 以外)の適用数" }
}
*/
struct Evaluation {
    std::size_t target_covered{0};
    std::size_t counter_covered{0};
    std::size_t target_total{0};
    std::size_t strong_target{0};
};

/*
{
  "責務": "RuleRecord: 規則と、その由来・意味・適用範囲・検証・採否理由を保持する記録",
  "フィールド": {
    "rule": "規則AST", "meaning": "意味(日本語)", "scope": "適用範囲", "origin": "seed / ilp / specialize / exception / generalize / compose / priority",
    "parents": "親規則ID", "support_examples": "支持例ID", "counterexamples": "反例ID", "empirical_precision_percent": "経験的有効性(適合率%)",
    "logical_status": "論理的妥当性(unproven: 学習規則は証明されていない。proven は Core 定義の規則だけ)", "adopted": "採用したか", "decision_reason": "採否の理由", "version": "版",
    "helpers": "rule の全称量化を展開した補助規則（量化が無ければ空。Issue #445）"
  }
}
*/
struct RuleRecord {
    Rule rule;
    std::string meaning;
    std::string scope;
    std::string origin;
    std::vector<std::string> parents;
    std::vector<std::string> support_examples;
    std::vector<std::string> counterexamples;
    int empirical_precision_percent{0};
    std::string logical_status{"unproven"};
    bool adopted{false};
    std::string decision_reason;
    std::uint32_t version{1};
    std::vector<Rule> helpers{};
};

/*
{
  "責務": "rule_record_to_json: 規則記録をJSON文字列にする(規則は規則DSLの1行で保存し、状態と版もその行に含まれる)",
  "引数": { "record": "規則記録" },
  "戻り値": "rule_record_from_json で同じ内容に戻せるJSON文字列",
  "補足": "出力は1行のJSON。文字列は JSON の規則に従ってエスケープする。量化の補助規則がある時だけ helpers 配列を書く"
}
*/
[[nodiscard]] std::string rule_record_to_json(const RuleRecord& record);

/*
{
  "責務": "rule_record_from_json: JSON文字列から規則記録を復元する",
  "引数": { "text": "rule_record_to_json の出力" },
  "戻り値": "復元した規則記録",
  "エラー": "JSON が不正、必須キーが無い、規則DSLが不正な場合は std::invalid_argument"
}
*/
[[nodiscard]] RuleRecord rule_record_from_json(const std::string& text);

/*
{
  "責務": "save_rule_records: 規則記録を1行1件のJSONでファイルへ保存する（Issue #445）",
  "引数": { "path": "保存先", "records": "規則記録" },
  "副作用": "一時ファイルへ書いてから改名し、途中の状態を公開しない",
  "エラー": "書き込み・改名の失敗は std::runtime_error"
}
*/
void save_rule_records(const std::string& path, const std::vector<RuleRecord>& records);

/*
{
  "責務": "load_rule_records: save_rule_records の保存内容を読み戻す",
  "引数": { "path": "保存先" },
  "戻り値": "規則記録の列",
  "エラー": "開けなければ std::runtime_error、内容が不正なら std::invalid_argument"
}
*/
[[nodiscard]] std::vector<RuleRecord> load_rule_records(const std::string& path);

/*
{
  "責務": "bundle_from_records: 基の束へ採用済みの規則記録を加えた新しい版の束を作る",
  "引数": { "base": "基の束", "records": "規則記録（adopted のものだけ加える）", "version": "新しい版名" },
  "戻り値": "検証済みの束",
  "エラー": "規則IDの重複などは std::invalid_argument"
}
*/
[[nodiscard]] RuleBundle bundle_from_records(const RuleBundle& base, const std::vector<RuleRecord>& records,
                                             const std::string& version);

/*
{
  "責務": "LearnConfig: 規則学習の設定(いずれも設定で変えられる初期値)",
  "フィールド": { "max_body": "本体の長さ上限", "max_rules": "生成する規則数の上限", "min_support": "最小の支持例数", "min_strong_support": "最小の強い出典の支持例数", "precision_percent": "採用に必要な適合率", "base_priority": "学習規則の優先度", "id_prefix": "規則IDの接頭辞" }
}
*/
struct LearnConfig {
    std::size_t max_body{3};
    std::size_t max_rules{4};
    std::size_t min_support{2};
    std::size_t min_strong_support{1};
    int precision_percent{80};
    int base_priority{35};
    std::string id_prefix{"L"};
};

/*
{
  "責務": "CounterexampleKind: 反例の分類",
  "補足": "Logical は規則が適用され、独立した確かな根拠(Core事実・独立探索)で結論が誤りと示された場合。Empirical は敗局など確率的な証拠。NotApplicable は規則の適用条件に合わず反証にならない"
}
*/
enum class CounterexampleKind : std::uint8_t { Logical, Empirical, NotApplicable };

/*
{
  "責務": "prepare_example: 例から着手の特徴を取り出す",
  "処理": "局面のCore事実を抽出し、基礎規則束の導出(supports/opposes を除く)を加え、着手に成り立つ述語を特徴にする",
  "引数": { "example": "学習例", "base": "導出述語を与える規則束" },
  "戻り値": "特徴つきの例",
  "エラー": "着手が合法でなければ std::invalid_argument"
}
*/
[[nodiscard]] PreparedExample prepare_example(const Example& example, const RuleBundle& base);

/*
{
  "責務": "split_by_game: 例を対局系列単位で学習用と保留(holdout)用に分ける",
  "処理": "game_id のハッシュで割り当てる。同じ対局系列の例は必ず同じ側に入る",
  "引数": { "examples": "例", "holdout_percent": "保留へ回す割合(0-100)", "seed": "分割の種" },
  "戻り値": "first=学習用、second=保留用"
}
*/
[[nodiscard]] std::pair<std::vector<Example>, std::vector<Example>>
split_by_game(const std::vector<Example>& examples, int holdout_percent, std::uint64_t seed);

/*
{
  "責務": "evaluate_rule: 規則を例に適用し、経験的な結果を数える",
  "引数": { "rule": "規則(本体と例外を特徴で評価する)", "examples": "例" },
  "戻り値": "適用結果。supports の規則は positive 例が狙う側、opposes の規則は negative 例が狙う側"
}
*/
[[nodiscard]] Evaluation evaluate_rule(const Rule& rule, const std::vector<PreparedExample>& examples);

/*
{
  "責務": "specialize: 本体へ条件を足して規則を特殊化する",
  "引数": { "rule": "親規則", "literal": "足すリテラル(第1引数は M)", "new_id": "新しい規則ID" },
  "戻り値": "新しい規則(版は親+1)"
}
*/
[[nodiscard]] Rule specialize(const Rule& rule, const Literal& literal, const std::string& new_id);

/*
{
  "責務": "add_exception: 例外(連言)を足す",
  "引数": { "rule": "親規則", "exception": "例外の連言", "new_id": "新しい規則ID" },
  "戻り値": "新しい規則(版は親+1)"
}
*/
[[nodiscard]] Rule add_exception(const Rule& rule, const std::vector<Literal>& exception, const std::string& new_id);

/*
{
  "責務": "generalize: 本体の条件を1つ外して規則を一般化する",
  "引数": { "rule": "親規則", "drop_index": "外す本体の添字", "new_id": "新しい規則ID" },
  "戻り値": "新しい規則。正リテラルが無くなる場合は std::invalid_argument",
  "エラー": "添字が範囲外、または外すと正リテラルが無くなる場合は std::invalid_argument"
}
*/
[[nodiscard]] Rule generalize(const Rule& rule, std::size_t drop_index, const std::string& new_id);

/*
{
  "責務": "compose: 2つの規則(同じ極性)の本体を連言で合成する",
  "引数": { "first": "規則1", "second": "規則2(変数 M だけを共有する)", "new_id": "新しい規則ID" },
  "戻り値": "合成した規則(優先度は小さい方、確かさは弱い方)",
  "エラー": "頭部の述語が違えば std::invalid_argument"
}
*/
[[nodiscard]] Rule compose(const Rule& first, const Rule& second, const std::string& new_id);

/*
{
  "責務": "change_priority: 優先関係を変えた規則を作る",
  "引数": { "rule": "親規則", "priority": "新しい優先度", "new_id": "新しい規則ID" },
  "戻り値": "新しい規則(版は親+1)"
}
*/
[[nodiscard]] Rule change_priority(const Rule& rule, int priority, const std::string& new_id);

/*
{
  "責務": "learn_rules: 学習例から支持規則と反対規則を帰納し、反例誘導で例外追加・一般化を行う",
  "処理": "本体を貪欲に特殊化して適合率を上げ、残る反例には例外を足し、適合率を保てる条件は外す。採用条件を満たさない規則も不採用の理由つきで記録する",
  "引数": { "examples": "学習用の例(保留を含めない)", "config": "設定" },
  "戻り値": "規則記録の列(採用・不採用の両方)"
}
*/
[[nodiscard]] std::vector<RuleRecord> learn_rules(const std::vector<PreparedExample>& examples,
                                                  const LearnConfig& config);

/*
{
  "責務": "classify_counterexample: 反例が規則の論理的反証になるかを、適用条件と照合して分類する",
  "処理": "規則の本体と例外が反例に適用されない時は NotApplicable。適用され、出典が independent_search か core_exact なら Logical、それ以外(敗局など)は Empirical",
  "引数": { "rule": "規則", "example": "反例(出典の種類で分類する)" },
  "戻り値": "分類"
}
*/
[[nodiscard]] CounterexampleKind classify_counterexample(const Rule& rule, const PreparedExample& example);

/*
{
  "責務": "propose_repairs: 反例に対する修復候補(特殊化・例外追加・優先度変更)を作る",
  "引数": { "rule": "規則", "counterexamples": "反例", "positives": "規則が守るべき正例", "id_prefix": "新しい規則IDの接頭辞" },
  "戻り値": "修復候補。正例の適用を失わず反例の適用を減らすものだけ"
}
*/
[[nodiscard]] std::vector<Rule> propose_repairs(const Rule& rule, const std::vector<PreparedExample>& counterexamples,
                                                const std::vector<PreparedExample>& positives,
                                                const std::string& id_prefix);

/*
{
  "責務": "repair_size: 修復の大きさ(本体・例外のリテラル数の差と優先度変更の有無)を数える",
  "引数": { "before": "修復前", "after": "修復後" },
  "戻り値": "大きさ。棋力とは独立に評価する"
}
*/
[[nodiscard]] std::size_t repair_size(const Rule& before, const Rule& after);

/*
{
  "責務": "RuleStore: 規則束の版を保持し、atomic に公開し、旧版を再現用に残す",
  "フィールド": { "bundles_": "版名から束への対応", "current_": "現在の版" },
  "補足": "公開は検証後に shared_ptr を差し替える。対局は取得した shared_ptr を固定して使うので、公開の途中状態は見えない"
}
*/
class RuleStore {
  public:
    /*
    {
      "責務": "publish: 検証済みの規則束を新しい現行版として公開する",
      "引数": { "bundle": "規則束(版名が既存と重複しない)" },
      "エラー": "検証失敗か版名の重複は std::invalid_argument。失敗時は現行版を変えない"
    }
    */
    void publish(RuleBundle bundle);

    /*
    {
      "責務": "current: 現行版の束を得る(対局中はこの値を固定する)",
      "戻り値": "現行版。未公開なら nullptr"
    }
    */
    [[nodiscard]] std::shared_ptr<const RuleBundle> current() const;

    /*
    {
      "責務": "get: 版名から束を得る(旧版の trace の再現に使う)",
      "引数": { "version": "版名" },
      "戻り値": "束。無ければ nullptr"
    }
    */
    [[nodiscard]] std::shared_ptr<const RuleBundle> get(const std::string& version) const;

    /*
    {
      "責務": "versions: 公開済みの版名を公開順に返す",
      "戻り値": "版名の列"
    }
    */
    [[nodiscard]] std::vector<std::string> versions() const;

    /*
    {
      "責務": "quarantine: 現行版の1規則（量化の補助規則を含む）を隔離した新版を atomic に公開する",
      "引数": { "rule_id": "隔離する規則", "version": "新しい版名" },
      "エラー": "未公開・規則なし・版名の重複は std::invalid_argument。失敗時は現行版を変えない"
    }
    */
    void quarantine(const std::string& rule_id, const std::string& version);

  private:
    mutable std::mutex mutex_;
    std::map<std::string, std::shared_ptr<const RuleBundle>> bundles_;
    std::vector<std::string> order_;
};

/*
{
  "責務": "PropagationReport: 規則の撤回が結論へ及ぼす影響",
  "フィールド": { "invalidated": "代替の根拠が無く無効になる事実", "retained": "代替導出が残り有効なままの事実", "newly_derived": "撤回で否定・例外が変わり新しく成立する事実" }
}
*/
struct PropagationReport {
    std::vector<std::string> invalidated;
    std::vector<std::string> retained;
    std::vector<std::string> newly_derived;
};

/*
{
  "責務": "propagate_retraction: 規則を撤回した時に、導出DAGの影響範囲だけを逆引きして無効化する",
  "処理": "Core事実から最小不動点で有効な事実を再計算する。循環した導出は自己支持にならず、代替導出が残る事実は有効のまま。trace の規則全文に対象があれば再推論し、否定を介して消える事実と新しく成立する事実も反映する",
  "引数": { "trace": "導出を持つ trace", "rule_id": "撤回する規則" },
  "戻り値": "無効になる事実と代替で残る事実"
}
*/
[[nodiscard]] PropagationReport propagate_retraction(const DecisionTrace& trace, const std::string& rule_id);

} // namespace kadoka::shogi::kotodama
