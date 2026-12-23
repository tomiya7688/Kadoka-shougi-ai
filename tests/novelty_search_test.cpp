#include "kadoka/novelty/novelty_search.hpp"

#include <cmath>
#include <cstdio>
#include <limits>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

namespace novelty = kadoka::novelty;

// 実行した検証の件数。成功した検査だけを数える。
int g_checks = 0;

/*
{
  "責務": {
    "check": "1件の検証結果を数え、失敗時は理由付きで例外にする"
  },
  "引数": {
    "condition": "成立を期待する条件",
    "label": "失敗時に表示する検証名"
  },
  "副作用": {
    "g_checks": "検証件数を1増やす"
  },
  "エラー": {
    "runtime_error": "条件が偽のとき"
  }
}
*/
void check(bool condition, const char* label) {
    ++g_checks;
    if (!condition)
        throw std::runtime_error(std::string("check failed: ") + label);
}

/*
{
  "責務": {
    "near": "2つの倍精度値が許容誤差内で等しいか判定する"
  },
  "引数": {
    "a": "比較値",
    "b": "比較値",
    "tolerance": "許容誤差"
  },
  "戻り値": {
    "equal": "許容誤差内ならtrue"
  }
}
*/
bool near(double a, double b, double tolerance = 1e-9) {
    return std::fabs(a - b) <= tolerance;
}

/*
{
  "責務": {
    "throws_invalid_argument": "処理が std::invalid_argument を投げるかを判定する"
  },
  "引数": {
    "action": "実行する処理"
  },
  "戻り値": {
    "thrown": "invalid_argument が投げられたときtrue"
  },
  "副作用": {
    "なし": "例外は呼び出し元へ渡さず、判定だけを返す"
  }
}
*/
template <typename Action> bool throws_invalid_argument(Action action) {
    try {
        action();
    } catch (const std::invalid_argument&) {
        return true;
    }
    return false;
}

/*
{
  "責務": {
    "check_distance": "ユークリッド距離の値・対称性・入力検証を確認する"
  },
  "処理": [
    "3-4-5の直角三角形で距離が5になることを確認する",
    "引数の順序を入れ替えても同じ値になることを確認する",
    "空、次元不一致、非有限値を拒否することを確認する"
  ],
  "副作用": {
    "g_checks": "検証件数を増やす"
  },
  "エラー": {
    "runtime_error": "期待と異なるとき"
  }
}
*/
void check_distance() {
    const novelty::BehaviorVector origin{0.0, 0.0};
    const novelty::BehaviorVector point{3.0, 4.0};
    check(near(novelty::behavior_distance(origin, point), 5.0), "3-4-5 distance is 5");
    check(near(novelty::behavior_distance(point, origin), 5.0), "distance is symmetric");
    check(near(novelty::behavior_distance(point, point), 0.0), "distance to self is 0");

    check(throws_invalid_argument([&] { static_cast<void>(novelty::behavior_distance({}, origin)); }),
          "empty vector is rejected");
    check(throws_invalid_argument([&] { static_cast<void>(novelty::behavior_distance({1.0}, origin)); }),
          "dimension mismatch is rejected");
    const novelty::BehaviorVector nan_vector{std::numeric_limits<double>::quiet_NaN(), 0.0};
    check(throws_invalid_argument([&] { static_cast<void>(novelty::behavior_distance(nan_vector, origin)); }),
          "NaN is rejected");
    const novelty::BehaviorVector inf_vector{std::numeric_limits<double>::infinity(), 0.0};
    check(throws_invalid_argument([&] { static_cast<void>(novelty::behavior_distance(inf_vector, origin)); }),
          "infinity is rejected");
}

/*
{
  "責務": {
    "check_novelty_score": "近傍平均距離、近傍数の扱い、並び順非依存、検証を確認する"
  },
  "処理": [
    "近傍2個の平均距離を確認する",
    "近傍数が参照数を超えたとき全参照の平均になることを確認する",
    "参照の並び順を変えても同じ値になることを確認する",
    "近傍数0、空の参照集合を拒否することを確認する"
  ],
  "副作用": {
    "g_checks": "検証件数を増やす"
  },
  "エラー": {
    "runtime_error": "期待と異なるとき"
  }
}
*/
void check_novelty_score() {
    // 1次元の参照集合 {0, 1, 3, 10}
    const std::vector<novelty::BehaviorVector> reference{{0.0}, {1.0}, {3.0}, {10.0}};
    const novelty::BehaviorVector same{0.0};

    // 距離は 0, 1, 3, 10。近傍2個は 0 と 1 で平均 0.5
    check(near(novelty::novelty_score(same, reference, 2), 0.5), "mean of 2 nearest distances");
    // 近傍3個は 0, 1, 3 で平均 4/3
    check(near(novelty::novelty_score(same, reference, 3), 4.0 / 3.0), "mean of 3 nearest distances");
    // 近傍数が参照数を超えるときは全参照の平均 14/4
    check(near(novelty::novelty_score(same, reference, 10), 3.5), "neighbor count is clamped to reference size");

    // 候補5の距離は 5, 4, 2, 5。近傍2個は 2 と 4 で平均 3
    check(near(novelty::novelty_score({5.0}, reference, 2), 3.0), "candidate away from reference");

    // 参照の並び順を変えても近傍平均は変わらない
    const std::vector<novelty::BehaviorVector> shuffled{{10.0}, {3.0}, {0.0}, {1.0}};
    check(near(novelty::novelty_score(same, shuffled, 2), 0.5), "score does not depend on reference order");

    check(throws_invalid_argument([&] { static_cast<void>(novelty::novelty_score(same, reference, 0)); }),
          "neighbor_count 0 is rejected");
    check(throws_invalid_argument(
              [&] { static_cast<void>(novelty::novelty_score(same, std::vector<novelty::BehaviorVector>{}, 2)); }),
          "empty reference is rejected");
}

/*
{
  "責務": {
    "check_archive": "閾値による追加、厳密比較、空アーカイブの扱い、入力検証を確認する"
  },
  "処理": [
    "空のアーカイブへの最初の候補は必ず追加されスコアが省略されることを確認する",
    "閾値以下の候補は追加されないことを確認する",
    "閾値と等しいスコアの候補は追加されないことを確認する",
    "閾値を超える候補だけが追加順に保持されることを確認する",
    "負の閾値、近傍数0、次元不一致の提示を拒否することを確認する"
  ],
  "副作用": {
    "g_checks": "検証件数を増やす"
  },
  "エラー": {
    "runtime_error": "期待と異なるとき"
  }
}
*/
void check_archive() {
    // 閾値1.5、近傍2個でアーカイブを作る
    novelty::NoveltyArchive archive(1.5, 2);
    check(archive.entries().empty(), "new archive is empty");
    check(!archive.score({0.0}).has_value(), "empty archive has no score");

    const auto first = archive.offer({0.0});
    check(first.added && !first.score.has_value(), "first candidate is always added");

    // {1} のスコアは {0} との距離1で、閾値1.5以下なので追加されない
    const auto near_one = archive.offer({1.0});
    check(!near_one.added && near_one.score.has_value() && near(*near_one.score, 1.0),
          "candidate under threshold is not added");

    // {3} のスコアは距離3で閾値を超えるので追加される
    const auto far_three = archive.offer({3.0});
    check(far_three.added && near_one.score.has_value() && near(*far_three.score, 3.0),
          "candidate over threshold is added");

    // {2} は {0} と {3} との距離 2 と 1 の平均 1.5 で、閾値と等しいので追加されない
    const auto equal_two = archive.offer({2.0});
    check(!equal_two.added && equal_two.score.has_value() && near(*equal_two.score, 1.5),
          "candidate equal to threshold is not added");

    // {10} は {0} と {3} との距離 10 と 7 の平均 8.5 で追加される
    const auto ten = archive.offer({10.0});
    check(ten.added && ten.score.has_value() && near(*ten.score, 8.5), "far candidate is added");

    check(archive.entries().size() == 3, "archive keeps accepted candidates only");
    check(near(archive.entries()[0][0], 0.0) && near(archive.entries()[1][0], 3.0) &&
              near(archive.entries()[2][0], 10.0),
          "archive keeps insertion order");

    // 次元が違う候補は例外になり、アーカイブを変更しない
    check(throws_invalid_argument([&] { archive.offer({1.0, 2.0}); }), "dimension mismatch is rejected");
    check(archive.entries().size() == 3, "rejected offer does not change archive");

    check(throws_invalid_argument([&] { novelty::NoveltyArchive(-0.1, 2); }), "negative threshold is rejected");
    check(throws_invalid_argument([&] { novelty::NoveltyArchive(std::numeric_limits<double>::quiet_NaN(), 2); }),
          "NaN threshold is rejected");
    check(throws_invalid_argument([&] { novelty::NoveltyArchive(1.0, 0); }), "neighbor_count 0 is rejected");
    check(novelty::NoveltyArchive(0.0, 1).entries().empty(), "zero threshold is allowed");
}

} // namespace

/*
{
  "責務": {
    "main": "新規性スコアとアーカイブの検証を実行し、結果を終了コードで返す"
  },
  "戻り値": {
    "exit_code": "全検証が成功すれば0、失敗すれば1"
  },
  "副作用": {
    "標準出力・標準エラー": "結果または失敗理由を表示する"
  }
}
*/
int main() {
    try {
        check_distance();
        check_novelty_score();
        check_archive();
        if (g_checks < 20)
            throw std::runtime_error("expected at least 20 checks");
    } catch (const std::exception& error) {
        std::fprintf(stderr, "novelty_search_test: FAIL: %s\n", error.what());
        return 1;
    }
    std::printf("novelty_search_test: PASS %d checks\n", g_checks);
    return 0;
}
