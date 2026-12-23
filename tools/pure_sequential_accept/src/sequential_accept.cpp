#include "kadoka/sequential_accept/sequential_accept.hpp"

#include <cstdint>
#include <utility>

namespace kadoka::shogi::sequential_accept {

namespace {

/*
{
  "責務": { "SplitMix64": "seed から決定論的な 64bit 乱数列を作る（Seeded 順序の専用。Core に依存しない）" },
  "処理": ["状態を加算して混合関数を通した値を返す"],
  "フィールド": { "state": "乱数の内部状態" }
}
*/
class SplitMix64 {
  public:
    /*
    {
      "責務": { "SplitMix64": "seed で内部状態を初期化する" },
      "引数": { "seed": "乱数の種" }
    }
    */
    explicit SplitMix64(std::uint64_t seed) : state_(seed) {}

    /*
    {
      "責務": { "next": "次の 64bit 乱数を返し、内部状態を進める" },
      "戻り値": { "value": "64bit の乱数" },
      "副作用": { "state": "内部状態が 1 つ進む" }
    }
    */
    std::uint64_t next() {
        state_ += 0x9E3779B97F4A7C15ULL;
        std::uint64_t z = state_;
        z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL;
        z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL;
        return z ^ (z >> 31);
    }

  private:
    std::uint64_t state_;
};

/*
{
  "責務": { "check_before_question": "質問の前に、停止理由と質問数の上限を確かめる" },
  "処理": [
    "stop が空でなければ stop() を呼び、理由があれば返す",
    "質問数が max_questions に達していれば QuestionCap を返す"
  ],
  "引数": {
    "config": "上限の設定",
    "stop": "停止確認",
    "questions": "これまでの質問数"
  },
  "戻り値": { "reason": "停止するなら理由。続けるなら空" }
}
*/
std::optional<StopReason> check_before_question(const SequentialConfig& config, const StopCheck& stop,
                                                std::size_t questions) {
    if (stop) {
        if (const std::optional<StopReason> reason = stop()) {
            return reason;
        }
    }
    if (questions >= config.max_questions) {
        return StopReason::QuestionCap;
    }
    return std::nullopt;
}

} /* namespace */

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
std::vector<std::size_t> make_order(std::size_t count, CandidateOrder order, std::uint64_t seed) {
    std::vector<std::size_t> positions(count);
    for (std::size_t index = 0; index < count; ++index) {
        positions[index] = index;
    }
    if (order == CandidateOrder::Reverse) {
        for (std::size_t index = 0; index < count / 2; ++index) {
            std::swap(positions[index], positions[count - 1 - index]);
        }
    } else if (order == CandidateOrder::Seeded) {
        SplitMix64 rng(seed);
        for (std::size_t index = count; index > 1; --index) {
            const std::size_t pick = static_cast<std::size_t>(rng.next() % index);
            std::swap(positions[index - 1], positions[pick]);
        }
    }
    return positions;
}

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
int threshold_for_lap(const SequentialConfig& config, std::uint32_t lap) {
    const std::int64_t relaxed = static_cast<std::int64_t>(config.base_threshold_cp) -
                                 static_cast<std::int64_t>(lap > 0 ? lap - 1 : 0) * config.lap_relax_cp;
    return static_cast<int>(relaxed);
}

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
SequentialTrace run_sequential_accept(std::size_t count, const SequentialConfig& config, const AcceptJudge& judge,
                                      const StopCheck& stop) {
    SequentialTrace trace;
    if (count == 0) {
        trace.reason = StopReason::NoCandidates;
        return trace;
    }
    const std::vector<std::size_t> order = make_order(count, config.order, config.seed);

    for (std::uint32_t lap = 1;; ++lap) {
        if (lap > config.max_laps) {
            trace.reason = StopReason::LapCap;
            return trace;
        }
        trace.laps = lap;
        const int threshold = threshold_for_lap(config, lap);

        for (const std::size_t position : order) {
            if (const std::optional<StopReason> reason = check_before_question(config, stop, trace.questions)) {
                trace.reason = *reason;
                return trace;
            }
            const int score = judge(position, trace.rejections);
            const bool accepted = score >= threshold;
            trace.log.push_back(Question{position, lap, score, threshold, accepted});
            ++trace.questions;
            if (accepted) {
                trace.accepted_position = position;
                trace.reason = StopReason::Accepted;
                return trace;
            }
            ++trace.rejections.rejected_count;
            if (!trace.rejections.best_rejected_score_cp || score > *trace.rejections.best_rejected_score_cp) {
                trace.rejections.best_rejected_score_cp = score;
            }
        }
        /* 全 NO の周回が終わったら、次の周回で先頭へ戻る */
    }
}

} /* namespace kadoka::shogi::sequential_accept */
