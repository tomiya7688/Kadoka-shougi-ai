#include "kadoka/ai_package/self_consistency_vote.hpp"

#include <cmath>
#include <cstddef>
#include <iostream>
#include <limits>
#include <string>
#include <vector>

using namespace kadoka::shogi::ai_package;

namespace {

int g_assertions = 0;
int g_failures = 0;

/*
{
  "責務": {
    "expect": "条件を1件の検証として数え、失敗を行番号つきで標準エラーへ出す"
  },
  "引数": {
    "condition": "検証する条件",
    "text": "条件の文字列",
    "line": "呼び出し行"
  },
  "副作用": {
    "標準エラー": "失敗時に診断行を書く"
  }
}
*/
void expect(bool condition, const char* text, int line) {
    ++g_assertions;
    if (!condition) {
        ++g_failures;
        std::cerr << "FAIL line " << line << ": " << text << "\n";
    }
}

#define EXPECT(condition) expect((condition), #condition, __LINE__)

/*
{
  "責務": {
    "expect_vote_error": "関数を実行し、投げられた多数決の例外の種別が期待どおりかを検証する"
  },
  "処理": [
    "1: 関数を実行する",
    "2: SelfConsistencyVoteErrorが投げられたら種別を比べる",
    "3: 投げられなければ失敗とする"
  ],
  "引数": {
    "fn": "実行する関数（戻り値は捨てられる）",
    "expected": "期待する失敗の種別",
    "line": "呼び出し行"
  },
  "副作用": {
    "標準エラー": "失敗時に診断行を書く"
  }
}
*/
template <typename Fn> void expect_vote_error(Fn fn, SelfConsistencyVoteErrorCode expected, int line) {
    ++g_assertions;
    try {
        fn();
    } catch (const SelfConsistencyVoteError& error) {
        if (error.code() == expected) {
            return;
        }
        ++g_failures;
        std::cerr << "FAIL line " << line << ": 失敗の種別が違います " << to_string(error.code()) << "\n";
        return;
    }
    ++g_failures;
    std::cerr << "FAIL line " << line << ": 例外が投げられませんでした\n";
}

#define EXPECT_VOTE_ERROR(fn, code) expect_vote_error([&]() { static_cast<void>(fn); }, (code), __LINE__)

/*
{
  "責務": {
    "check_vote_counting": "票の数え方と同点の順序が決定的であることを検証する"
  },
  "処理": [
    "1: 票数の多い順に並ぶことを確かめる",
    "2: 同数は候補手の文字列の昇順になることを確かめる",
    "3: 入力の順序を変えても結果が同じであることを確かめる"
  ],
  "副作用": {
    "標準エラー": "失敗時に診断行を書く"
  }
}
*/
void check_vote_counting() {
    const std::vector<std::string> samples{"7g7f", "2g2f", "7g7f", "3c3d", "2g2f", "8h2b+"};
    const std::vector<VoteTally> tallies = count_votes(samples);
    EXPECT(tallies.size() == 4);
    if (tallies.size() == 4) {
        // 2g2f と 7g7f は同数2票で、文字列の昇順に並ぶ。
        EXPECT(tallies[0].move == "2g2f" && tallies[0].votes == 2);
        EXPECT(tallies[1].move == "7g7f" && tallies[1].votes == 2);
        EXPECT(tallies[2].move == "3c3d" && tallies[2].votes == 1);
        EXPECT(tallies[3].move == "8h2b+" && tallies[3].votes == 1);
    }

    // 同じ票を別の順序で渡しても、同じ並びになる。
    const std::vector<std::string> reversed{"8h2b+", "2g2f", "3c3d", "7g7f", "2g2f", "7g7f"};
    const std::vector<VoteTally> again = count_votes(reversed);
    EXPECT(again.size() == tallies.size());
    for (std::size_t i = 0; i < again.size() && i < tallies.size(); ++i) {
        EXPECT(again[i].move == tallies[i].move);
        EXPECT(again[i].votes == tallies[i].votes);
    }

    EXPECT(count_votes({}).empty());
}

/*
{
  "責務": {
    "check_agreement": "一致度が最多得票の割合になることを検証する"
  },
  "処理": [
    "1: 全員一致は1になることを確かめる",
    "2: 3票中2票一致は2/3になることを確かめる",
    "3: 得票が空なら0になることを確かめる"
  ],
  "副作用": {
    "標準エラー": "失敗時に診断行を書く"
  }
}
*/
void check_agreement() {
    EXPECT(agreement_ratio(count_votes({"7g7f", "7g7f", "7g7f"})) == 1.0);
    const double two_of_three = agreement_ratio(count_votes({"7g7f", "2g2f", "7g7f"}));
    EXPECT(std::fabs(two_of_three - 2.0 / 3.0) < 1e-12);
    EXPECT(agreement_ratio({}) == 0.0);
}

/*
{
  "責務": {
    "check_adoption": "一致度と閾値の比較で採用が決まることを検証する"
  },
  "処理": [
    "1: 閾値以上なら採用し、最多得票の手を返すことを確かめる",
    "2: 閾値未満なら採用しないことを確かめる",
    "3: 閾値ちょうどは採用することを確かめる",
    "4: 同点では候補手の昇順で先のものを選ぶことを確かめる"
  ],
  "副作用": {
    "標準エラー": "失敗時に診断行を書く"
  }
}
*/
void check_adoption() {
    // 4票中3票一致（0.75）。閾値0.75ちょうどは採用する。
    const std::vector<std::string> samples{"7g7f", "7g7f", "2g2f", "7g7f"};
    const SelfConsistencyDecision adopted = decide_by_agreement(samples, 0.75);
    EXPECT(adopted.adopted);
    EXPECT(adopted.move == "7g7f");
    EXPECT(adopted.agreement == 0.75);
    EXPECT(adopted.total == 4);
    EXPECT(adopted.tallies.size() == 2);

    // 閾値を超えると採用しない。
    const SelfConsistencyDecision rejected = decide_by_agreement(samples, 0.8);
    EXPECT(!rejected.adopted);
    EXPECT(rejected.move == "7g7f");
    EXPECT(rejected.agreement == 0.75);

    // 2票ずつの同点は、昇順で先の手を最多得票として返す。採用は一致度（0.5）で決まる。
    const SelfConsistencyDecision tie = decide_by_agreement({"7g7f", "2g2f", "7g7f", "2g2f"}, 0.5);
    EXPECT(tie.adopted);
    EXPECT(tie.move == "2g2f");
    EXPECT(tie.agreement == 0.5);

    // 閾値1は全員一致だけを採用する。
    EXPECT(!decide_by_agreement({"7g7f", "2g2f"}, 1.0).adopted);
    EXPECT(decide_by_agreement({"7g7f", "7g7f"}, 1.0).adopted);
}

/*
{
  "責務": {
    "check_rejections": "不正な入力が構造化された例外で拒否されることを検証する"
  },
  "処理": [
    "1: 空のサンプルを拒否することを確かめる",
    "2: 空の候補手を拒否することを確かめる",
    "3: NaN・0以下・1超の閾値を拒否することを確かめる",
    "4: 失敗の種別の文字列が安定していることを確かめる"
  ],
  "副作用": {
    "標準エラー": "失敗時に診断行を書く"
  }
}
*/
void check_rejections() {
    EXPECT_VOTE_ERROR(decide_by_agreement({}, 0.5), SelfConsistencyVoteErrorCode::EmptySamples);
    EXPECT_VOTE_ERROR(decide_by_agreement({"7g7f", ""}, 0.5), SelfConsistencyVoteErrorCode::EmptyMove);
    EXPECT_VOTE_ERROR(count_votes({""}), SelfConsistencyVoteErrorCode::EmptyMove);
    EXPECT_VOTE_ERROR(decide_by_agreement({"7g7f"}, std::numeric_limits<double>::quiet_NaN()),
                      SelfConsistencyVoteErrorCode::InvalidThreshold);
    EXPECT_VOTE_ERROR(decide_by_agreement({"7g7f"}, 0.0), SelfConsistencyVoteErrorCode::InvalidThreshold);
    EXPECT_VOTE_ERROR(decide_by_agreement({"7g7f"}, -0.1), SelfConsistencyVoteErrorCode::InvalidThreshold);
    EXPECT_VOTE_ERROR(decide_by_agreement({"7g7f"}, 1.5), SelfConsistencyVoteErrorCode::InvalidThreshold);

    EXPECT(to_string(SelfConsistencyVoteErrorCode::EmptySamples) == "EmptySamples");
    EXPECT(to_string(SelfConsistencyVoteErrorCode::EmptyMove) == "EmptyMove");
    EXPECT(to_string(SelfConsistencyVoteErrorCode::InvalidThreshold) == "InvalidThreshold");
}

} // namespace

/*
{
  "責務": {
    "main": "多数決の検査群を実行し、結果を終了コードで返す"
  },
  "処理": [
    "1: 票の数え方、一致度、採用、不正入力の順に検査する",
    "2: 失敗が1つでもあれば1を返す"
  ],
  "戻り値": {
    "exit_code": "成功なら0、失敗なら1"
  },
  "副作用": {
    "標準出力・標準エラー": "結果行を書く"
  }
}
*/
int main() {
    check_vote_counting();
    check_agreement();
    check_adoption();
    check_rejections();

    if (g_failures != 0) {
        std::cerr << "FAILED: " << g_failures << " of " << g_assertions << " checks\n";
        return 1;
    }
    std::cout << "PASS: " << g_assertions << " checks\n";
    return 0;
}
