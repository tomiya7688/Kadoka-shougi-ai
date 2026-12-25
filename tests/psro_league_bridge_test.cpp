#include "kadoka/league/psro_bridge.hpp"

#include <cmath>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using kadoka::league::GameResult;
using kadoka::league::RatingHistoryEntry;
using kadoka::league::tallies_from_history;
using kadoka::psro::build_win_rate_matrix;
using kadoka::psro::PairTally;

/* {
  "責務": {
    "require": "条件が偽なら検証失敗を例外で報告する"
  },
  "処理": [
    "条件が偽なら std::runtime_error を投げる"
  ],
  "引数": {
    "condition": "期待条件",
    "message": "失敗理由"
  },
  "戻り値": [],
  "副作用": [],
  "エラー": [
    "期待条件が偽なら std::runtime_error"
  ]
} */
void require(const bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

/* {
  "責務": {
    "participant": "テスト用の ParticipantId を作る"
  },
  "処理": [
    "文字列を value に入れる"
  ],
  "引数": {
    "name": "個体の識別名"
  },
  "戻り値": "ParticipantId",
  "副作用": [],
  "エラー": []
} */
kadoka::best::ParticipantId participant(const std::string& name) {
    return kadoka::best::ParticipantId{name};
}

/* {
  "責務": {
    "game": "先手・後手と結果から履歴の1件を作る"
  },
  "処理": [
    "RatingHistoryEntry の参加者と結果を設定する"
  ],
  "引数": {
    "black": "先手の個体名",
    "white": "後手の個体名",
    "result": "先手視点の結果"
  },
  "戻り値": "履歴の1件",
  "副作用": [],
  "エラー": []
} */
RatingHistoryEntry game(const std::string& black, const std::string& white, const GameResult result) {
    RatingHistoryEntry entry;
    entry.black = participant(black);
    entry.white = participant(white);
    entry.result = result;
    return entry;
}

/* {
  "責務": {
    "expect_invalid": "関数が std::invalid_argument を送出するかを判定する"
  },
  "処理": [
    "関数を呼び、invalid_argument なら true を返す",
    "それ以外の例外は外へ送る"
  ],
  "引数": {
    "action": "検査する処理"
  },
  "戻り値": {
    "rejected": "invalid_argument が送出されたら true"
  },
  "副作用": [],
  "エラー": [
    "invalid_argument 以外の例外は再送出する"
  ]
} */
template <typename Action>
bool expect_invalid(Action action) {
    try {
        action();
    } catch (const std::invalid_argument&) {
        return true;
    }
    return false;
}

/* {
  "責務": {
    "test_collect": "先後の入替えと勝敗の振り分け、並び順、引き分けを検証する"
  },
  "処理": [
    "pool の添字順に組を集計する",
    "添字の小さい側を first として勝ち・負けが振り分けられることを確認する",
    "行列に変換して勝率が期待どおりになることを確認する"
  ],
  "引数": [],
  "戻り値": [],
  "副作用": [],
  "エラー": [
    "検証に失敗すると std::runtime_error"
  ]
} */
void test_collect() {
    const std::vector<kadoka::best::ParticipantId> pool{participant("A"), participant("B"), participant("C")};
    const std::vector<RatingHistoryEntry> history{
        game("A", "B", GameResult::black_win), // A が勝つ。first(A) の勝ち
        game("B", "A", GameResult::black_win), // 先手 B が勝つ。second(B) の勝ち
        game("A", "B", GameResult::draw),      // 引き分け
        game("C", "A", GameResult::white_win), // 後手 A が勝つ。first(A) の勝ち
        game("B", "C", GameResult::white_win), // 後手 C が勝つ。second(C) の勝ち
    };

    const auto tallies = tallies_from_history(history, pool);
    require(tallies.size() == 3, "組は (0,1) (0,2) (1,2) の3件になるはず");

    require(tallies[0].first == 0 && tallies[0].second == 1, "先頭の組は (0,1)");
    require(tallies[0].first_wins == 1 && tallies[0].second_wins == 1 && tallies[0].draws == 1,
            "(0,1) は first 勝ち1・second 勝ち1・引き分け1");
    require(tallies[1].first == 0 && tallies[1].second == 2, "次の組は (0,2)");
    require(tallies[1].first_wins == 1 && tallies[1].second_wins == 0 && tallies[1].draws == 0,
            "(0,2) は first 勝ち1");
    require(tallies[2].first == 1 && tallies[2].second == 2, "最後の組は (1,2)");
    require(tallies[2].first_wins == 0 && tallies[2].second_wins == 1 && tallies[2].draws == 0,
            "(1,2) は second 勝ち1");

    // 全組に対局があるので、勝率行列へ変換できる
    const auto matrix = build_win_rate_matrix(3, tallies);
    require(std::abs(matrix.at(0, 1) - 0.5) < 1e-9, "(0,1) の勝率は 0.5");
    require(std::abs(matrix.at(0, 2) - 1.0) < 1e-9, "A は C に全勝");
    require(std::abs(matrix.at(1, 2) - 0.0) < 1e-9, "B は C に全敗");

    // Pool の並びを変えると添字が変わり、組の first が小さい添字側になる
    const std::vector<kadoka::best::ParticipantId> reordered{participant("C"), participant("A"), participant("B")};
    const auto reordered_tallies = tallies_from_history(history, reordered);
    bool found_ab = false;
    for (const auto& tally : reordered_tallies) {
        if (tally.first == 1 && tally.second == 2) {
            found_ab = true;
            require(tally.first_wins == 1 && tally.second_wins == 1 && tally.draws == 1,
                    "並びを変えても A と B の勝敗は同じ（first は A）");
        }
    }
    require(found_ab, "並びを変えた後も A と B の組が存在する");

    // 空の履歴は空の集計になる
    require(tallies_from_history({}, pool).empty(), "空の履歴は空の集計");
}

/* {
  "責務": {
    "test_rejections": "不正な入力が std::invalid_argument で拒否されることを検証する"
  },
  "処理": [
    "pool の重複を拒否する",
    "pool に無い参加者の履歴を拒否する",
    "同一参加者同士の対局を拒否する"
  ],
  "引数": [],
  "戻り値": [],
  "副作用": [],
  "エラー": [
    "拒否されない場合は std::runtime_error"
  ]
} */
void test_rejections() {
    const std::vector<kadoka::best::ParticipantId> pool{participant("A"), participant("B")};

    require(expect_invalid([&] {
                (void)tallies_from_history({}, {participant("A"), participant("A")});
            }),
            "pool の重複は拒否");
    require(expect_invalid([&] {
                (void)tallies_from_history({game("A", "X", GameResult::draw)}, pool);
            }),
            "pool に無い参加者の履歴は拒否");
    require(expect_invalid([&] {
                (void)tallies_from_history({game("A", "A", GameResult::black_win)}, pool);
            }),
            "同一参加者同士の対局は拒否");
}

} /* namespace */

int main() {
    try {
        test_collect();
        test_rejections();
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    return 0;
}
