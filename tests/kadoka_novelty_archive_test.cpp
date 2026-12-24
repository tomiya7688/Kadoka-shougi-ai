#include "kadoka/exploration/novelty_archive.hpp"

#include <cmath>
#include <exception>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using kadoka::exploration::adjusted_threshold;
using kadoka::exploration::AdmissionDecision;
using kadoka::exploration::allows_direct_teacher_label;
using kadoka::exploration::BehaviorDescriptor;
using kadoka::exploration::novelty_score;
using kadoka::exploration::NoveltyArchive;
using kadoka::exploration::NoveltyCandidate;
using kadoka::exploration::NoveltyEntry;
using kadoka::exploration::NoveltyPolicy;
using kadoka::exploration::RelabelStatus;

/* {
  "責務": {
    "require": "Releaseでも回帰条件を評価し、失敗理由を報告する"
  },
  "処理": [
    "条件が偽なら例外を送出する"
  ],
  "引数": {
    "condition": "期待条件",
    "message": "失敗理由"
  },
  "戻り値": [],
  "エラー": {
    "runtime_error": "期待条件が偽の場合"
  }
} */
void require(const bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

/* {
  "責務": {
    "behavior": "2次元の挙動記述子を作る"
  },
  "処理": [
    "与えた2つの値を次元として並べる"
  ],
  "引数": {
    "x": "1次元目",
    "y": "2次元目"
  },
  "戻り値": {
    "behavior": "2次元の挙動"
  }
} */
BehaviorDescriptor behavior(const double x, const double y) {
    BehaviorDescriptor result;
    result.values = {x, y};
    return result;
}

/* {
  "責務": {
    "candidate": "挙動と勝率を持つ新規性評価の候補を作る"
  },
  "処理": [
    "IDと挙動と勝率を詰める"
  ],
  "引数": {
    "id": "個体ID",
    "b": "挙動",
    "win_rate": "勝率"
  },
  "戻り値": {
    "candidate": "評価候補"
  }
} */
NoveltyCandidate candidate(const std::string& id, const BehaviorDescriptor& b, const double win_rate) {
    NoveltyCandidate result;
    result.id = id;
    result.behavior = b;
    result.win_rate = win_rate;
    return result;
}

/* {
  "責務": {
    "test_novelty_score": "近傍平均・空参照・不正入力を検証する"
  },
  "処理": [
    "近傍の平均距離を確認する",
    "空参照と不正な入力を拒否するか確認する"
  ],
  "戻り値": [],
  "エラー": {
    "runtime_error": "期待と異なる場合"
  }
} */
void test_novelty_score() {
    const std::vector<BehaviorDescriptor> reference = {behavior(0.0, 0.0), behavior(1.0, 0.0), behavior(10.0, 0.0)};

    /* 候補 (0,0) から近い2件の距離は 0 と 1 なので平均は 0.5 */
    require(std::abs(novelty_score(behavior(0.0, 0.0), reference, 2) - 0.5) < 1e-12, "近傍2件の平均が違います");

    /* 近傍数が参照数より多い場合は全件の平均になる */
    require(std::abs(novelty_score(behavior(0.0, 0.0), reference, 10) - 11.0 / 3.0) < 1e-12,
            "参照が少ない時は全件で平均するべきです");

    require(novelty_score(behavior(3.0, 3.0), std::vector<BehaviorDescriptor>{}, 2) == 0.0,
            "空の参照の新規性は0であるべきです");

    bool rejected = false;
    try {
        (void)novelty_score(behavior(0.0, 0.0), reference, 0);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "neighbor_count=0 を拒否するべきです");

    rejected = false;
    try {
        (void)novelty_score(behavior(0.0, std::numeric_limits<double>::quiet_NaN()), reference, 2);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "非有限の候補を拒否するべきです");

    rejected = false;
    try {
        BehaviorDescriptor three_dim;
        three_dim.values = {0.0, 0.0, 0.0};
        (void)novelty_score(three_dim, reference, 2);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "次元数が違う候補を拒否するべきです");
}

/* {
  "責務": {
    "test_admission_ignores_win_rate": "採否が勝率ではなく新規性で決まることを検証する"
  },
  "処理": [
    "空のアーカイブへ初回を入れ、新規性0でも保存されることを確認する",
    "既存と同じ挙動で勝率1.0の個体は閾値未満として拒否されることを確認する",
    "遠い挙動で勝率0.0の個体は閾値以上として採用されることを確認する"
  ],
  "戻り値": [],
  "エラー": {
    "runtime_error": "期待と異なる場合"
  }
} */
void test_admission_ignores_win_rate() {
    NoveltyPolicy policy;
    policy.neighbor_count = 1;
    policy.admission_threshold = 0.5;
    NoveltyArchive archive(policy);

    const AdmissionDecision first = archive.offer(candidate("a", behavior(0.0, 0.0), 0.0), {});
    require(first.admitted && first.novelty == 0.0, "初回の個体は保存されるべきです");

    /* 勝率が高くても挙動が既存と同じなら新規性は0なので拒否する */
    const AdmissionDecision strong_same = archive.offer(candidate("b", behavior(0.0, 0.0), 1.0), {});
    require(!strong_same.admitted, "勝率が高いだけの既存と同じ挙動は拒否するべきです");

    /* 勝率が0でも挙動が離れていれば採用する */
    const AdmissionDecision weak_novel = archive.offer(candidate("c", behavior(3.0, 4.0), 0.0), {});
    require(weak_novel.admitted, "勝率が低くても新しい挙動は採用するべきです");
    require(std::abs(weak_novel.novelty - 5.0) < 1e-12, "新規性は近傍距離で計算するべきです");
    require(archive.entries().size() == 2, "採用数が保存数と一致するべきです");
    require(archive.entries()[1].win_rate == 0.0, "勝率は記録されるべきです");
}

/* {
  "責務": {
    "test_archive_invariants": "保存個体の不変条件と重複・集団の扱いを検証する"
  },
  "処理": [
    "保存個体が探索元で未再評価であることを確認する",
    "同じIDの再提示を拒否することを確認する",
    "集団の個体は参照に含まれるが保存されないことを確認する"
  ],
  "戻り値": [],
  "エラー": {
    "runtime_error": "期待と異なる場合"
  }
} */
void test_archive_invariants() {
    NoveltyPolicy policy;
    policy.neighbor_count = 1;
    policy.admission_threshold = 0.5;
    NoveltyArchive archive(policy);

    /* 最初の個体は空のアーカイブへの初回として保存される */
    (void)archive.offer(candidate("seed", behavior(0.0, 0.0), 0.5), {});

    /* 集団にある (5,5) は参照に入るので、(5,4.9) は近い個体があり新規性が閾値未満で拒否される */
    const std::vector<BehaviorDescriptor> population = {behavior(5.0, 5.0)};
    const AdmissionDecision near_population = archive.offer(candidate("near", behavior(5.0, 4.9), 0.5), population);
    require(!near_population.admitted, "集団に近い個体は閾値未満として拒否するべきです");
    require(archive.entries().size() == 1, "集団の個体は保存されないべきです");

    bool rejected = false;
    try {
        (void)archive.offer(candidate("seed", behavior(0.0, 0.0), 0.5), {});
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "重複IDを拒否するべきです");

    const auto& entry = archive.entries().front();
    require(entry.exploration_only, "保存個体は探索元に限定されるべきです");
    require(entry.relabel_status == RelabelStatus::pending, "保存直後の個体は未再評価であるべきです");
    require(!allows_direct_teacher_label(entry), "保存個体を教師ラベルへ直接使うべきではありません");

    /* 探索元限定でない個体だけが判定を通ることを確認する（判定関数の分岐の検証） */
    NoveltyEntry teacher_candidate = entry;
    teacher_candidate.exploration_only = false;
    require(allows_direct_teacher_label(teacher_candidate), "探索元限定でない個体は判定を通るべきです");
}

/* {
  "責務": {
    "test_capacity_replacement": "容量上限で最も低い新規性の個体だけを差し替えることを検証する"
  },
  "処理": [
    "容量2で2個を保存する",
    "低い新規性の候補は拒否する",
    "高い新規性の候補は最弱の個体と差し替える"
  ],
  "戻り値": [],
  "エラー": {
    "runtime_error": "期待と異なる場合"
  }
} */
void test_capacity_replacement() {
    NoveltyPolicy policy;
    policy.neighbor_count = 1;
    policy.admission_threshold = 0.0;
    policy.capacity = 2;
    NoveltyArchive archive(policy);

    /* 初回の (0,0) は新規性0で保存され、次の (1,0) は新規性1で保存される */
    (void)archive.offer(candidate("first", behavior(0.0, 0.0), 0.0), {});
    (void)archive.offer(candidate("second", behavior(1.0, 0.0), 0.0), {});
    require(archive.entries().size() == 2, "容量内では保存数が増えるべきです");

    /* (0,0) と同じ挙動は新規性0で、最弱の既存個体（新規性0）より高くないので差し替えない */
    const AdmissionDecision weak = archive.offer(candidate("weak", behavior(0.0, 0.0), 0.0), {});
    require(!weak.admitted && !weak.replaced_id.has_value(), "最弱より高くない個体は差し替えないべきです");

    /* (10,0) は近傍 (1,0) から距離9で新規性が高く、最弱の (0,0) と入れ替わる */
    const AdmissionDecision strong = archive.offer(candidate("strong", behavior(10.0, 0.0), 0.0), {});
    require(strong.admitted && strong.replaced_id.has_value(), "最弱より高い個体は差し替えるべきです");
    require(strong.replaced_id.value() == "first", "最弱の個体が差し替え対象になるべきです");
    require(archive.entries().size() == 2, "容量を超えてはいけません");
}

/* {
  "責務": {
    "test_threshold_adjustment": "採用率と目標の差から閾値を調整できることを検証する"
  },
  "処理": [
    "採用率が目標より高い時は閾値が上がることを確認する",
    "採用率が目標より低い時は閾値が下がり、下限で止まることを確認する",
    "提示が無い時と不正な入力を確認する"
  ],
  "戻り値": [],
  "エラー": {
    "runtime_error": "期待と異なる場合"
  }
} */
void test_threshold_adjustment() {
    NoveltyPolicy policy;
    policy.admission_threshold = 0.5;
    policy.target_admission_rate = 0.1;
    policy.adjustment_step = 0.1;

    /* 採用率1.0は目標0.1より0.9高いので、0.5 + 0.1 * 0.9 = 0.59 へ上がる */
    require(std::abs(adjusted_threshold(policy, 10, 10) - 0.59) < 1e-12, "採用率が高い時は閾値を上げるべきです");

    /* 採用率0は目標より0.1低いので 0.49 へ下がる */
    require(std::abs(adjusted_threshold(policy, 10, 0) - 0.49) < 1e-12, "採用率が低い時は閾値を下げるべきです");

    policy.min_threshold = 0.45;
    policy.admission_threshold = 0.45;
    require(std::abs(adjusted_threshold(policy, 10, 0) - 0.45) < 1e-12, "下限を下回らないべきです");

    require(std::abs(adjusted_threshold(policy, 0, 0) - 0.45) < 1e-12, "提示が無い時は閾値を変えないべきです");

    bool rejected = false;
    try {
        (void)adjusted_threshold(policy, 1, 2);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "採用数が提示数を超える入力を拒否するべきです");
}

/* {
  "責務": {
    "test_tune_threshold_updates_archive": "tune_threshold が直近の計数で閾値を更新し計数を戻すことを検証する"
  },
  "処理": [
    "全て採用された直近の結果を作る",
    "tune_threshold 後の閾値が上がることを確認する",
    "2回目は計数が空で変わらないことを確認する"
  ],
  "戻り値": [],
  "エラー": {
    "runtime_error": "期待と異なる場合"
  }
} */
void test_tune_threshold_updates_archive() {
    NoveltyPolicy policy;
    policy.neighbor_count = 1;
    policy.admission_threshold = 0.1;
    policy.target_admission_rate = 0.0;
    policy.adjustment_step = 0.1;
    NoveltyArchive archive(policy);

    (void)archive.offer(candidate("a", behavior(0.0, 0.0), 0.0), {});
    (void)archive.offer(candidate("b", behavior(5.0, 0.0), 0.0), {});
    archive.tune_threshold();
    require(std::abs(archive.policy().admission_threshold - 0.2) < 1e-12, "採用率1.0で閾値が上がるべきです");

    archive.tune_threshold();
    require(std::abs(archive.policy().admission_threshold - 0.2) < 1e-12, "計数が空なら閾値は変わらないべきです");
}

} /* namespace */

/* {
  "責務": {
    "main": "新規性アーカイブの各検証を順に実行し、失敗を終了コードで返す"
  },
  "処理": [
    "各テストを実行する",
    "例外が出たら理由を標準エラーへ出して1を返す"
  ],
  "戻り値": {
    "code": "全て成功なら0、失敗なら1"
  }
} */
int main() {
    try {
        test_novelty_score();
        test_admission_ignores_win_rate();
        test_archive_invariants();
        test_capacity_replacement();
        test_threshold_adjustment();
        test_tune_threshold_updates_archive();
    } catch (const std::exception& error) {
        std::cerr << "novelty_archive_test failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "novelty_archive_test passed\n";
    return 0;
}
