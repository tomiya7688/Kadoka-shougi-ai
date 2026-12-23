#pragma once

#include <cstddef>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace kadoka::algorithm_discovery {

/* {
  "責務": "RuleFamily: 候補の学習則・探索則が差し替える対象の種類を表す（Issue #237）",
  "値": ["RegretUpdate: regret更新則", "CandidateWeighting: 候補手の重み付け", "ConfidenceCombination: 信頼度の結合", "TimeAllocation: 時間配分", "DatasetSampling: Dataset抽出の重み"],
  "補足": "manifestへは family_name の英字名で書く"
} */
enum class RuleFamily {
    RegretUpdate,
    CandidateWeighting,
    ConfidenceCombination,
    TimeAllocation,
    DatasetSampling,
};

/* {
  "責務": "family_name: 種類を manifest 用の安定した英字名に変換する",
  "処理": ["1: 種類に対応する固定の英字名を返す"],
  "引数": {"family": "変換する種類"},
  "戻り値": "英字名（regret_update など）",
  "エラー": "なし"
} */
std::string_view family_name(RuleFamily family);

/* {
  "責務": "RuleParameter: 候補の学習則の1つの数値パラメータを表す",
  "フィールド": {"name": "パラメータ名（候補内で一意・空でない）", "value": "値（有限値）"}
} */
struct RuleParameter {
    std::string name;
    double value = 0.0;
};

/* {
  "責務": "RuleCandidate: 1つの候補の学習則・探索則を、種類と数値パラメータの組として表す",
  "フィールド": {"id": "候補の識別子（空でない）", "family": "差し替える対象の種類", "parameters": "パラメータの一覧（名前は一意）"}
} */
struct RuleCandidate {
    std::string id;
    RuleFamily family = RuleFamily::RegretUpdate;
    std::vector<RuleParameter> parameters;
};

/* {
  "責務": "validate_candidate: 候補の識別子・パラメータ名・値が有効か確認する",
  "処理": ["1: 識別子が空でないか検査する", "2: パラメータ名が空でなく重複しないか検査する", "3: 値が有限か検査する"],
  "引数": {"candidate": "検査する候補"},
  "戻り値": "なし",
  "エラー": "不正なら invalid_argument"
} */
void validate_candidate(const RuleCandidate& candidate);

/* {
  "責務": "SearchAxis: 探索空間の1軸（パラメータ名と取り得る離散値）を表す",
  "フィールド": {"name": "パラメータ名（空間内で一意・空でない）", "choices": "取り得る値（空でなく、すべて有限）"}
} */
struct SearchAxis {
    std::string name;
    std::vector<double> choices;
};

/* {
  "責務": "RuleSearchSpace: 候補の学習則を列挙するための離散の探索空間を表す",
  "フィールド": {"id_prefix": "候補識別子の接頭辞（空でない）", "family": "候補の種類", "axes": "軸の一覧（空でない。先頭の軸が最も遅く変わる）"}
} */
struct RuleSearchSpace {
    std::string id_prefix;
    RuleFamily family = RuleFamily::RegretUpdate;
    std::vector<SearchAxis> axes;
};

/* {
  "責務": "EnumerationResult: 探索空間の列挙結果と打ち切りの有無を表す",
  "フィールド": {"candidates": "先頭から最大 max_count 件の候補（決定的な順番）", "total": "格子全体の候補数", "truncated": "total が max_count を超えて打ち切ったか"}
} */
struct EnumerationResult {
    std::vector<RuleCandidate> candidates;
    std::size_t total = 0;
    bool truncated = false;
};

/* {
  "責務": "validate_space: 探索空間の接頭辞・軸名・取り得る値が有効か確認する",
  "処理": ["1: 接頭辞と軸の一覧が空でないか検査する", "2: 軸名が空でなく重複しないか検査する", "3: 各軸の値が空でなく有限か検査する"],
  "引数": {"space": "検査する探索空間"},
  "戻り値": "なし",
  "エラー": "不正なら invalid_argument"
} */
void validate_space(const RuleSearchSpace& space);

/* {
  "責務": "enumerate_candidates: 探索空間の候補を決定的な順番で列挙し、上限件数で打ち切る",
  "処理": ["1: 空間を検証する", "2: 格子の総数を求め、オーバーフローしたら拒否する", "3: 混合基数で先頭から最大 max_count 件を作る（最後の軸が最も速く変わる）", "4: 候補識別子を接頭辞と連番で付ける"],
  "引数": {"space": "探索空間", "max_count": "列挙する最大件数（0なら候補は作らない）"},
  "戻り値": "列挙結果（候補・総数・打ち切りの有無）",
  "エラー": "空間が不正なら invalid_argument、総数が size_t を超えるなら length_error"
} */
EnumerationResult enumerate_candidates(const RuleSearchSpace& space, std::size_t max_count);

/* {
  "責務": "HeldoutScore: 1候補を held-out 対局で評価した結果（対局ごとの得点）を表す",
  "フィールド": {"rule_id": "評価した候補の識別子", "game_scores": "対局ごとの得点（0以上1以下の有限値。勝ち1・引き分け0.5・負け0 の規約に従う）"}
} */
struct HeldoutScore {
    std::string rule_id;
    std::vector<double> game_scores;
};

/* {
  "責務": "PromotionPolicy: 候補を採用するための比較規則（held-out の識別・最少対局数・最小の差）を表す",
  "フィールド": {"heldout_set_id": "held-out 対局集合の識別子（空でない。学習に使った対局を含まないことを呼び出し側が保証する）", "min_games": "採用に必要な最少対局数（1以上）", "min_margin": "基準との平均得点の差の下限（有限値）"}
} */
struct PromotionPolicy {
    std::string heldout_set_id;
    std::size_t min_games = 1;
    double min_margin = 0.0;
};

/* {
  "責務": "JudgedCandidate: 候補1件を比較規則で判定した結果を表す",
  "フィールド": {"rule_id": "候補の識別子", "games": "対局数", "mean": "平均得点", "margin": "基準との平均得点の差（候補 - 基準）", "promoted": "採用規則を満たしたか"}
} */
struct JudgedCandidate {
    std::string rule_id;
    std::size_t games = 0;
    double mean = 0.0;
    double margin = 0.0;
    bool promoted = false;
};

/* {
  "責務": "mean_score: held-out 評価の対局得点の平均を求める",
  "処理": ["1: 対局が1件以上あるか確認する", "2: 各得点が0以上1以下の有限値か確認する", "3: 平均を求める"],
  "引数": {"score": "評価結果"},
  "戻り値": "平均得点（0以上1以下）",
  "エラー": "対局が無い、または得点が範囲外なら invalid_argument"
} */
double mean_score(const HeldoutScore& score);

/* {
  "責務": "judge_candidate: 候補の held-out 評価を基準の平均と比べ、採用規則を満たすか判定する",
  "処理": ["1: held-out 集合の識別子が空でないか確認する", "2: 候補の平均を求める", "3: 対局数が min_games 以上で、平均の差が min_margin 以上なら採用する"],
  "引数": {"candidate": "候補の held-out 評価", "baseline_mean": "基準（現行の規則）の平均得点", "policy": "比較規則"},
  "戻り値": "判定結果",
  "エラー": "識別子が空、規則が不正、または得点が範囲外なら invalid_argument"
} */
JudgedCandidate judge_candidate(const HeldoutScore& candidate, double baseline_mean, const PromotionPolicy& policy);

/* {
  "責務": "select_promoted: 採用された候補の中から、差が最大のものを選ぶ",
  "処理": ["1: 採用されていない候補を除く", "2: 差が大きい順に比べ、同じ差は一覧の先頭を選ぶ"],
  "引数": {"judged": "判定結果の一覧"},
  "戻り値": "選ばれた候補の一覧上の位置。採用が無ければ nullopt",
  "エラー": "なし"
} */
std::optional<std::size_t> select_promoted(std::span<const JudgedCandidate> judged);

/* {
  "責務": "CandidateEvaluator: 候補の学習則を held-out 対局で評価する差し替え可能な口（実装は学習の実行・Core局面への接続が担う）",
  "処理": ["派生クラスが候補を学習・対局し、held-out の得点を返す"],
  "引数": {},
  "戻り値": {},
  "補足": "この層は学習を実行しない。派生クラスが rule_id を候補の id と一致させること"
} */
class CandidateEvaluator {
  public:
    CandidateEvaluator() = default;
    CandidateEvaluator(const CandidateEvaluator&) = delete;
    CandidateEvaluator& operator=(const CandidateEvaluator&) = delete;
    CandidateEvaluator(CandidateEvaluator&&) = delete;
    CandidateEvaluator& operator=(CandidateEvaluator&&) = delete;
    virtual ~CandidateEvaluator() = default;

    /* {
      "責務": "evaluate_heldout: 候補を学習し、held-out 対局での得点を返す",
      "処理": ["派生クラスが候補ごとに学習と held-out 対局を行う"],
      "引数": {"candidate": "評価する候補"},
      "戻り値": "held-out 評価の結果（rule_id は候補の id と一致すること）",
      "エラー": "派生クラスの定義による"
    } */
    virtual HeldoutScore evaluate_heldout(const RuleCandidate& candidate) const = 0;
};

/* {
  "責務": "DiscoveryReport: 探索1回分の列挙・判定・採用候補の結果を表す",
  "フィールド": {"total": "格子全体の候補数", "truncated": "上限で打ち切ったか", "judged": "列挙した順の判定結果", "best_index": "採用候補のjudged上の位置（無ければnullopt）"}
} */
struct DiscoveryReport {
    std::size_t total = 0;
    bool truncated = false;
    std::vector<JudgedCandidate> judged;
    std::optional<std::size_t> best_index;
};

/* {
  "責務": "run_discovery: 候補の列挙・held-out 評価・比較規則による判定・採用候補の選択を1回の探索として実行する",
  "処理": ["1: 基準の平均得点を求める", "2: 空間から最大 max_count 件の候補を列挙する", "3: 各候補を評価器で評価し、識別子が一致するか確認する", "4: 比較規則で判定する", "5: 採用候補の中から最良の1件を選ぶ"],
  "引数": {"space": "探索空間", "max_count": "列挙する最大件数", "baseline": "基準の held-out 評価", "policy": "比較規則", "evaluator": "候補の評価器"},
  "戻り値": "探索の結果",
  "エラー": "入力が不正、または評価器の rule_id が候補と一致しなければ invalid_argument"
} */
DiscoveryReport run_discovery(const RuleSearchSpace& space, std::size_t max_count, const HeldoutScore& baseline,
                              const PromotionPolicy& policy, const CandidateEvaluator& evaluator);

/* {
  "責務": "render_manifest: 採用または不採用の候補を、可読な1行のJSON形式の manifest にする",
  "処理": ["1: 候補と判定の識別子が一致するか確認する", "2: 種類・パラメータ・held-out 集合・判定結果を固定の順で書く", "3: 文字列を JSON として必要な分だけ escape する"],
  "引数": {"candidate": "候補", "judged": "判定結果", "heldout_set_id": "held-out 集合の識別子"},
  "戻り値": "manifest の JSON 文字列",
  "エラー": "識別子が一致しなければ invalid_argument"
} */
std::string render_manifest(const RuleCandidate& candidate, const JudgedCandidate& judged,
                            std::string_view heldout_set_id);

} // namespace kadoka::algorithm_discovery
