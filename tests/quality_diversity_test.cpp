#include "kadoka/quality_diversity/elite_archive.hpp"

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <limits>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

namespace qd = kadoka::qd;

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
    if (!condition) {
        throw std::runtime_error(std::string("check failed: ") + label);
    }
}

/*
{
  "責務": {
    "near": "2つの浮動小数点数が許容誤差内で一致するか判定する"
  },
  "引数": {
    "a": "比較する値",
    "b": "比較する値",
    "tolerance": "許容誤差"
  },
  "戻り値": {
    "equal": "差の絶対値が許容誤差以下ならtrue"
  },
  "副作用": {
    "なし": "外部状態を使わない"
  }
}
*/
bool near(double a, double b, double tolerance = 1e-12) {
    return std::fabs(a - b) <= tolerance;
}

/*
{
  "責務": {
    "standard_axes": "テストで使う2軸の格子（攻撃度 4分割、物質重視 2分割）を作る"
  },
  "戻り値": {
    "axes": "軸定義"
  },
  "副作用": {
    "なし": "外部状態を使わない"
  }
}
*/
std::vector<qd::BehaviorAxis> standard_axes() {
    return {
        qd::BehaviorAxis{"aggressive_defensive", 0.0, 1.0, 4},
        qd::BehaviorAxis{"material_positional", 0.0, 1.0, 2},
    };
}

/*
{
  "責務": {
    "check_grid_binning": "等幅分割、端の寄せ方、混合基数のセル番号と逆変換を検証する"
  },
  "処理": [
    "全セル数が分割数の積になることを確かめる",
    "範囲の両端と中間値の添字を確かめる",
    "範囲外の値が端の添字へ寄ることを確かめる",
    "セル番号と添字の往復が一致することを確かめる"
  ],
  "副作用": {
    "g_checks": "検証件数を増やす"
  }
}
*/
void check_grid_binning() {
    const auto axes = standard_axes();
    check(qd::validate_behavior_axes(axes) == 8, "cell count is 4 * 2");

    const std::vector<double> low{0.0, 0.0};
    const std::vector<double> high{1.0, 1.0};
    check(qd::behavior_cell_of(axes, low) == 0, "min corner is cell 0");
    check(qd::behavior_cell_of(axes, high) == 7, "max corner is the last cell");

    // 0.5 は4分割の2番目の境界。添字は2になる
    const std::vector<double> middle{0.5, 0.9};
    check(qd::behavior_cell_of(axes, middle) == 2 * 2 + 1, "mixed radix cell for (2, 1)");

    // 範囲外は端へ寄せる
    const std::vector<double> outside{-3.0, 7.0};
    check(qd::behavior_cell_of(axes, outside) == 0 * 2 + 1, "out of range values clamp to edges");

    for (std::uint64_t cell = 0; cell < 8; ++cell) {
        const auto coordinates = qd::behavior_cell_coordinates(axes, cell);
        check(coordinates.size() == 2, "coordinate count matches axes");
        const std::uint64_t rebuilt = coordinates[0] * 2 + coordinates[1];
        check(rebuilt == cell, "coordinates round trip to the same cell");
    }
}

/*
{
  "責務": {
    "expect_invalid": "関数がinvalid_argumentを投げることを確かめる"
  },
  "引数": {
    "label": "検証名",
    "action": "実行して例外を期待する処理"
  },
  "副作用": {
    "g_checks": "検証件数を1増やす"
  },
  "エラー": {
    "runtime_error": "例外が投げられなかったとき"
  }
}
*/
template <typename Action> void expect_invalid(const char* label, Action action) {
    ++g_checks;
    try {
        action();
    } catch (const std::invalid_argument&) {
        return;
    }
    throw std::runtime_error(std::string("expected invalid_argument: ") + label);
}

/*
{
  "責務": {
    "check_validation": "格子定義と記述子の不正入力がinvalid_argumentで拒否されることを検証する"
  },
  "処理": [
    "軸の空、名前の空、範囲の逆転・非有限、分割数0、セル数のオーバーフローを確かめる",
    "記述子の次元違い、非有限値、範囲外のセル番号、空IDや非有限な強さを確かめる"
  ],
  "副作用": {
    "g_checks": "検証件数を増やす"
  }
}
*/
void check_validation() {
    expect_invalid("empty axes", [] { static_cast<void>(qd::validate_behavior_axes({})); });
    expect_invalid("empty axis name", [] {
        std::vector<qd::BehaviorAxis> axes{{"", 0.0, 1.0, 2}};
        static_cast<void>(qd::validate_behavior_axes(axes));
    });
    expect_invalid("min equals max", [] {
        std::vector<qd::BehaviorAxis> axes{{"x", 1.0, 1.0, 2}};
        static_cast<void>(qd::validate_behavior_axes(axes));
    });
    expect_invalid("non finite min", [] {
        std::vector<qd::BehaviorAxis> axes{{"x", std::numeric_limits<double>::quiet_NaN(), 1.0, 2}};
        static_cast<void>(qd::validate_behavior_axes(axes));
    });
    expect_invalid("range width overflows", [] {
        std::vector<qd::BehaviorAxis> axes{{"x", -1e308, 1e308, 2}};
        static_cast<void>(qd::validate_behavior_axes(axes));
    });
    expect_invalid("zero bins", [] {
        std::vector<qd::BehaviorAxis> axes{{"x", 0.0, 1.0, 0}};
        static_cast<void>(qd::validate_behavior_axes(axes));
    });
    expect_invalid("cell count overflows", [] {
        const std::uint32_t big = 0xFFFFFFFFu;
        std::vector<qd::BehaviorAxis> axes{{"a", 0.0, 1.0, big}, {"b", 0.0, 1.0, big}, {"c", 0.0, 1.0, big}};
        static_cast<void>(qd::validate_behavior_axes(axes));
    });

    const auto axes = standard_axes();
    const std::vector<double> short_descriptor{0.1};
    expect_invalid("descriptor dimension mismatch",
                   [&] { static_cast<void>(qd::behavior_cell_of(axes, short_descriptor)); });
    const std::vector<double> nan_descriptor{0.1, std::numeric_limits<double>::quiet_NaN()};
    expect_invalid("non finite descriptor", [&] { static_cast<void>(qd::behavior_cell_of(axes, nan_descriptor)); });
    expect_invalid("cell out of range", [&] { static_cast<void>(qd::behavior_cell_coordinates(axes, 8)); });

    qd::EliteArchive archive(axes);
    const std::vector<double> ok{0.1, 0.1};
    expect_invalid("empty individual id", [&] { archive.insert("", 1.0, ok); });
    expect_invalid("non finite fitness", [&] { archive.insert("a", std::numeric_limits<double>::infinity(), ok); });
    expect_invalid("elite_at out of range", [&] { static_cast<void>(archive.elite_at(8)); });
    expect_invalid("non finite fitness floor",
                   [&] { qd::EliteArchive bad(axes, qd::ArchiveOptions{std::numeric_limits<double>::infinity()}); });
}

/*
{
  "責務": {
    "check_elite_replacement": "同じセルでは強い個体だけが残り、同じ強さでは先の個体が残ることを検証する"
  },
  "処理": [
    "空のセルに added が返ることを確かめる",
    "より強い個体で replaced が返り、弱い個体は kept_incumbent になることを確かめる",
    "同じ強さは先に入った個体を残すことを確かめる"
  ],
  "副作用": {
    "g_checks": "検証件数を増やす"
  }
}
*/
void check_elite_replacement() {
    qd::EliteArchive archive(standard_axes());
    const std::vector<double> cell_zero{0.05, 0.05};

    check(archive.insert("weak", 1500.0, cell_zero) == qd::InsertOutcome::added, "empty cell is added");
    check(archive.insert("strong", 1600.0, cell_zero) == qd::InsertOutcome::replaced, "stronger replaces");
    check(archive.insert("weaker", 1550.0, cell_zero) == qd::InsertOutcome::kept_incumbent, "weaker is kept out");
    check(archive.insert("tie", 1600.0, cell_zero) == qd::InsertOutcome::kept_incumbent, "tie keeps incumbent");

    const auto elite = archive.elite_at(0);
    check(elite.has_value(), "cell 0 holds an elite");
    check(elite->individual_id == "strong", "strongest individual remains");
    check(near(elite->fitness, 1600.0), "fitness is kept");
    check(archive.occupied_cells() == 1, "one occupied cell");

    // 置き換えられた個体のIDは外れるので、別のセルへ再投入できる
    const std::vector<double> cell_far{0.95, 0.95};
    check(archive.insert("weak", 1400.0, cell_far) == qd::InsertOutcome::added, "replaced id is free for reuse");

    // 保存中のIDを別のセルへ投入すると二重保存になるため拒否する
    expect_invalid("id stored in another cell", [&] { archive.insert("strong", 2000.0, cell_far); });
}

/*
{
  "責務": {
    "check_metrics": "被覆率、QDスコア、記述子の多様性、一覧の順序を検証する"
  },
  "処理": [
    "被覆率が埋まったセル数の割合になることを確かめる",
    "QDスコアが fitness_floor を引いた強さの総和になることを確かめる",
    "記述子の多様性が正規化距離の平均になることを確かめる",
    "elites がセル番号の昇順で返ることを確かめる"
  ],
  "副作用": {
    "g_checks": "検証件数を増やす"
  }
}
*/
void check_metrics() {
    const auto axes = standard_axes();
    qd::EliteArchive archive(axes, qd::ArchiveOptions{1000.0});

    check(near(archive.descriptor_diversity(), 0.0), "empty archive has zero diversity");
    check(near(archive.coverage(), 0.0), "empty archive has zero coverage");

    // 投入順と逆順のセル番号で入れ、一覧がセル番号の昇順になることも確かめる
    archive.insert("far", 1700.0, std::vector<double>{1.0, 1.0}); // cell 7
    check(near(archive.descriptor_diversity(), 0.0), "single elite has zero diversity");
    archive.insert("origin", 1600.0, std::vector<double>{0.0, 0.0}); // cell 0

    const auto listed = archive.elites();
    check(listed.size() == 2, "two elites are listed");
    check(listed[0].cell == 0 && listed[1].cell == 7, "elites are sorted by cell");

    check(near(archive.coverage(), 2.0 / 8.0), "coverage is occupied / total");
    check(near(archive.qd_score(), (1700.0 - 1000.0) + (1600.0 - 1000.0)), "qd score subtracts floor");

    // 正規化距離は (1,1) 対 (0,0) で sqrt(1 + 1) になる。唯一の組なので平均も同じ
    check(near(archive.descriptor_diversity(), std::sqrt(2.0)), "diversity is normalized distance");

    archive.insert("middle", 1650.0, std::vector<double>{0.5, 0.0}); // cell 4 (aggressive index 2, material index 0)
    const double expected_mean = (std::sqrt(2.0) + std::sqrt(0.25 + 0.0) + std::sqrt(0.25 + 1.0)) / 3.0;
    check(near(archive.descriptor_diversity(), expected_mean), "diversity is the mean over all pairs");
}

/*
{
  "責務": {
    "check_determinism": "同じ投入順なら同じ保存結果と指標になることを検証する"
  },
  "処理": [
    "同じ投入列を2つの保存庫へ入れ、一覧と指標を比べる"
  ],
  "副作用": {
    "g_checks": "検証件数を増やす"
  }
}
*/
void check_determinism() {
    const auto axes = standard_axes();
    qd::EliteArchive first(axes);
    qd::EliteArchive second(axes);
    const std::vector<std::vector<double>> points{{0.1, 0.2}, {0.9, 0.9}, {0.1, 0.2}, {0.6, 0.1}, {0.55, 0.45}};
    const std::vector<double> fitness{1500.0, 1700.0, 1500.0, 1600.0, 1600.0};
    for (std::size_t i = 0; i < points.size(); ++i) {
        const std::string id = "p" + std::to_string(i);
        first.insert(id, fitness[i], points[i]);
        second.insert(id, fitness[i], points[i]);
    }
    const auto a = first.elites();
    const auto b = second.elites();
    check(a.size() == b.size(), "same number of elites");
    for (std::size_t i = 0; i < a.size(); ++i) {
        check(a[i].individual_id == b[i].individual_id && a[i].cell == b[i].cell, "same elite per cell");
    }
    check(near(first.qd_score(), second.qd_score()), "same qd score");
    check(near(first.descriptor_diversity(), second.descriptor_diversity()), "same diversity");
}

} // namespace

int main() {
    try {
        check_grid_binning();
        check_validation();
        check_elite_replacement();
        check_metrics();
        check_determinism();
        std::printf("quality_diversity_test: %d checks passed\n", g_checks);
        return 0;
    } catch (const std::exception& error) {
        std::fprintf(stderr, "quality_diversity_test: %s\n", error.what());
        return 1;
    }
}
