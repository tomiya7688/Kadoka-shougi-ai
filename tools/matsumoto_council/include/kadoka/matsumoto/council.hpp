#pragma once

/*
{
  "責務": "松本陽菜生徒会長（#419）の非対称な異議申立て手続き（EvaluationReport・型付き Objection・Objection Judge・RecheckMask・反論1回と審議期限つき再評価）を、評価器に依存しない純粋な型と関数で提供する",
  "依存": [
    "標準ライブラリのみ（強い評価器・探索・Engine へは依存しない。再評価は呼び出し側が渡す関数で行う）"
  ],
  "補足": "Critic（異議側）は評価値を決めない。Objection には評価値の欄が無く、差戻し後の値は必ず再評価関数が返す。"
}
*/

#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <set>
#include <string>
#include <tuple>
#include <vector>

namespace kadoka::matsumoto {

/*
{
  "責務": "EvalComponent: 評価を分解した成分の種類を表す。RecheckMask のビット位置と対応する",
  "値": [
    "Material: 駒得・駒損", "KingSafety: 玉の安全度", "Mobility: 利き・移動余地", "Activity: 駒の活動",
    "Control: 要所の支配", "Structure: 駒組み・歩の形", "Promotion: 成り・成り込みの脅威", "Tempo: 手番・手数の価値"
  ]
}
*/
enum class EvalComponent : std::uint8_t {
    Material = 0,
    KingSafety = 1,
    Mobility = 2,
    Activity = 3,
    Control = 4,
    Structure = 5,
    Promotion = 6,
    Tempo = 7,
};

/*
{
  "責務": "ObjectionType: 異議の型。#419 の「3〜5種から開始」に従い、最初は4種だけを使う",
  "値": [
    "Overvalued: その成分を高く評価しすぎている", "Undervalued: その成分を軽く見すぎている",
    "DoubleCount: 同じ利点を二重に加点している", "Counterexample: 反例となる分岐（反例PV）で評価と矛盾する"
  ]
}
*/
enum class ObjectionType : std::uint8_t {
    Overvalued = 0,
    Undervalued = 1,
    DoubleCount = 2,
    Counterexample = 3,
};

/*
{
  "責務": "JudgeResult: Objection Judge が異議に下す判定の種類",
  "値": [
    "AcceptObjection: 成立し再評価へ回す", "RejectObjection: 根拠や重大度が足りず元の評価を維持する",
    "RequestMoreEvidence: 根拠が無く、追加の検証を要する", "MergeDuplicate: 既出の異議と同じため統合する",
    "DeferDeadline: 計算量の審議期限が尽きていて再評価できないため、判定せず次回へ回す（#419）"
  ]
}
*/
enum class JudgeResult : std::uint8_t {
    AcceptObjection = 0,
    RejectObjection = 1,
    RequestMoreEvidence = 2,
    MergeDuplicate = 3,
    DeferDeadline = 4,
};

/*
{
  "責務": "StopReason: 審議が終わった理由",
  "値": [
    "NoAcceptedObjection: 成立した異議が無い（または前の周回から新しい異議が無い）",
    "MaxRounds: 反論・再評価の周回上限に達した", "Deadline: 計算量の審議期限に達した"
  ]
}
*/
enum class StopReason : std::uint8_t {
    NoAcceptedObjection = 0,
    MaxRounds = 1,
    Deadline = 2,
};

/*
{
  "責務": "RecheckMask: 再評価が必要な成分をビットで保持する。成分 c のビットは 1 << c",
  "フィールド": {
    "bits": "成分ごとの再評価フラグ（下位8ビットを使う）"
  }
}
*/
struct RecheckMask {
    std::uint32_t bits = 0;
};

/*
{
  "責務": "CandidateScore: 候補手1つと、その評価値を保持する",
  "フィールド": {
    "move": "候補手（USI 形式の文字列。空は不可）",
    "score": "評価値（有限値）"
  }
}
*/
struct CandidateScore {
    std::string move;
    double score = 0.0;
};

/*
{
  "責務": "ComponentScore: 評価の成分1つ分の値を保持する",
  "フィールド": {
    "component": "成分の種類",
    "value": "成分の値（有限値）"
  }
}
*/
struct ComponentScore {
    EvalComponent component = EvalComponent::Material;
    double value = 0.0;
};

/*
{
  "責務": "EvaluationReport: 強い評価器の答申（総合値・候補手の順位用スコア・成分別の内訳・信頼度）を保持する",
  "フィールド": {
    "total_value": "局面の総合評価（有限値）",
    "candidates": "候補手の評価の列（空は不可。同点は先頭を優先する）",
    "components": "成分別の内訳（同じ成分を2回入れてはならない）",
    "confidence": "答申の信頼度（0以上1以下）"
  }
}
*/
struct EvaluationReport {
    double total_value = 0.0;
    std::vector<CandidateScore> candidates;
    std::vector<ComponentScore> components;
    double confidence = 1.0;
};

/*
{
  "責務": "Objection: 評価に対する型付きの異議。評価値の欄は持たず、Critic が値を決めることを型で防ぐ",
  "フィールド": {
    "type": "異議の型",
    "target": "異議の対象成分",
    "target_move": "対象の候補手（空なら局面全体）",
    "severity": "重大度（0以上1以下）",
    "confidence": "異議側の信頼度（0以上1以下）",
    "evidence_id": "根拠の識別子（反例PVの hash など。空は根拠なし）",
    "requested_recheck": "再評価を求める成分（RecheckMask）",
    "counter_pv": "反例となる読み筋（手の列。Counterexample の根拠として使う。空なら反例PVなし）",
    "evaluator_version": "異議の対象になった評価器の版（空なら版が不明で、根拠不足として扱う）"
  }
}
*/
struct Objection {
    ObjectionType type = ObjectionType::Overvalued;
    EvalComponent target = EvalComponent::Material;
    std::string target_move;
    double severity = 0.0;
    double confidence = 0.0;
    std::string evidence_id;
    RecheckMask requested_recheck;
    std::vector<std::string> counter_pv;
    std::string evaluator_version;
};

/*
{
  "責務": "objection_hash: 異議の内容（型・成分・対象手・根拠・反例PV・評価版・再検査要求）から決定的な 64 ビット hash を作る。同一反論の循環防止に使う",
  "処理": [
    "各フィールドを区切り付きで FNV-1a の 64 ビット hash に順に混ぜる",
    "反例PVは手の数と各手を混ぜる"
  ],
  "引数": { "objection": "hash を作る異議" },
  "戻り値": "異議の hash（同じ内容なら同じ値）",
  "副作用": "なし",
  "エラー": "なし"
}
*/
[[nodiscard]] std::uint64_t objection_hash(const Objection& objection);

/*
{
  "責務": "JudgePolicy: Objection Judge の採択基準。初期値は #419 の実測前の提案値で、確定ではない",
  "フィールド": {
    "min_severity": "採択に必要な最小の重大度（既定 0.3 #419）",
    "min_confidence": "採択に必要な最小の信頼度（既定 0.5 #419）"
  }
}
*/
struct JudgePolicy {
    double min_severity = 0.3;   /* #419 初期値（提案）。実測後に決める */
    double min_confidence = 0.5; /* #419 初期値（提案）。実測後に決める */
};

/*
{
  "責務": "CouncilConfig: 審議の上限。反論は1回、周回は1〜2回が標準（#419）",
  "フィールド": {
    "max_rounds": "反論・再評価の周回上限（既定 1 #419。1以上）",
    "deadline_nodes": "審議全体の計算量上限（ノード数の合計。既定 1000000 #419。1以上）"
  }
}
*/
struct CouncilConfig {
    int max_rounds = 1;                     /* #419 初期値（提案）。標準は1〜2周 */
    std::uint64_t deadline_nodes = 1000000; /* #419 初期値（提案）。実測後に決める */
};

/*
{
  "責務": "ReevaluationResult: 再評価関数の返り値。新しい答申と、使ったノード数を保持する",
  "フィールド": {
    "report": "再評価後の答申",
    "nodes_used": "この再評価に使ったノード数"
  }
}
*/
struct ReevaluationResult {
    EvaluationReport report;
    std::uint64_t nodes_used = 0;
};

/*
{
  "責務": "ReevaluationFn: 成立した異議と再評価対象の成分を受け取り、評価器自身が出し直した答申を返す関数型",
  "引数": {
    "current": "直前の答申",
    "accepted": "今周回で成立した異議の列",
    "mask": "今周回の再評価が必要な成分（成立した異議から作る）"
  },
  "戻り値": "再評価結果"
}
*/
using ReevaluationFn = std::function<ReevaluationResult(const EvaluationReport& current,
                                                        const std::vector<Objection>& accepted, RecheckMask mask)>;

/*
{
  "責務": "CouncilResult: 審議の結果（最終答申・最終の首位手・反転の有無・使った周回と計算量・停止理由）を保持する",
  "フィールド": {
    "final_report": "最終の答申",
    "final_top_move": "最終答申の首位手",
    "reversal": "初期の首位手から変わったか",
    "rounds_used": "使った周回数",
    "nodes_used": "使った計算量の合計（初期評価の計算量は含まない）",
    "stop": "停止理由",
    "accepted": "採択された異議の全件"
  }
}
*/
struct CouncilResult {
    EvaluationReport final_report;
    std::string final_top_move;
    bool reversal = false;
    int rounds_used = 0;
    std::uint64_t nodes_used = 0;
    StopReason stop = StopReason::NoAcceptedObjection;
    std::vector<Objection> accepted;
};

/*
{
  "責務": "ObjectionJudge: 異議が採択できるかを、根拠・重大度・信頼度・重複で判定する。評価値は変更しない",
  "処理": [
    "異議の値域を検査する",
    "既出の異議（型・成分・対象手が同じ、または hash が同じ）なら MergeDuplicate にする",
    "根拠（根拠の識別子・評価版。Counterexample は反例PVも）が無ければ RequestMoreEvidence にする",
    "重大度・信頼度が基準未満なら RejectObjection にする",
    "残りを AcceptObjection にする"
  ],
  "フィールド": {
    "policy": "採択基準",
    "seen": "既出の異議のキー（型・成分・対象手）の集合。周回をまたいで循環を防ぐ",
    "seen_hashes": "採択済みの異議の objection_hash の集合。同一内容の反論の再投入を防ぐ"
  }
}
*/
class ObjectionJudge {
  public:
    /*
    {
      "責務": "ObjectionJudge: 採択基準を受け取り、既出の異議の集合を空で始める",
      "引数": { "policy": "採択基準（重大度・信頼度は0以上1以下の有限値。不正なら例外）" },
      "エラー": "基準が不正なら invalid_argument"
    }
    */
    explicit ObjectionJudge(JudgePolicy policy);

    /*
    {
      "責務": "judge: 1件の異議を判定し、採択なら既出の集合へ登録する",
      "処理": [
        "異議の値域（重大度・信頼度が0以上1以下の有限値、対象手が空でないか）を検査する",
        "既出（キーまたは hash）なら MergeDuplicate を返す",
        "根拠識別子・評価版が空、または Counterexample で反例PVが無ければ RequestMoreEvidence を返す",
        "基準未満なら RejectObjection を返す",
        "採択なら既出へ登録して AcceptObjection を返す"
      ],
      "引数": { "objection": "判定する異議" },
      "戻り値": "判定結果",
      "副作用": "採択された異議のキーを既出の集合へ登録する",
      "エラー": "値域が不正なら invalid_argument"
    }
    */
    [[nodiscard]] JudgeResult judge(const Objection& objection);

    /*
    {
      "責務": "judge_within_budget: 審議期限の残りを見て、再評価に回せない異議を判定せず DeferDeadline とする（#419）",
      "処理": [
        "異議の値域を検査する（不正なら例外）",
        "残り予算が無ければ既出へ登録せず DeferDeadline を返す",
        "残り予算があれば judge と同じ順序で判定する"
      ],
      "引数": {
        "objection": "判定する異議",
        "budget_left": "審議期限の残りがあるか（false なら再評価へ回せない）"
      },
      "戻り値": "判定結果",
      "副作用": "budget_left が true で採択された時だけ既出の集合へ登録する",
      "エラー": "値域が不正なら invalid_argument"
    }
    */
    [[nodiscard]] JudgeResult judge_within_budget(const Objection& objection, bool budget_left);

    /*
    {
      "責務": "policy: 採択基準を返す",
      "戻り値": "採択基準"
    }
    */
    [[nodiscard]] const JudgePolicy& policy() const noexcept;

  private:
    JudgePolicy policy_;
    std::set<std::tuple<ObjectionType, EvalComponent, std::string>> seen_;
    std::set<std::uint64_t> seen_hashes_;
};

/*
{
  "責務": "decide_objection_rules: 異議の根拠・反例PV・重大度と信頼度の基準だけで判定する純粋関数。既出（重複）は見ず、状態を持たない（#419）",
  "処理": [
    "異議の値域と採択基準を検査する",
    "根拠の識別子・評価版が空なら RequestMoreEvidence にする（根拠なしの言いがかりを防ぐ #419）",
    "Counterexample で反例PVが無ければ RequestMoreEvidence にする（#419）",
    "重大度または信頼度が基準未満なら RejectObjection にする（#419 の初期値は提案）",
    "残りは AcceptObjection にする"
  ],
  "引数": {
    "objection": "判定する異議",
    "policy": "採択基準"
  },
  "戻り値": "判定結果（MergeDuplicate と DeferDeadline は返さない。それらは ObjectionJudge の状態と審議期限で決まる）",
  "副作用": "なし",
  "エラー": "値域・採択基準が不正なら invalid_argument"
}
*/
[[nodiscard]] JudgeResult decide_objection_rules(const Objection& objection, const JudgePolicy& policy);

/*
{
  "責務": "make_recheck_mask: 成立した異議の要求する成分を1つの RecheckMask にまとめる",
  "処理": [
    "各異議の対象成分のビットを立てる",
    "requested_recheck の成分のビットも立てる"
  ],
  "引数": { "accepted": "成立した異議の列" },
  "戻り値": "再評価対象の成分マスク（異議が無ければ 0）",
  "副作用": "なし",
  "エラー": "なし"
}
*/
[[nodiscard]] RecheckMask make_recheck_mask(const std::vector<Objection>& accepted);

/*
{
  "責務": "validate_report: 答申が使える値かを検査する",
  "処理": [
    "候補手が空でなく、候補手名が空でないことを確かめる",
    "評価値・総合値・成分値が有限値であることを確かめる",
    "信頼度が0以上1以下であることを確かめる",
    "成分が重複していないことを確かめる"
  ],
  "引数": { "report": "検査する答申" },
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "不正なら invalid_argument"
}
*/
void validate_report(const EvaluationReport& report);

/*
{
  "責務": "top_move: 答申の首位手を返す。同点なら先頭の候補を優先する（決定的な規則）",
  "引数": { "report": "答申（検査済みであること）" },
  "戻り値": "首位手の名前",
  "副作用": "なし",
  "エラー": "候補が空なら invalid_argument"
}
*/
[[nodiscard]] std::string top_move(const EvaluationReport& report);

/*
{
  "責務": "run_council: 初期答申に異議を申し立て、成立した異議の成分だけを評価器に再評価させ、周回上限と審議期限で止める",
  "処理": [
    "設定（周回上限・期限）と初期答申を検査する",
    "未判定の異議を ObjectionJudge で1周回分判定し、採択された異議が無ければ止める（新しい異議が無い時も止める）",
    "採択された異議の成分マスクを作り、再評価関数で答申を出し直す",
    "計算量の合計が期限に達していれば止める。期限を超える再評価の答申は採用せず直前の答申を保持する",
    "首位手が初期から変わったかを反転として記録する",
    "評価値そのものは本関数が書き換えない（再評価関数の答申をそのまま採用する）"
  ],
  "引数": {
    "initial": "強い評価器の初期答申",
    "objections": "Critic が出した異議の列",
    "reevaluate": "評価器自身による再評価関数",
    "policy": "採択基準",
    "config": "審議の上限"
  },
  "戻り値": "審議の結果",
  "副作用": "なし（再評価関数の内部の副作用は呼び出し側の責任）",
  "エラー": "設定・答申・異議の値域が不正なら invalid_argument。再評価関数が空・不正な答申を返した場合も invalid_argument"
}
*/
[[nodiscard]] CouncilResult run_council(const EvaluationReport& initial, const std::vector<Objection>& objections,
                                        const ReevaluationFn& reevaluate, const JudgePolicy& policy,
                                        const CouncilConfig& config);

/*
{
  "責務": "RebuttalVerdict: 評価器が異議への反論に下す結論。v0 では認める・退けるの2種だけを使う（partially_sustained は仕様不足のため未実装）",
  "値": [
    "Sustained: 異議を認め、再評価へ回す",
    "Overruled: 異議を退け、元の評価を維持する"
  ]
}
*/
enum class RebuttalVerdict : std::uint8_t {
    Sustained = 0,
    Overruled = 1,
};

/*
{
  "責務": "Rebuttal: 採択された異議1件に対する評価器の反論1件を保持する。#419 の反論は1回までのため、同じ異議への反論は1件だけ",
  "フィールド": {
    "objection_index": "反論対象の採択異議の添字（採択異議の列の中の位置）",
    "verdict": "反論の結論"
  }
}
*/
struct Rebuttal {
    std::size_t objection_index = 0;
    RebuttalVerdict verdict = RebuttalVerdict::Sustained;
};

/*
{
  "責務": "apply_rebuttals: 採択された異議の列に評価器の反論を当て、退けられた異議を除いた列を返す。反論の無い異議は認められたまま残す",
  "処理": [
    "反論の添字が範囲内で、同じ異議への反論が1件だけであることを確かめる",
    "結論が未知の値なら拒否する",
    "Overruled の異議を取り除き、元の順序の残りを返す"
  ],
  "引数": {
    "accepted": "Objection Judge が採択した異議の列",
    "rebuttals": "評価器の反論の列（1異議につき最大1件）"
  },
  "戻り値": "反論の後も成立している異議の列（元の順序）",
  "副作用": "なし",
  "エラー": "添字が範囲外、同じ異議への反論が2件以上、結論が未知の値なら invalid_argument"
}
*/
[[nodiscard]] std::vector<Objection> apply_rebuttals(const std::vector<Objection>& accepted,
                                                     const std::vector<Rebuttal>& rebuttals);

/*
{
  "責務": "ObjectionRecord: 1件の異議の経過（周回・型・判定・反論・反論前後の首位手・計算量）を残す記録。#323 のダッシュボードで採否・反論・順位の変化を表示する元になる",
  "フィールド": {
    "round_no": "周回（1以上）",
    "hash": "異議の objection_hash（同一反論の循環の追跡用）",
    "type": "異議の型",
    "target": "対象成分",
    "target_move": "対象の候補手（空は局面全体）",
    "evidence_id": "根拠の識別子",
    "judge": "Objection Judge の判定",
    "rebuttal": "評価器の反論の結論（反論が無ければ空）",
    "top_before": "再評価の前の首位手",
    "top_after": "再評価の後の首位手",
    "nodes_used": "この周回で使った計算量"
  }
}
*/
struct ObjectionRecord {
    int round_no = 0;
    std::uint64_t hash = 0;
    ObjectionType type = ObjectionType::Overvalued;
    EvalComponent target = EvalComponent::Material;
    std::string target_move;
    std::string evidence_id;
    JudgeResult judge = JudgeResult::RejectObjection;
    std::optional<RebuttalVerdict> rebuttal;
    std::string top_before;
    std::string top_after;
    std::uint64_t nodes_used = 0;
};

/*
{
  "責務": "make_objection_record: 異議の判定と反論の結果を1件の ObjectionRecord にまとめる",
  "処理": [
    "周回が1以上かを確かめる",
    "首位手（反論の前後）が空でないかを確かめる",
    "異議の値域を検査する",
    "異議の hash・型・成分・対象手・根拠と、判定・反論・首位手・計算量を写す"
  ],
  "引数": {
    "round_no": "周回（1以上）",
    "objection": "記録する異議",
    "judge": "判定結果",
    "rebuttal": "反論の結論（無ければ空）",
    "top_before": "再評価の前の首位手",
    "top_after": "再評価の後の首位手",
    "nodes_used": "この周回で使った計算量"
  },
  "戻り値": "異議の記録",
  "副作用": "なし",
  "エラー": "周回が0以下、首位手が空、異議の値域が不正なら invalid_argument"
}
*/
[[nodiscard]] ObjectionRecord make_objection_record(int round_no, const Objection& objection, JudgeResult judge,
                                                    std::optional<RebuttalVerdict> rebuttal,
                                                    const std::string& top_before, const std::string& top_after,
                                                    std::uint64_t nodes_used);

} /* namespace kadoka::matsumoto */
