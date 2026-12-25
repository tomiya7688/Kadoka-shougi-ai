#pragma once

#include <cstddef>
#include <optional>
#include <span>
#include <string>

namespace kadoka::teacher_committee {

/* {
  "責務": "TeacherEvaluation: 1教師が教師目標の対象に出した評価値と、合議での重みを保持する",
  "フィールド": {
    "participant": "教師の安定個体ID（空文字と重複は不可）",
    "value": "教師の評価値（有限値）。評価できなかった教師は省略（欠損）",
    "weight": "合議での重み（0以上の有限値）。既定値1"
  },
  "補足": "全教師の値は同じ尺度で渡す。尺度の換算は行わない（#563 の方針に合わせる）"
} */
struct TeacherEvaluation {
    std::string participant;
    std::optional<double> value;
    double weight = 1.0;
};

/* {
  "責務": "TeacherCommitteeResult: 合議した教師目標と、教師間の不一致度（分散）を保持する",
  "フィールド": {
    "target": "重み付き平均の教師目標。値を持ち重みが正の教師が無ければ省略",
    "disagreement": "同じ教師の重み付き分散（0以上）。target が無ければ省略。教師が1人なら0",
    "teacher_count": "入力された教師の総数",
    "evaluated_count": "値を持つ教師数（重み0の教師も数える）",
    "missing_count": "値を持たない（欠損）教師数"
  },
  "補足": "disagreement が大きいほど教師間で意見が割れている。振り分けは route_committee_result で行う。実際の学習・探索への接続は未実装（依存: 学習基盤 / 対局評価、#290）"
} */
struct TeacherCommitteeResult {
    std::optional<double> target;
    std::optional<double> disagreement;
    std::size_t teacher_count = 0;
    std::size_t evaluated_count = 0;
    std::size_t missing_count = 0;
};

/* {
  "責務": "aggregate_teacher_values: 教師ごとの評価値を重み付き平均で1つの教師目標に合議し、教師間の重み付き分散を不一致度として求める",
  "処理": [
    "1: 教師の個体IDが空でなく、互いに異なることを検証する",
    "2: 重みが各教師で0以上の有限値で、合計が有限かつ0より大きいことを検証する",
    "3: 値が有限であることを検証し、値を持つ教師と欠損の教師を数える",
    "4: 欠損を外し、重み付き平均（WeightedFusion、尺度1、信頼度1）を教師目標とする",
    "5: 同じ重みで教師目標からの重み付き分散を求め、不一致度とする"
  ],
  "引数": {
    "teachers": "評価した教師の一覧（順序は結果に影響しない）"
  },
  "戻り値": "TeacherCommitteeResult: 教師目標、不一致度、教師数の内訳",
  "副作用": "なし（純粋関数）",
  "エラー": "std::invalid_argument: 空または重複した participant、重みが負・非有限、重みの合計が0以下または非有限、値が非有限",
  "補足": "participant の昇順に集計するため入力順に依存しない。値を持つ重み正の教師が無い場合は例外にせず、target と disagreement を省略する"
} */
[[nodiscard]] TeacherCommitteeResult aggregate_teacher_values(std::span<const TeacherEvaluation> teachers);

/* {
  "責務": "CommitteeRoute: 合議結果を、学習の高信頼 target・追加探索の hard position・どちらでもない、の区分へ振り分ける",
  "値": {
    "NoTarget": "教師目標が無い（値を持つ重み正の教師が無い）。振り分けない",
    "HighConfidence": "教師間の不一致度が閾値以下（合意）。高信頼 target の候補",
    "HardPosition": "教師間の不一致度が閾値を超える（不一致）。追加探索へ回す hard position の候補"
  },
  "補足": "閾値の値は仕様不足（#290）のため既定値を持たない。呼び出し側が明示的に指定する"
} */
enum class CommitteeRoute { NoTarget, HighConfidence, HardPosition };

/* {
  "責務": "route_committee_result: 合議結果の不一致度を閾値と比べ、高信頼 target か hard position かを決める",
  "処理": [
    "1: 閾値が有限かつ0以上か検証する",
    "2: 教師目標が無ければ NoTarget を返す",
    "3: 教師目標があるのに不一致度が無ければ不整合として拒否する",
    "4: 不一致度が閾値以下なら HighConfidence、超えれば HardPosition を返す"
  ],
  "引数": {
    "result": "aggregate_teacher_values の戻り値",
    "max_agreement_disagreement": "合意とみなす不一致度の上限（分散と同じ単位、有限かつ0以上）。仕様不足（#290）のため呼び出し側が指定する"
  },
  "戻り値": "CommitteeRoute: 振り分け先",
  "副作用": "なし（純粋関数）",
  "エラー": "std::invalid_argument: 閾値が負・非有限、または教師目標があるのに不一致度が無い",
  "補足": "不一致度と閾値はどちらも重み付き分散の単位で比べる。閾値ちょうどは合意として扱う"
} */
[[nodiscard]] CommitteeRoute route_committee_result(const TeacherCommitteeResult& result,
                                                    double max_agreement_disagreement);

} // namespace kadoka::teacher_committee
