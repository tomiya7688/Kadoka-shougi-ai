#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <vector>

namespace kadoka::shogi::sequential_accept {

/*
{
  "責務": { "CandidateOrder": "候補を質問する順序の種類を表す。正準順（canonical）は呼び出し側が先に並べた列を指す" },
  "値": {
    "Canonical": "正準順のまま、先頭から質問する",
    "Reverse": "正準順の逆から質問する（順序依存性の測定用）",
    "Seeded": "seed から決まる決定論的な並べ替えで質問する（#322 の初期設定。学習型の順序は未実装）"
  },
  "補足": ["順序の変更は受理判定器の入力だけを変え、最終決定の規則（最初の YES で停止）は変えない"]
}
*/
enum class CandidateOrder : std::uint8_t {
    Canonical,
    Reverse,
    Seeded,
};

/*
{
  "責務": { "SequentialConfig": "逐次受理の順序・閾値・上限を保持する" },
  "フィールド": {
    "seed": "Seeded 順序の乱数の種。同じ seed なら同じ順序になる（#322 の初期値）",
    "order": "質問順の種類（#322 の初期値は Canonical）",
    "base_threshold_cp": "1 周目の受理閾値。評価値がこの値以上なら YES（#322 の初期値 0）",
    "lap_relax_cp": "周回ごとに閾値を下げる量。全 NO 後の再質問で受理を緩める（#322 の初期値 100）",
    "max_laps": "全 NO 後に先頭へ戻る周回数の上限。超えたら規定の fallback（#322 の初期値 3）",
    "max_questions": "質問数の硬い上限。超えたら規定の fallback（#322 の初期値 512）"
  },
  "補足": ["初期値はすべて #322 の設定。学習で決める閾値は未実装"]
}
*/
struct SequentialConfig {
    std::uint64_t seed{1};                           /* #322 初期値 */
    CandidateOrder order{CandidateOrder::Canonical}; /* #322 初期値 */
    int base_threshold_cp{0};                        /* #322 初期値 */
    int lap_relax_cp{100};                           /* #322 初期値 */
    std::uint32_t max_laps{3};                       /* #322 初期値 */
    std::uint32_t max_questions{512};                /* #322 初期値 */
};

/*
{
  "責務": { "StopReason": "逐次受理が止まった理由を表す。Accepted 以外は規定の fallback へ回る" },
  "値": {
    "Accepted": "YES が出て最初の YES で停止した",
    "LapCap": "全 NO が max_laps 周続いた",
    "QuestionCap": "質問数が max_questions に達した",
    "TimeLimit": "時間上限に達した",
    "Cancel": "中断要求が立った",
    "NoCandidates": "候補が 0 件だった"
  }
}
*/
enum class StopReason : std::uint8_t {
    Accepted,
    LapCap,
    QuestionCap,
    TimeLimit,
    Cancel,
    NoCandidates,
};

/*
{
  "責務": { "RejectionHistory": "これまでの NO の要約を持ち、次の質問の判断材料にする" },
  "フィールド": {
    "rejected_count": "これまでに NO にした候補の数",
    "best_rejected_score_cp": "NO にした候補のうち最大の評価値。NO が無ければ空"
  }
}
*/
struct RejectionHistory {
    std::uint32_t rejected_count{0};
    std::optional<int> best_rejected_score_cp{};
};

/*
{
  "責務": { "Question": "1 回の YES/NO の質問の記録（テレメトリ）" },
  "フィールド": {
    "position": "正準順での候補の位置（0 始まり）",
    "lap": "質問した周回（1 始まり）",
    "score_cp": "受理判定器が返した評価値",
    "threshold_cp": "その周回の受理閾値",
    "accepted": "YES なら true"
  }
}
*/
struct Question {
    std::size_t position{0};
    std::uint32_t lap{0};
    int score_cp{0};
    int threshold_cp{0};
    bool accepted{false};
};

/*
{
  "責務": { "SequentialTrace": "逐次受理 1 回分の結果と質問の記録（テレメトリ）を保持する" },
  "フィールド": {
    "reason": "停止理由",
    "accepted_position": "最初の YES の正準順の位置。無ければ空",
    "laps": "質問した周回数",
    "questions": "質問した回数",
    "rejections": "NO の要約",
    "log": "質問ごとの記録（順番どおり）"
  },
  "補足": ["accepted_position が空のとき、呼び出し側は規定の fallback を使い、YES として数えない"]
}
*/
struct SequentialTrace {
    StopReason reason{StopReason::NoCandidates};
    std::optional<std::size_t> accepted_position{};
    std::uint32_t laps{0};
    std::size_t questions{0};
    RejectionHistory rejections{};
    std::vector<Question> log{};
};

/*
{
  "責務": { "AcceptJudge": "候補の位置と NO の要約から評価値を返す受理判定器の型" },
  "引数": {
    "ordered_position": "正準順での候補の位置",
    "history": "これまでの NO の要約"
  },
  "戻り値": { "score_cp": "評価値。閾値以上なら YES" }
}
*/
using AcceptJudge = std::function<int(std::size_t ordered_position, const RejectionHistory& history)>;

/*
{
  "責務": { "StopCheck": "次の質問の前に、停止すべき理由があるかを返す型" },
  "戻り値": { "reason": "停止するなら理由。続けるなら空" }
}
*/
using StopCheck = std::function<std::optional<StopReason>()>;

/*
{
  "責務": { "make_order": "候補数と順序の種類から、質問する位置の並びを作る" },
  "処理": [
    "Canonical は 0 から順に並べる",
    "Reverse は末尾から逆順に並べる",
    "Seeded は seed から作る決定論的な乱数で Fisher-Yates の並べ替えをする"
  ],
  "引数": {
    "count": "候補数",
    "order": "順序の種類",
    "seed": "Seeded の乱数の種"
  },
  "戻り値": { "order": "正準順の位置の並び。全位置を 1 回ずつ含む" }
}
*/
[[nodiscard]] std::vector<std::size_t> make_order(std::size_t count, CandidateOrder order, std::uint64_t seed);

/*
{
  "責務": { "threshold_for_lap": "周回ごとの受理閾値を計算する" },
  "処理": ["base_threshold_cp から (lap - 1) * lap_relax_cp を引いた値を返す"],
  "引数": {
    "config": "閾値の設定",
    "lap": "周回（1 始まり）"
  },
  "戻り値": { "threshold_cp": "その周回の受理閾値" }
}
*/
[[nodiscard]] int threshold_for_lap(const SequentialConfig& config, std::uint32_t lap);

/*
{
  "責務": { "run_sequential_accept": "候補を順に質問し、最初の YES で停止する逐次受理の規則を実行する" },
  "処理": [
    "候補が 0 件なら NoCandidates で終える",
    "順序に従って候補を 1 つずつ受理判定器へ渡し、閾値以上なら YES として即座に止まる",
    "全 NO なら先頭へ戻り、周回を 1 つ増やして閾値を下げる",
    "周回が max_laps を超えたら LapCap、質問数が max_questions に達したら QuestionCap で止まる",
    "各質問の前に stop を呼び、理由があれば止まる（時間切れ・中断）"
  ],
  "引数": {
    "count": "候補数（正準順の位置は 0 から count - 1）",
    "config": "順序・閾値・上限の設定",
    "judge": "受理判定器",
    "stop": "停止確認。空の関数なら確認しない"
  },
  "戻り値": { "trace": "停止理由と質問の記録" },
  "副作用": { "なし": "判定器と停止確認の関数だけを呼ぶ" },
  "補足": ["YES のない停止では accepted_position が空になる。最終手の決定は呼び出し側が行う"]
}
*/
[[nodiscard]] SequentialTrace run_sequential_accept(std::size_t count, const SequentialConfig& config,
                                                    const AcceptJudge& judge, const StopCheck& stop = {});

} /* namespace kadoka::shogi::sequential_accept */
