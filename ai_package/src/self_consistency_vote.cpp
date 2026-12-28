#include "kadoka/ai_package/self_consistency_vote.hpp"

#include <algorithm>
#include <cmath>
#include <map>
#include <string>
#include <utility>
#include <vector>

namespace kadoka::shogi::ai_package {

/*
{
  "責務": {
    "SelfConsistencyVoteError()": "失敗の種別と説明文を保持する例外を作る"
  },
  "引数": {
    "code": "失敗の種別",
    "message": "説明文"
  },
  "副作用": {
    "なし": "例外の保持のみ"
  }
}
*/
SelfConsistencyVoteError::SelfConsistencyVoteError(SelfConsistencyVoteErrorCode code, const std::string& message)
    : std::invalid_argument(message), code_(code) {}

/*
{
  "責務": {
    "to_string": "多数決の失敗コードを安定した英字の文字列へ変換する"
  },
  "引数": {
    "code": "変換する失敗コード"
  },
  "戻り値": {
    "text": "英字の名前（未知の値はunknown）"
  }
}
*/
std::string_view to_string(SelfConsistencyVoteErrorCode code) noexcept {
    switch (code) {
    case SelfConsistencyVoteErrorCode::EmptySamples:
        return "EmptySamples";
    case SelfConsistencyVoteErrorCode::EmptyMove:
        return "EmptyMove";
    case SelfConsistencyVoteErrorCode::InvalidThreshold:
        return "InvalidThreshold";
    case SelfConsistencyVoteErrorCode::InvalidSampleCount:
        return "InvalidSampleCount";
    case SelfConsistencyVoteErrorCode::MissingSampler:
        return "MissingSampler";
    case SelfConsistencyVoteErrorCode::MissingReevaluator:
        return "MissingReevaluator";
    case SelfConsistencyVoteErrorCode::NonFiniteValue:
        return "NonFiniteValue";
    case SelfConsistencyVoteErrorCode::InvalidRareRatio:
        return "InvalidRareRatio";
    }
    return "unknown";
}

/*
{
  "責務": {
    "count_votes": "複数回の候補手から得票を数え、決定的な順に並べる"
  },
  "処理": [
    "1: 空の候補手が含まれれば例外にする",
    "2: 候補手ごとに票を数える（順序付きの対応表を使うため、入力の順序に依らない）",
    "3: 票数の多い順、同数なら候補手の文字列の昇順に並べる"
  ],
  "引数": {
    "samples": "同じ局面から独立に生成した候補手の列"
  },
  "戻り値": {
    "tallies": "得票の列（サンプルが空なら空）"
  },
  "副作用": {
    "なし": "引数は変更しない"
  },
  "エラー": {
    "EmptyMove": "空の候補手が含まれる"
  }
}
*/
std::vector<VoteTally> count_votes(const std::vector<std::string>& samples) {
    std::map<std::string, std::size_t> counts;
    for (const std::string& move : samples) {
        if (move.empty()) {
            throw SelfConsistencyVoteError(SelfConsistencyVoteErrorCode::EmptyMove, "空の候補手は数えられません");
        }
        ++counts[move];
    }

    std::vector<VoteTally> tallies;
    tallies.reserve(counts.size());
    for (auto& [move, votes] : counts) {
        tallies.push_back(VoteTally{move, votes});
    }
    // std::map は昇順に並ぶため、票数の降順だけを安定ソートすれば同数は文字列の昇順になる。
    std::stable_sort(tallies.begin(), tallies.end(),
                     [](const VoteTally& left, const VoteTally& right) { return left.votes > right.votes; });
    return tallies;
}

/*
{
  "責務": {
    "agreement_ratio": "最多得票の割合を一致度として計算する"
  },
  "処理": [
    "1: 得票の合計をサンプル数として数える",
    "2: 先頭（最多得票）の票数を合計で割る"
  ],
  "引数": {
    "tallies": "count_votesが返した、票数の多い順の得票"
  },
  "戻り値": {
    "agreement": "一致度（0より大きく1以下）。得票が空なら0"
  },
  "副作用": {
    "なし": "引数は変更しない"
  }
}
*/
double agreement_ratio(const std::vector<VoteTally>& tallies) noexcept {
    if (tallies.empty()) {
        return 0.0;
    }
    std::size_t total = 0;
    for (const VoteTally& tally : tallies) {
        total += tally.votes;
    }
    return static_cast<double>(tallies.front().votes) / static_cast<double>(total);
}

/*
{
  "責務": {
    "decide_by_agreement": "複数回の候補手から最多得票を選び、一致度が閾値以上なら採用候補とする"
  },
  "処理": [
    "1: 閾値がNaN・0以下・1超なら例外にする",
    "2: サンプルが空なら例外にする",
    "3: count_votesで得票を数える",
    "4: 一致度を計算する",
    "5: 一致度が閾値以上なら採用する（同点は得票の先頭の候補手）"
  ],
  "引数": {
    "samples": "同じ局面から独立に生成した候補手の列",
    "threshold": "採用の閾値（0より大きく1以下）"
  },
  "戻り値": {
    "decision": "採用の可否、最多得票の候補手、一致度、全得票"
  },
  "副作用": {
    "なし": "引数は変更しない"
  },
  "エラー": {
    "InvalidThreshold": "閾値がNaN、0以下、または1超",
    "EmptySamples": "サンプルが空",
    "EmptyMove": "空の候補手が含まれる"
  },
  "補足": [
    "閾値の既定値は置かない。仕様は未確定のため、呼び出し側が明示する（#257）"
  ]
}
*/
SelfConsistencyDecision decide_by_agreement(const std::vector<std::string>& samples, double threshold) {
    if (std::isnan(threshold) || threshold <= 0.0 || threshold > 1.0) {
        throw SelfConsistencyVoteError(SelfConsistencyVoteErrorCode::InvalidThreshold,
                                       "採用の閾値は0より大きく1以下にしてください");
    }
    if (samples.empty()) {
        throw SelfConsistencyVoteError(SelfConsistencyVoteErrorCode::EmptySamples, "候補手のサンプルが空です");
    }

    SelfConsistencyDecision decision;
    decision.tallies = count_votes(samples);
    decision.total = samples.size();
    decision.move = decision.tallies.front().move;
    decision.agreement = agreement_ratio(decision.tallies);
    decision.adopted = decision.agreement >= threshold;
    return decision;
}

} // namespace kadoka::shogi::ai_package
