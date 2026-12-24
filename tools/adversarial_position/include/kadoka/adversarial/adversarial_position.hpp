#pragma once

#include <cstddef>
#include <map>
#include <span>
#include <string>
#include <vector>

namespace kadoka::adversarial {

/* {
  "責務": {"LossSample": "候補局面1回分の損失の観測値を表す"},
  "フィールド": {"position_id": "候補局面の識別子（空不可）", "loss": "損失（有限値）"}
} */
struct LossSample {
    std::string position_id;
    double loss = 0.0;
};

/* {
  "責務": {"CandidatePosition": "集計後の候補局面1件（識別子と平均損失）を表す"},
  "フィールド": {"position_id": "候補局面の識別子（空不可・一覧内で一意）", "loss": "平均損失（有限値）"}
} */
struct CandidatePosition {
    std::string position_id;
    double loss = 0.0;
};

/* {
  "責務": {"aggregate_losses": "同じ識別子の損失観測を平均し、候補局面の一覧にする"},
  "処理": ["各観測の識別子と損失を検査する", "識別子ごとに損失の合計と件数を集める", "識別子の昇順に平均を求める", "平均が有限か検査する"],
  "引数": {"samples": "損失の観測値の一覧（順不同可）"},
  "戻り値": {"candidates": "識別子の昇順に並んだ平均損失の一覧"},
  "副作用": {},
  "エラー": {"invalid_argument": "識別子が空、損失が非有限、または平均が非有限になる場合"},
  "補足": {"集計方法": "同じ局面の観測は算術平均で1つにする。合計の型や評価器の重みは後続の学習基盤で決める"}
} */
std::vector<CandidatePosition> aggregate_losses(std::span<const LossSample> samples);

/* {
  "責務": {"rank_candidates": "候補局面を損失の大きい順に並べる"},
  "処理": ["識別子・損失・識別子の一意性を検査する", "損失の降順に並べる", "同点は識別子の昇順にする"],
  "引数": {"candidates": "候補局面の一覧（識別子は一意）"},
  "戻り値": {"ranked": "損失の降順、同点は識別子の昇順に並んだ一覧"},
  "副作用": {},
  "エラー": {"invalid_argument": "識別子が空・重複、または損失が非有限の場合"}
} */
std::vector<CandidatePosition> rank_candidates(std::span<const CandidatePosition> candidates);

/* {
  "責務": {"select_top_k": "損失の大きい候補局面を上位k件選ぶ"},
  "処理": ["kが0より大きいか検査する", "rank_candidates で順位付けする", "先頭min(k, 件数)件を残す", "選んだ局面の一意性と有限性を検査する"],
  "引数": {"candidates": "候補局面の一覧（識別子は一意）", "k": "選ぶ件数（1以上）"},
  "戻り値": {"selected": "損失の降順、同点は識別子の昇順に並んだ上位k件（候補がk未満なら全件）"},
  "副作用": {},
  "エラー": {"invalid_argument": "kが0、候補の識別子が空・重複、または損失が非有限の場合"},
  "補足": {"k未満": "候補数がkより少ない場合は全件を返す。tools/move_selector の TopKSelector と同じ扱い"}
} */
std::vector<CandidatePosition> select_top_k(std::span<const CandidatePosition> candidates, std::size_t k);

/* {
  "責務": {"RelabelSource": "硬いデータへ入れる前の再評価（relabel）の評価元を表す"},
  "値": {"none": "再評価していない", "search": "探索による再評価", "strong_ensemble": "強いアンサンブルによる再評価"}
} */
enum class RelabelSource {
    none,
    search,
    strong_ensemble,
};

/* {
  "責務": {"GenerationVerdict": "生成局面1件の検証結果（到達可能性・合法性・妥当性・再評価の有無）を表す"},
  "フィールド": {
    "position_id": "生成局面の識別子（空不可）",
    "reachable": "ルール上到達可能か（検証器が判定した結果）",
    "legal": "合法な局面か（検証器が判定した結果）",
    "realistic": "妥当な局面か（検証器が判定した結果）",
    "relabel": "探索または強いアンサンブルによる再評価の評価元"
  },
  "補足": {"検証器": "各真偽値は呼び出し側が与える。合法性判定の実装は Core 側の依存で未実装"}
} */
struct GenerationVerdict {
    std::string position_id;
    bool reachable = false;
    bool legal = false;
    bool realistic = false;
    RelabelSource relabel = RelabelSource::none;
};

/* {
  "責務": {"AdmissionDecision": "硬いデータセットへの採用可否と、その理由を表す"},
  "フィールド": {"admitted": "採用するなら真", "reason": "判定理由（採用時は admitted、不採用時は最初に満たさなかった条件）"}
} */
struct AdmissionDecision {
    bool admitted = false;
    std::string reason;
};

/* {
  "責務": {"decide_hard_dataset_admission": "生成局面を硬いデータセットへ入れてよいかを、検証結果から判定する"},
  "処理": ["識別子が空でないか検査する", "到達可能・合法・妥当の順に真か確かめ、偽なら不採用の理由を返す", "再評価の評価元が none なら不採用の理由を返す", "すべて満たせば採用する"],
  "引数": {"verdict": "生成局面の検証結果"},
  "戻り値": {"decision": "採用可否と理由"},
  "副作用": {},
  "エラー": {"invalid_argument": "識別子が空の場合"},
  "補足": {"採用条件": "到達可能・合法・妥当の3つをすべて満たし、探索または強いアンサンブルで再評価済みであること。閾値は使わない"}
} */
AdmissionDecision decide_hard_dataset_admission(const GenerationVerdict& verdict);

/* {
  "責務": {"AdmissionSummary": "採用判定の結果を件数で集計した値を表す"},
  "フィールド": {
    "admitted": "採用した件数",
    "rejected": "不採用の件数",
    "rejected_by_reason": "不採用の理由ごとの件数（理由の文字列の昇順に並ぶ）"
  }
} */
struct AdmissionSummary {
    std::size_t admitted = 0;
    std::size_t rejected = 0;
    std::map<std::string, std::size_t> rejected_by_reason;
};

/* {
  "責務": {"summarize_admissions": "採用判定の結果の一覧を、採用件数と理由ごとの不採用件数に集計する"},
  "処理": ["各判定を順に見る", "採用なら採用件数を増やす", "不採用なら不採用件数と理由ごとの件数を増やす"],
  "引数": {"decisions": "採用判定の結果の一覧（順不同可）"},
  "戻り値": {"summary": "採用件数・不採用件数・理由ごとの不採用件数"},
  "副作用": {},
  "エラー": {},
  "補足": {"空の一覧": "判定が無い場合は全ての件数を0にした集計を返す。判定の順序は集計結果に影響しない"}
} */
AdmissionSummary summarize_admissions(std::span<const AdmissionDecision> decisions);

} // namespace kadoka::adversarial
