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
    "RequestMoreEvidence: 根拠が無く、追加の検証を要する", "MergeDuplicate: 既出の異議と同じため統合する"
  ]
}
*/
enum class JudgeResult : std::uint8_t {
    AcceptObjection = 0,
    RejectObjection = 1,
    RequestMoreEvidence = 2,
    MergeDuplicate = 3,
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
    "requested_recheck": "再評価を求める成分（RecheckMask）"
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
};

/*
{
  "責務": "JudgePolicy: Objection Judge の採択基準。既定値は #419 の本文に根拠が無いため仮の値で、実測後に決める",
  "フィールド": {
    "min_severity": "採択に必要な最小の重大度（既定 0.3、仮の値（#419））",
    "min_confidence": "採択に必要な最小の信頼度（既定 0.5、仮の値（#419））"
  }
}
*/
struct JudgePolicy {
    double min_severity = 0.3;   /* 仮の値（#419）。実測後に決める */
    double min_confidence = 0.5; /* 仮の値（#419）。実測後に決める */
};

/*
{
  "責務": "CouncilConfig: 審議の上限。反論は1回、周回は1〜2回が標準（#419）",
  "フィールド": {
    "max_rounds": "反論・再評価の周回上限（既定 1、1以上。仮の値（#419）。標準は1〜2周）",
    "deadline_nodes": "審議全体の計算量上限（ノード数の合計。既定 1000000、1以上。仮の値（#419））"
  }
}
*/
struct CouncilConfig {
    int max_rounds = 1;                     /* 仮の値（#419）。標準は1〜2周 */
    std::uint64_t deadline_nodes = 1000000; /* 仮の値（#419）。実測後に決める */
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
    "既出の異議（型・成分・対象手が同じ）なら MergeDuplicate にする",
    "根拠が無ければ RequestMoreEvidence にする",
    "重大度・信頼度が基準未満なら RejectObjection にする",
    "残りを AcceptObjection にする"
  ],
  "フィールド": {
    "policy": "採択基準",
    "seen": "既出の異議のキー（型・成分・対象手）の集合。周回をまたいで循環を防ぐ"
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
        "既出なら MergeDuplicate を返す",
        "根拠が無ければ RequestMoreEvidence を返す",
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
      "責務": "policy: 採択基準を返す",
      "戻り値": "採択基準"
    }
    */
    [[nodiscard]] const JudgePolicy& policy() const noexcept;

  private:
    JudgePolicy policy_;
    std::set<std::tuple<ObjectionType, EvalComponent, std::string>> seen_;
};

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
  "責務": "RebuttalFn: 評価器自身が、今周回の採択異議に対する反論を返す関数型。反論は評価値を書き換えず、認める・退けるの結論だけを返す",
  "引数": {
    "current": "直前の答申",
    "accepted": "Objection Judge が採択した異議の列"
  },
  "戻り値": "反論の列（1異議につき最大1件。反論の無い異議は認められたまま残る）"
}
*/
using RebuttalFn =
    std::function<std::vector<Rebuttal>(const EvaluationReport& current, const std::vector<Objection>& accepted)>;

/*
{
  "責務": "run_council_with_rebuttal: 異議を判定し、評価器の反論で退けられた異議を除いたうえで、成立した異議の成分だけを評価器に再評価させ、周回上限と計算量の期限で止める（#419 の反論1回を審議に組み込む）",
  "処理": [
    "審議の上限・初期答申・全異議の値域を検査する",
    "未判定の異議が無ければ NoAcceptedObjection で止める",
    "周回上限に達していれば MaxRounds で止め、計算量の期限に達していれば Deadline で止める",
    "未判定の異議を ObjectionJudge で判定する",
    "反論関数が空でなければ、反論を apply_rebuttals で当て、退けられた異議を除く",
    "成立した異議が無ければ NoAcceptedObjection で止める",
    "成立した異議の成分マスクで再評価関数を呼び、期限を超えれば直前の答申を保持して Deadline で止める",
    "答申を採用して周回を1つ進め、先頭から繰り返す",
    "首位手が初期から変わったかを反転として記録する。評価値は本関数では書き換えない"
  ],
  "引数": {
    "initial": "強い評価器の初期答申",
    "objections": "Critic が出した異議の列",
    "reevaluate": "評価器自身による再評価関数",
    "rebuttal": "評価器自身の反論関数（空なら反論の段階を行わない）",
    "policy": "採択基準",
    "config": "審議の上限"
  },
  "戻り値": "審議の結果",
  "副作用": "なし（再評価関数・反論関数の内部の副作用は呼び出し側の責任）",
  "エラー": "設定・答申・異議の値域が不正なら invalid_argument。再評価関数が空・不正な答申を返した場合も invalid_argument。反論の添字・重複・結論が不正なら invalid_argument"
}
*/
[[nodiscard]] CouncilResult run_council_with_rebuttal(const EvaluationReport& initial,
                                                      const std::vector<Objection>& objections,
                                                      const ReevaluationFn& reevaluate, const RebuttalFn& rebuttal,
                                                      const JudgePolicy& policy, const CouncilConfig& config);

} /* namespace kadoka::matsumoto */
