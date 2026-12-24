#include "kadoka/league/payoff_niche.hpp"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {

namespace league = kadoka::league;

/* {
  "責務": {
    "g_checks": "成功した検証の件数を数える"
  }
} */
int g_checks = 0;

/* {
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
} */
void check(bool condition, const char* label) {
    ++g_checks;
    if (!condition) {
        throw std::runtime_error(label);
    }
}

/* {
  "責務": {
    "make_matrix": "IDと行優先の得点配列から得点行列を作る"
  },
  "引数": {
    "ids": "参加者IDの並び",
    "score": "行優先の得点配列"
  },
  "戻り値": "得点行列"
} */
league::PayoffMatrix make_matrix(std::vector<std::string> ids, std::vector<double> score) {
    league::PayoffMatrix matrix;
    matrix.ids = std::move(ids);
    matrix.score = std::move(score);
    return matrix;
}

/* {
  "責務": {
    "rock_paper_scissors": "勝つ確率0.7の巡回3者からなる得点行列を作る"
  },
  "戻り値": "循環する3者の得点行列"
} */
league::PayoffMatrix rock_paper_scissors(double win) {
    const double lose = 1.0 - win;
    /* 0 は 1 に勝ち、1 は 2 に勝ち、2 は 0 に勝つ。 */
    return make_matrix({"r", "p", "s"}, {0.5, win, lose, lose, 0.5, win, win, lose, 0.5});
}

/* {
  "責務": {
    "transitive_four": "強さが順序づけられた4者の得点行列を作る（推移的）"
  },
  "戻り値": "推移的な4者の得点行列"
} */
league::PayoffMatrix transitive_four() {
    std::vector<double> score(16);
    for (int i = 0; i < 4; ++i) {
        for (int j = 0; j < 4; ++j) {
            score[static_cast<std::size_t>(i * 4 + j)] = 0.5 + 0.1 * (i - j);
        }
    }
    return make_matrix({"a", "b", "c", "d"}, score);
}

/* {
  "責務": {
    "regular_tournament_five": "各者が次の2者に勝つ5者の巡回トーナメントの得点行列を作る"
  },
  "戻り値": "5者の得点行列"
} */
league::PayoffMatrix regular_tournament_five() {
    const std::size_t n = 5;
    std::vector<double> score(n * n, 0.5);
    for (std::size_t i = 0; i < n; ++i) {
        for (std::size_t j = 0; j < n; ++j) {
            if (i == j) {
                continue;
            }
            const std::size_t d = (j + n - i) % n;
            score[i * n + j] = (d == 1 || d == 2) ? 0.7 : 0.3;
        }
    }
    return make_matrix({"v", "w", "x", "y", "z"}, score);
}

/* {
  "責務": {
    "run_tests": "得点行列の循環検出、Nashニッチ、代表選びを検証する"
  },
  "副作用": {
    "g_checks": "各検証で増える"
  }
} */
void run_tests() {
    /* 巡回3者: 循環は1件で、推移性は0、Nash重みは一様になる。 */
    const league::PayoffMatrix rps = rock_paper_scissors(0.7);
    const league::NonTransitivityReport rps_report = league::analyze_non_transitivity(rps, {});
    check(rps_report.has_cycle, "rps has cycle");
    check(rps_report.total_triples == 1 && rps_report.cyclic_triples == 1, "rps triple counts");
    check(std::fabs(rps_report.transitivity) < 1e-12, "rps transitivity is zero");
    check(rps_report.cyclic_groups.size() == 1 && rps_report.cyclic_groups[0].size() == 3,
          "rps single strong component of three");

    const league::NicheResult rps_niche = league::find_game_theoretic_niche(rps);
    check(rps_niche.niche_ids.size() == 3, "rps niche is the whole population");
    for (double w : rps_niche.weights) {
        check(std::fabs(w - 1.0 / 3.0) < 1e-7, "rps Nash weight is uniform");
    }
    check(std::fabs(rps_niche.exploitability) < 1e-7, "rps exploitability is zero");

    /* 5者の巡回トーナメント: 三つ組は10、そのうち循環は5。Nash重みは全員1/5。 */
    const league::PayoffMatrix tour = regular_tournament_five();
    const league::NonTransitivityReport tour_report = league::analyze_non_transitivity(tour, {});
    check(tour_report.total_triples == 10, "tournament total triples");
    check(tour_report.cyclic_triples == 5, "tournament cyclic triples follow C(n,3) - sum C(w,2)");
    check(std::fabs(tour_report.transitivity - 0.5) < 1e-12, "tournament transitivity");
    const league::NicheResult tour_niche = league::find_game_theoretic_niche(tour);
    check(tour_niche.niche_ids.size() == 5, "tournament niche has all members");
    check(std::fabs(tour_niche.exploitability) < 1e-7, "tournament exploitability is zero");

    /* 推移的な4者: 循環は無く、Nashは最強の1者の純粋戦略になる。 */
    const league::PayoffMatrix trans = transitive_four();
    const league::NonTransitivityReport trans_report = league::analyze_non_transitivity(trans, {});
    check(!trans_report.has_cycle && trans_report.cyclic_groups.empty(), "transitive has no cycle");
    check(trans_report.cyclic_triples == 0 && std::fabs(trans_report.transitivity - 1.0) < 1e-12,
          "transitive has full transitivity");
    const league::NicheResult trans_niche = league::find_game_theoretic_niche(trans);
    check(trans_niche.niche_ids.size() == 1 && trans_niche.niche_ids[0] == "d",
          "transitive niche is the strongest pure strategy");
    check(std::fabs(trans_niche.weights[3] - 1.0) < 1e-7, "transitive weight on strongest");

    /* 閾値: 勝率0.52 の循環は、閾値0.05では辺にならず循環も出ない。 */
    const league::PayoffMatrix weak = rock_paper_scissors(0.52);
    check(league::analyze_non_transitivity(weak, {}).has_cycle, "weak cycle is visible without margin");
    league::NonTransitivityOptions margin;
    margin.win_margin = 0.05;
    check(!league::analyze_non_transitivity(weak, margin).has_cycle, "margin removes weak edges");
    check(league::analyze_non_transitivity(rps, margin).has_cycle, "margin keeps strong edges");

    /* 代表選び: 循環する3者のニッチでは評価値が最も高い者を選ぶ。同値は先の者を選ぶ。 */
    const league::NicheChampion champion = league::select_niche_champion(rps, rps_niche, {1500.0, 1600.0, 1550.0});
    check(champion.participant_id == "p" && champion.index == 1 && champion.rating == 1600.0,
          "champion is the highest rated niche member");
    const league::NicheChampion tie = league::select_niche_champion(rps, rps_niche, {1600.0, 1600.0, 1550.0});
    check(tie.participant_id == "r", "tie keeps the earlier participant");

    /* ニッチの外の参加者は評価値が高くても選ばない。 */
    const league::NicheChampion outside = league::select_niche_champion(trans, trans_niche, {9999.0, 0.0, 0.0, 1.0});
    check(outside.participant_id == "d", "outside-niche high rating is not selected");

    /* 不正な入力: 対称性、対角、値域、ID、大きさ、閾値、評価値。 */
    bool rejected = false;
    try {
        league::analyze_non_transitivity(make_matrix({"a", "b"}, {0.5, 0.6, 0.6, 0.5}), {});
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    check(rejected, "reject asymmetric pair sum");

    rejected = false;
    try {
        league::find_game_theoretic_niche(make_matrix({"a", "b"}, {0.4, 0.6, 0.4, 0.5}));
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    check(rejected, "reject non-0.5 diagonal");

    rejected = false;
    try {
        league::find_game_theoretic_niche(make_matrix({"a", "a"}, {0.5, 0.6, 0.4, 0.5}));
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    check(rejected, "reject duplicate id");

    rejected = false;
    try {
        league::find_game_theoretic_niche(make_matrix({"a", "b"}, {0.5, 1.2, -0.2, 0.5}));
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    check(rejected, "reject out of range score");

    rejected = false;
    try {
        league::find_game_theoretic_niche(make_matrix({"a", "b"}, {0.5, 0.6, 0.4}));
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    check(rejected, "reject size mismatch");

    rejected = false;
    try {
        league::NonTransitivityOptions bad;
        bad.win_margin = 0.5;
        league::analyze_non_transitivity(rps, bad);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    check(rejected, "reject margin at 0.5");

    rejected = false;
    try {
        league::select_niche_champion(rps, rps_niche, {1500.0, 1600.0});
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    check(rejected, "reject rating size mismatch");

    rejected = false;
    try {
        league::select_niche_champion(rps, rps_niche, {1500.0, NAN, 1550.0});
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    check(rejected, "reject non-finite rating");

    /* 乱数的だが固定の6者行列（線形合同法）で、Nash重みが非負・合計1・exploitability が0に近いことを確かめる。 */
    const std::size_t n = 6;
    std::vector<double> score(n * n, 0.5);
    std::uint32_t seed = 12345;
    for (std::size_t i = 0; i < n; ++i) {
        for (std::size_t j = i + 1; j < n; ++j) {
            seed = seed * 1664525u + 1013904223u;
            const double s = 0.2 + 0.6 * (static_cast<double>(seed >> 8) / static_cast<double>(1u << 24));
            score[i * n + j] = s;
            score[j * n + i] = 1.0 - s;
        }
    }
    const league::PayoffMatrix random = make_matrix({"a", "b", "c", "d", "e", "f"}, score);
    const league::NicheResult random_niche = league::find_game_theoretic_niche(random);
    double sum = 0.0;
    bool nonnegative = true;
    for (double w : random_niche.weights) {
        sum += w;
        nonnegative = nonnegative && w >= 0.0;
    }
    check(nonnegative && std::fabs(sum - 1.0) < 1e-9, "random Nash weights are a distribution");
    check(std::fabs(random_niche.exploitability) < 1e-7, "random exploitability is near zero");
    check(!random_niche.niche_ids.empty(), "random niche is non-empty");

    /* 対局結果からの得点行列と殿堂への登録を検証する。 */
    const std::vector<std::string> names = {"x", "y", "z"};
    std::vector<league::MatchOutcome> outcomes = {
        {"x", "y", 1.0}, {"x", "y", 0.5}, {"y", "z", 1.0}, {"z", "x", 1.0}, {"y", "x", 0.5}, {"z", "x", 0.0},
    };
    const league::PayoffMatrix built = league::build_payoff_matrix(names, outcomes);
    /* x対yは (1 + 0.5 + 0.5) / 3 = 2/3 で、y対xは 1/3 である。 */
    check(std::fabs(built.score[0 * 3 + 1] - 2.0 / 3.0) < 1e-12, "built x over y is the mean");
    check(std::fabs(built.score[1 * 3 + 0] - 1.0 / 3.0) < 1e-12, "built y over x is the complement");
    check(std::fabs(built.score[1 * 3 + 2] - 1.0) < 1e-12, "built y over z from one win");
    /* z対xは1勝1敗なので 0.5 である。 */
    check(std::fabs(built.score[2 * 3 + 0] - 0.5) < 1e-12, "built z over x from one win and one loss");
    check(std::fabs(built.score[0 * 3 + 0] - 0.5) < 1e-12, "built diagonal is one half");
    const league::PayoffMatrix built_cycle =
        league::build_payoff_matrix(names, {{"x", "y", 1.0}, {"y", "z", 1.0}, {"z", "x", 1.0}});
    check(league::analyze_non_transitivity(built_cycle, {}).has_cycle, "built matrix shows the cycle");

    bool rejected_missing_pair = false;
    try {
        league::build_payoff_matrix(names, {{"x", "y", 1.0}, {"y", "z", 1.0}});
    } catch (const std::invalid_argument&) {
        rejected_missing_pair = true;
    }
    check(rejected_missing_pair, "pair without games is rejected");

    bool rejected_bad_points = false;
    try {
        league::build_payoff_matrix(names, {{"x", "y", 0.7}, {"y", "z", 1.0}, {"x", "z", 1.0}});
    } catch (const std::invalid_argument&) {
        rejected_bad_points = true;
    }
    check(rejected_bad_points, "points other than 0, 0.5, 1 are rejected");

    bool rejected_self = false;
    try {
        league::build_payoff_matrix(names, {{"x", "x", 1.0}});
    } catch (const std::invalid_argument&) {
        rejected_self = true;
    }
    check(rejected_self, "self match is rejected");

    /* 殿堂には重複なく、登録順で追加されることを確かめる。 */
    league::HallOfFame hall;
    const std::vector<league::NicheChampion> first_round = {{"x", 0, 1500.0}, {"z", 2, 1400.0}};
    check(league::register_niche_champions(hall, first_round) == 2, "first registration adds two");
    const std::vector<league::NicheChampion> second_round = {{"x", 0, 1600.0}, {"y", 1, 1300.0}};
    check(league::register_niche_champions(hall, second_round) == 1, "duplicate champion is skipped");
    check(hall.member_ids.size() == 3 && hall.member_ids[2] == "y", "hall keeps order without duplicates");
    bool rejected_empty_champion = false;
    try {
        league::register_niche_champions(hall, {{"", 0, 1.0}});
    } catch (const std::invalid_argument&) {
        rejected_empty_champion = true;
    }
    check(rejected_empty_champion, "empty champion id is rejected");
}

} /* namespace */

int main() {
    try {
        run_tests();
    } catch (const std::exception& e) {
        std::fprintf(stderr, "payoff_niche_test failed: %s\n", e.what());
        return 1;
    }
    std::printf("payoff_niche_test: %d checks passed\n", g_checks);
    return 0;
}
