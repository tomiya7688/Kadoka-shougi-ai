#include "kadoka/memory/case_memory.hpp"

#include <cmath>
#include <iostream>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using kadoka::memory::AvoidedMove;
using kadoka::memory::CaseMemory;
using kadoka::memory::SimilarCase;
using kadoka::memory::similarity;

/* {
  "責務": {"require": "Releaseでも回帰条件を評価し、失敗理由を報告する"},
  "処理": ["条件が偽なら例外を送出する"],
  "引数": {"condition": "期待条件", "message": "失敗理由"},
  "戻り値": {},
  "エラー": {"runtime_error": "期待条件が偽の場合"}
} */
void require(const bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

/* {
  "責務": {"expect_invalid": "処理が不正入力として invalid_argument で拒否されることを確認する"},
  "処理": ["処理を実行する", "invalid_argument が送出されることを確認する"],
  "引数": {"action": "検査する処理", "message": "失敗理由"},
  "戻り値": {},
  "エラー": {"runtime_error": "拒否されない場合"}
} */
template <typename Action> void expect_invalid(const Action& action, const std::string& message) {
    try {
        action();
    } catch (const std::invalid_argument&) {
        return;
    }
    throw std::runtime_error(message);
}

/* {
  "責務": {"test_similarity": "コサイン類似度の値・符号・拒否条件を検証する"},
  "処理": ["同一・直交・反対向きの値を確認する", "長さ違い・空・非有限・ノルム0を拒否することを確認する"],
  "引数": {},
  "戻り値": {},
  "エラー": {"runtime_error": "期待と違う場合"}
} */
void test_similarity() {
    const std::vector<double> a{1.0, 0.0};
    const std::vector<double> b{0.0, 1.0};
    const std::vector<double> c{-1.0, 0.0};
    require(std::abs(similarity(a, a) - 1.0) < 1e-12, "identical vectors have similarity 1");
    require(std::abs(similarity(a, b)) < 1e-12, "orthogonal vectors have similarity 0");
    require(std::abs(similarity(a, c) + 1.0) < 1e-12, "opposite vectors have similarity -1");

    const std::vector<double> longer{1.0, 0.0, 0.0};
    const std::vector<double> zero{0.0, 0.0};
    const std::vector<double> bad{1.0, std::nan("")};
    expect_invalid([&] { similarity(a, longer); }, "dimension mismatch must be rejected");
    expect_invalid([&] { similarity(std::span<const double>{}, std::span<const double>{}); },
                   "empty features must be rejected");
    expect_invalid([&] { similarity(a, bad); }, "non-finite features must be rejected");
    expect_invalid([&] { similarity(a, zero); }, "zero norm must be rejected");
}

/* {
  "責務": {"test_record_merges_same_case": "同じ特徴・同じ手の再記録は件数を増やし、違う手は別事例にする"},
  "処理": ["同じ組を2回記録して件数2を確認する", "手が違う組を別事例として確認する"],
  "引数": {},
  "戻り値": {},
  "エラー": {"runtime_error": "期待と違う場合"}
} */
void test_record_merges_same_case() {
    CaseMemory memory;
    const std::vector<double> features{1.0, 2.0};
    memory.record(features, "7g7f");
    memory.record(features, "7g7f");
    memory.record(features, "2g2f");
    require(memory.cases().size() == 2, "same features and move merge into one case");
    require(memory.cases()[0].count == 2, "repeated record increments count");
    require(memory.cases()[0].avoided_move == "7g7f", "first case keeps its move");
    require(memory.cases()[1].count == 1, "new case starts with count 1");
}

/* {
  "責務": {"test_record_rejects_invalid": "記録時の不正入力と長さの不一致を拒否することを検証する"},
  "処理": ["空の特徴・非有限・空の手を拒否する", "既存事例と長さが違う特徴を拒否する"],
  "引数": {},
  "戻り値": {},
  "エラー": {"runtime_error": "拒否されない場合"}
} */
void test_record_rejects_invalid() {
    CaseMemory memory;
    expect_invalid([&] { memory.record(std::span<const double>{}, "7g7f"); }, "empty features rejected");
    const std::vector<double> nonfinite{std::nan(""), 1.0};
    expect_invalid([&] { memory.record(nonfinite, "7g7f"); }, "non-finite features rejected");
    const std::vector<double> features{1.0, 0.0};
    expect_invalid([&] { memory.record(features, ""); }, "empty move rejected");
    memory.record(features, "7g7f");
    const std::vector<double> longer{1.0, 0.0, 0.0};
    expect_invalid([&] { memory.record(longer, "2g2f"); }, "dimension mismatch with recorded cases rejected");
}

/* {
  "責務": {"test_find_similar_threshold": "しきい値以上の事例だけを類似度の高い順に選ぶことを検証する"},
  "処理": ["しきい値ちょうどの事例が含まれることを確認する", "類似度の降順で並ぶことを確認する", "しきい値を超える事例がなければ空を返すことを確認する"],
  "引数": {},
  "戻り値": {},
  "エラー": {"runtime_error": "期待と違う場合"}
} */
void test_find_similar_threshold() {
    CaseMemory memory;
    memory.record(std::vector<double>{1.0, 0.0}, "7g7f"); // 類似度 1
    memory.record(std::vector<double>{1.0, 1.0}, "2g2f"); // 類似度 約0.7071
    memory.record(std::vector<double>{0.0, 1.0}, "3g3f"); // 類似度 0
    const std::vector<double> query{1.0, 0.0};

    const std::vector<SimilarCase> strict = memory.find_similar(query, 1.0);
    require(strict.size() == 1 && strict[0].index == 0, "threshold 1.0 keeps only the identical case");

    const std::vector<SimilarCase> loose = memory.find_similar(query, 0.7);
    require(loose.size() == 2, "threshold 0.7 keeps two cases");
    require(loose[0].index == 0 && loose[1].index == 1, "similar cases are ordered by similarity descending");

    require(memory.find_similar(std::vector<double>{-1.0, 0.0}, 0.9).empty(),
            "a dissimilar query gets no similar case");
    expect_invalid([&] { memory.find_similar(query, 1.5); }, "threshold above 1 rejected");
    expect_invalid([&] { memory.find_similar(query, std::nan("")); }, "non-finite threshold rejected");
    require(CaseMemory{}.find_similar(query, 0.9).empty(), "empty memory returns no case");
}

/* {
  "責務": {"test_avoided_moves_counts": "似た事例の件数を手ごとに合計し、最小件数と件数順で並べることを検証する"},
  "処理": ["件数の多い手が先に並ぶことを確認する", "最小件数未満の手が除かれることを確認する", "同数は手の識別子の辞書順になることを確認する"],
  "引数": {},
  "戻り値": {},
  "エラー": {"runtime_error": "期待と違う場合"}
} */
void test_avoided_moves_counts() {
    CaseMemory memory;
    const std::vector<double> near{1.0, 0.0};
    const std::vector<double> also_near{1.0, 0.01};
    memory.record(near, "7g7f");
    memory.record(near, "7g7f");
    memory.record(also_near, "7g7f");
    memory.record(near, "2g2f");
    memory.record(near, "2g2f");
    memory.record(near, "9g9f");
    memory.record(std::vector<double>{0.0, 1.0}, "1g1f");
    memory.record(std::vector<double>{0.0, 1.0}, "1g1f");
    memory.record(std::vector<double>{0.0, 1.0}, "1g1f");

    const std::vector<AvoidedMove> moves = memory.avoided_moves(near, 0.9, 2);
    require(moves.size() == 2, "moves below min_count are dropped and dissimilar cases are ignored");
    require(moves[0].avoided_move == "7g7f" && moves[0].count == 3, "7g7f totals counts of similar cases");
    require(moves[1].avoided_move == "2g2f" && moves[1].count == 2, "2g2f is the second move");

    const std::vector<AvoidedMove> tied = memory.avoided_moves(near, 0.9, 1);
    require(tied.size() == 3, "min_count 1 keeps the single-count move");
    require(tied[2].avoided_move == "9g9f", "single-count move comes last");

    CaseMemory tie_memory;
    tie_memory.record(near, "8h8g");
    tie_memory.record(near, "2g2f");
    const std::vector<AvoidedMove> ordered = tie_memory.avoided_moves(near, 0.9, 1);
    require(ordered.size() == 2 && ordered[0].avoided_move == "2g2f" && ordered[1].avoided_move == "8h8g",
            "equal counts are ordered by move id");

    expect_invalid([&] { memory.avoided_moves(near, 0.9, 0); }, "min_count 0 rejected");
    require(memory.avoided_moves(std::vector<double>{-1.0, 0.0}, 0.9, 1).empty(),
            "an unknown position suggests no move to avoid");
}

} // namespace

/* {
  "責務": {"main": "局面記憶の純粋部分（類似度・記録・類似検索・避ける手の集計）を検証する"},
  "処理": ["各検証を順に実行する", "失敗があれば終了コード1を返す"],
  "引数": {},
  "戻り値": {"exit_code": "全検証が通れば0"},
  "エラー": {"runtime_error": "検証が失敗した場合は標準エラーへ理由を出して1を返す"}
} */
int main() {
    try {
        test_similarity();
        test_record_merges_same_case();
        test_record_rejects_invalid();
        test_find_similar_threshold();
        test_avoided_moves_counts();
    } catch (const std::exception& error) {
        std::cerr << "kadoka_case_memory_test: " << error.what() << '\n';
        return 1;
    }
    return 0;
}
