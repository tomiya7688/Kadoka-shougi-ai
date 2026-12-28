#pragma once

#include <cstddef>
#include <cstdint>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace kadoka::shogi::ai_package {

/*
{
  "責務": {
    "SelfConsistencyVoteErrorCode": "多数決の入力検査で起きる失敗の種別を表す"
  },
  "補足": [
    "to_stringの文字列は安定させる",
    "コードの追加は末尾に限る"
  ]
}
*/
enum class SelfConsistencyVoteErrorCode : std::uint8_t {
    EmptySamples,
    EmptyMove,
    InvalidThreshold,
    InvalidSampleCount,
    MissingSampler,
    MissingReevaluator,
    NonFiniteValue,
    InvalidRareRatio,
};

/*
{
  "責務": {
    "SelfConsistencyVoteError": "失敗コードと説明文を持つ構造化された例外を伝える"
  },
  "フィールド": {
    "code": "失敗の種別"
  },
  "補足": [
    "std::invalid_argumentを継承する"
  ]
}
*/
class SelfConsistencyVoteError : public std::invalid_argument {
  public:
    /* {"責務": {"SelfConsistencyVoteError()": "失敗の種別と説明文から例外を作る"}, "引数": {"code": "失敗の種別",
     "message": "説明文"}} */
    SelfConsistencyVoteError(SelfConsistencyVoteErrorCode code, const std::string& message);

    /*
    {
      "責務": "例外の失敗種別を返す",
      "処理": "保持している種別をそのまま返す",
      "戻り値": "失敗の種別",
      "副作用": "なし"
    }
    */
    [[nodiscard]] SelfConsistencyVoteErrorCode code() const noexcept {
        return code_;
    }

  private:
    SelfConsistencyVoteErrorCode code_;
};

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
[[nodiscard]] std::string_view to_string(SelfConsistencyVoteErrorCode code) noexcept;

/*
{
  "責務": {
    "VoteTally": "1つの候補手が得た票数を表す"
  },
  "フィールド": {
    "move": "候補手（呼び出し側の表記のまま比較する。空は不可）",
    "votes": "得票数（1以上）"
  }
}
*/
struct VoteTally {
    std::string move{};
    std::size_t votes{0};
};

/*
{
  "責務": {
    "SelfConsistencyDecision": "複数回の候補生成の結果から、採用の可否と根拠を表す"
  },
  "フィールド": {
    "adopted": "一致度が閾値以上なら真。真でも最終決定ではなく、value/searchによる再評価の対象である",
    "move": "最多得票の候補手（同点は決定的な順で先のもの）",
    "agreement": "一致度（最多得票数 / 全サンプル数、0より大きく1以下）",
    "total": "全サンプル数",
    "tallies": "全候補の得票（票数の多い順、同数は候補手の文字列の昇順）"
  },
  "補足": [
    "単純多数決だけで手を確定しないため、adoptedは再評価への入口を表す"
  ]
}
*/
struct SelfConsistencyDecision {
    bool adopted{false};
    std::string move{};
    double agreement{0.0};
    std::size_t total{0};
    std::vector<VoteTally> tallies{};
};

/*
{
  "責務": {
    "count_votes": "複数回の候補手から得票を数え、決定的な順に並べる"
  },
  "処理": [
    "1: 空の候補手が含まれれば例外にする",
    "2: 候補手ごとに票を数える",
    "3: 票数の多い順、同数なら候補手の文字列の昇順に並べる"
  ],
  "引数": {
    "samples": "同じ局面から独立に生成した候補手の列（順序は結果に影響しない）"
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
[[nodiscard]] std::vector<VoteTally> count_votes(const std::vector<std::string>& samples);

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
[[nodiscard]] double agreement_ratio(const std::vector<VoteTally>& tallies) noexcept;

/*
{
  "責務": {
    "decide_by_agreement": "複数回の候補手から最多得票を選び、一致度が閾値以上なら採用候補とする"
  },
  "処理": [
    "1: 閾値がNaN・0以下・1超なら例外にする",
    "2: count_votesで得票を数える",
    "3: 一致度を計算する",
    "4: 一致度が閾値以上なら採用する（同点は得票の先頭の候補手）"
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
    "EmptySamples": "サンプルが空",
    "EmptyMove": "空の候補手が含まれる",
    "InvalidThreshold": "閾値がNaN、0以下、または1超"
  },
  "補足": [
    "採用は候補の絞り込みであり、手の確定ではない。最終決定は再評価の後に呼び出し側が行う",
    "Core接続と候補生成本体は未実装（依存: 学習基盤 / Core、#257）"
  ]
}
*/
[[nodiscard]] SelfConsistencyDecision decide_by_agreement(const std::vector<std::string>& samples, double threshold);

} // namespace kadoka::shogi::ai_package
