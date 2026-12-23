#pragma once

/*
{
  "責務": "学習則・探索則のルールを有限の探索空間として定義し、注入された対局評価器で訓練ゲームを探索して、held-out ゲームで検証した結果だけを可読な manifest に保存する（Issue #237）",
  "依存": ["kadoka_shogi_json（manifest の読み戻し）", "kadoka_dataset_splitter は呼び出し側がゲームの分割に使う"],
  "補足": [
    "CFR 本体の評価器は本モジュールに含めない（依存先の CFR 実装が未実装のため、GameEvaluator として外から渡す）",
    "探索は訓練ゲームだけで行い、held-out ゲームは最後の採否判定でだけ使う"
  ]
}
*/

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <random>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace kadoka::auto_cfr {

/* 保存形式（manifest）のバージョン。形式を変えたら上げる。 */
inline constexpr std::uint32_t kManifestSchemaVersion = 1;

/* 探索空間の項目数（ルールの種類ごとに1項目）。 */
inline constexpr std::size_t kFieldCount = 5;

/* {
  "責務": { "RegretUpdateRule": "後悔の更新則の候補を表す" },
  "フィールド": {
    "vanilla": "後悔を符号つきのまま累積する（標準の後悔マッチング）",
    "cfr_plus": "後悔を0未満に切り上げて累積する（CFR+）",
    "discounted": "過去の後悔を減衰させてから累積する（割引付き CFR）"
  }
} */
enum class RegretUpdateRule : std::uint8_t { vanilla = 0, cfr_plus = 1, discounted = 2 };

/* {
  "責務": { "CandidateWeighting": "候補手の重み付けの候補を表す" },
  "フィールド": {
    "uniform": "全候補を同じ重みにする",
    "visit_count": "訪問回数で重み付けする",
    "prior": "事前確率で重み付けする"
  }
} */
enum class CandidateWeighting : std::uint8_t { uniform = 0, visit_count = 1, prior = 2 };

/* {
  "責務": { "ConfidenceCombination": "複数の信頼度を1つにまとめる方式の候補を表す" },
  "フィールド": {
    "mean": "算術平均",
    "minimum": "最小値（最も慎重な値）",
    "geometric_mean": "幾何平均"
  }
} */
enum class ConfidenceCombination : std::uint8_t { mean = 0, minimum = 1, geometric_mean = 2 };

/* {
  "責務": { "TimeAllocation": "持ち時間の配分ヒューリスティックの候補を表す" },
  "フィールド": {
    "fixed_budget": "1手あたりの時間を一定にする",
    "uncertainty_weighted": "不確かさが大きい手に時間を多く配る"
  }
} */
enum class TimeAllocation : std::uint8_t { fixed_budget = 0, uncertainty_weighted = 1 };

/* {
  "責務": { "Field": "探索空間の項目（ルールの種類）を表す。探索の変更と経験の記録の単位" },
  "フィールド": {
    "regret_update_rule": "後悔の更新則",
    "candidate_weighting": "候補手の重み付け",
    "confidence_combination": "信頼度の結合方式",
    "time_allocation": "持ち時間の配分",
    "dataset_sampling_weight": "データのサンプリング重み（倍率）"
  }
} */
enum class Field : std::uint8_t {
    regret_update_rule = 0,
    candidate_weighting = 1,
    confidence_combination = 2,
    time_allocation = 3,
    dataset_sampling_weight = 4,
};

/* データのサンプリング重みの候補。既定の1.0（一様）を中心に、4分の1倍から4倍までの有限の格子。 */
inline constexpr std::array<double, 5> kSamplingWeightOptions{0.25, 0.5, 1.0, 2.0, 4.0};

/* {
  "責務": { "RuleSet": "5項目の学習則・探索則の1組を保持する。既定値は既存の標準の規則（一様・標準の後悔更新・平均）" },
  "フィールド": {
    "regret_update_rule": "後悔の更新則（既定 vanilla）",
    "candidate_weighting": "候補手の重み付け（既定 uniform）",
    "confidence_combination": "信頼度の結合（既定 mean）",
    "time_allocation": "持ち時間の配分（既定 fixed_budget）",
    "dataset_sampling_weight": "サンプリング重み（既定 1.0。kSamplingWeightOptions の値であること）"
  },
  "補足": ["既定値は探索の出発点であり、既存の標準の規則をそのまま表す。調整の効果は held-out の比較で判定する"]
} */
struct RuleSet {
    RegretUpdateRule regret_update_rule = RegretUpdateRule::vanilla;
    CandidateWeighting candidate_weighting = CandidateWeighting::uniform;
    ConfidenceCombination confidence_combination = ConfidenceCombination::mean;
    TimeAllocation time_allocation = TimeAllocation::fixed_budget;
    double dataset_sampling_weight = 1.0;

    friend bool operator==(const RuleSet& lhs, const RuleSet& rhs) = default;
};

/* {
  "責務": { "option_count": "項目の候補数を返す" },
  "引数": { "field": "探索空間の項目" },
  "戻り値": { "count": "候補数（後悔更新・重み付け・結合は3、配分は2、サンプリング重みは5）" }
} */
std::size_t option_count(Field field);

/* {
  "責務": { "option_name": "項目の候補を保存形式の名前にする" },
  "処理": ["候補の番号に対応する名前を返す", "サンプリング重みは数値の最短表記にする"],
  "引数": { "field": "探索空間の項目", "index": "候補の番号（0以上 option_count 未満）" },
  "戻り値": { "name": "保存形式の名前" },
  "エラー": { "std::invalid_argument": "候補の番号が範囲外" }
} */
std::string option_name(Field field, std::size_t index);

/* {
  "責務": { "field_name": "項目の保存形式の名前を返す" },
  "引数": { "field": "探索空間の項目" },
  "戻り値": { "name": "例: regret_update_rule" }
} */
std::string field_name(Field field);

/* {
  "責務": { "parse_field": "保存形式の名前から項目を得る" },
  "引数": { "name": "field_name が返す名前" },
  "戻り値": { "field": "探索空間の項目" },
  "エラー": { "std::invalid_argument": "未知の名前" }
} */
Field parse_field(std::string_view name);

/* {
  "責務": { "option_index": "ルールの項目の候補番号を返す" },
  "処理": ["列挙値は列挙の値を、サンプリング重みは格子での位置を返す"],
  "引数": { "rule": "ルール", "field": "探索空間の項目" },
  "戻り値": { "index": "候補番号" },
  "エラー": { "std::invalid_argument": "サンプリング重みが格子の値でない" }
} */
std::size_t option_index(const RuleSet& rule, Field field);

/* {
  "責務": { "with_option": "ルールの1項目を別の候補に置き換えた新しいルールを作る" },
  "引数": { "rule": "元のルール", "field": "置き換える項目", "index": "新しい候補番号" },
  "戻り値": { "rule": "置き換えた後のルール（元は変えない）" },
  "エラー": { "std::invalid_argument": "候補番号が範囲外" }
} */
RuleSet with_option(const RuleSet& rule, Field field, std::size_t index);

/* {
  "責務": { "validate_rule_set": "ルールが探索空間の中にあるかを検査する" },
  "処理": ["サンプリング重みが格子の値と一致するかを検査する"],
  "引数": { "rule": "検査するルール" },
  "戻り値": {},
  "エラー": { "std::invalid_argument": "格子の外の値" }
} */
void validate_rule_set(const RuleSet& rule);

/* {
  "責務": { "GameEvaluator": "ルールを指定したゲーム群で評価し、平均の勝率を返す関数（対局の実行は呼び出し側の責務）" },
  "引数": {
    "rule": "評価するルール",
    "game_ids": "評価に使うゲームの識別子"
  },
  "戻り値": { "score": "平均の勝率。0以上1以下の有限値であること" }
} */
using GameEvaluator = std::function<double(const RuleSet& rule, std::span<const std::string> game_ids)>;

/* {
  "責務": { "SearchConfig": "探索の設定。同じ設定と同じ評価なら同じ結果になる" },
  "フィールド": {
    "seed": "乱数の初期値",
    "rounds": "探索の世代数（0以上）",
    "candidates_per_round": "1世代あたりの候補数（1以上）。各候補は現在のルールから1項目だけ変える",
    "min_gain": "held-out での改善の下限。候補の改善がこれを超えた時だけ採用する（既定 0.0 で、厳密に上回ること）"
  },
  "補足": [
    "既定の rounds 10 と candidates_per_round 8 は、探索空間 270 組の一部だけを評価する予算。対局コストに合わせて設定で変える",
    "既定の min_gain 0.0 は、評価の揺らぎ（分散）をまだ測っていないための安全側の値"
  ]
} */
struct SearchConfig {
    std::uint64_t seed = 1;
    std::size_t rounds = 10;
    std::size_t candidates_per_round = 8;
    double min_gain = 0.0;
};

/* {
  "責務": { "Adoption": "探索で採用された1回の改善を記録する（経験の記録）" },
  "フィールド": {
    "round": "採用された世代（0始まり）",
    "field": "変えた項目",
    "training_score": "訓練ゲームでの採用時の評価値"
  }
} */
struct Adoption {
    std::size_t round = 0;
    Field field = Field::regret_update_rule;
    double training_score = 0.0;
};

/* {
  "責務": { "RuleManifest": "探索の結果と採否の根拠を、読める形で保存するための記録" },
  "フィールド": {
    "schema_version": "保存形式のバージョン",
    "config": "探索の設定",
    "training_game_count": "訓練ゲームの数",
    "held_out_game_ids": "held-out ゲームの識別子（整列済み）",
    "candidate": "探索の最終ルール",
    "accepted": "held-out の比較で採用されたか。偽なら既定のルールを使う",
    "training_score": "候補の訓練ゲームでの評価値",
    "baseline_held_out_score": "既定のルールの held-out での評価値",
    "candidate_held_out_score": "候補の held-out での評価値",
    "evaluations": "訓練ゲームで行った評価の回数（キャッシュ後）",
    "adoptions": "採用された改善の列（経験の記録）"
  }
} */
struct RuleManifest {
    std::uint32_t schema_version = kManifestSchemaVersion;
    SearchConfig config{};
    std::size_t training_game_count = 0;
    std::vector<std::string> held_out_game_ids{};
    RuleSet candidate{};
    bool accepted = false;
    double training_score = 0.0;
    double baseline_held_out_score = 0.0;
    double candidate_held_out_score = 0.0;
    std::size_t evaluations = 0;
    std::vector<Adoption> adoptions{};
};

/* {
  "責務": { "propose_candidate": "現在のルールから1項目だけ変えた候補を、過去の採用回数に応じた確率で作る（経験による調整）" },
  "処理": [
    "項目ごとの重みを 1 + 過去の採用回数 とし、重みに比例して項目を選ぶ",
    "選んだ項目の候補から、現在の候補と異なるものを一様に選ぶ"
  ],
  "引数": {
    "base": "現在のルール",
    "adoption_counts": "項目ごとの過去の採用回数",
    "rng": "乱数生成器（状態が進む）"
  },
  "戻り値": { "rule": "現在のルールから1項目だけ異なる候補" },
  "副作用": { "乱数": "rng の状態が進む" }
} */
RuleSet propose_candidate(const RuleSet& base, const std::array<std::size_t, kFieldCount>& adoption_counts,
                          std::mt19937_64& rng);

/* {
  "責務": { "run_meta_search": "訓練ゲームで候補を探索し、held-out ゲームで検証した結果を manifest として返す" },
  "処理": [
    "設定・ゲームの空・訓練と held-out の重なりを検査する",
    "既定のルールを訓練ゲームで評価して出発点にする",
    "各世代で候補を作って訓練ゲームで評価し、最も良い候補が現在より良ければ採用して採用回数を増やす",
    "最後に既定のルールと採用候補を held-out ゲームで評価し、改善が min_gain を超えた時だけ採用する"
  ],
  "引数": {
    "config": "探索の設定",
    "training_games": "探索に使う訓練ゲームの識別子",
    "held_out_games": "採否の検証にだけ使う held-out ゲームの識別子",
    "evaluate": "ゲーム評価器"
  },
  "戻り値": { "manifest": "探索の結果と採否の根拠" },
  "副作用": { "評価器": "評価器を呼び出す（対局の実行を伴う）" },
  "エラー": {
    "std::invalid_argument": "訓練または held-out が空、両者に同じ識別子がある、設定が不正",
    "std::runtime_error": "評価器が範囲外または有限でない値を返した"
  }
} */
RuleManifest run_meta_search(const SearchConfig& config, std::span<const std::string> training_games,
                             std::span<const std::string> held_out_games, const GameEvaluator& evaluate);

/* {
  "責務": { "active_rule": "manifest の採否に従って、実際に使うルールを返す" },
  "引数": { "manifest": "探索の結果" },
  "戻り値": { "rule": "採用されていれば candidate、そうでなければ既定のルール" }
} */
RuleSet active_rule(const RuleManifest& manifest);

/* {
  "責務": { "to_manifest_json": "manifest を読みやすい JSON 文字列にする" },
  "処理": ["各項目を名前で書く", "文字列は JSON として安全にエスケープする", "UTF-8 として不正な識別子は拒否する"],
  "引数": { "manifest": "保存する記録" },
  "戻り値": { "json": "インデントした JSON 文字列" },
  "副作用": { "なし": "外部状態を使わない" },
  "エラー": { "std::invalid_argument": "識別子が UTF-8 として不正" }
} */
std::string to_manifest_json(const RuleManifest& manifest);

/* {
  "責務": { "from_manifest_json": "to_manifest_json の出力を読み戻す" },
  "処理": ["JSON として解析する", "保存形式のバージョンを検査する", "名前を探索空間の候補に戻す"],
  "引数": { "text": "manifest の JSON 文字列" },
  "戻り値": { "manifest": "読み戻した記録" },
  "エラー": { "std::runtime_error": "JSON・バージョン・名前・型のいずれかが不正" }
} */
RuleManifest from_manifest_json(std::string_view text);

} /* namespace kadoka::auto_cfr */
