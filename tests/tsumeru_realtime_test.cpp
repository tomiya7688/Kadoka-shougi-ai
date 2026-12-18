// つめるやつの実時間の打切り（#196）を検証する。期限に達した証明探索と Engine は、時間を大きく超えずに BudgetExhausted・time_budget_exhausted で止まる。
#include "kadoka/position.hpp"
#include "kadoka/tsumeru/mate_proof.hpp"
#include "kadoka/tsumeru/tsumeru_engine.hpp"

#include <chrono>
#include <cstdint>
#include <stdexcept>
#include <string>

namespace {

using kadoka::shogi::Position;
using kadoka::tsumeru::ProofBudget;
using kadoka::tsumeru::ProofStatus;

// 循環を含み、深い N では証明に時間がかかる局面（#196 の実時間打切りの検査用。固定 SFEN 集合 cycle の局面）
const char* const kHeavy = "8k/6R2/9/6G2/9/9/9/9/K8 b - 1";

/* {
  "責務": { "require": "期待条件が偽なら失敗理由を付けて例外を投げる" },
  "引数": { "condition": "期待条件", "message": "失敗理由" },
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": { "std::runtime_error": "期待条件が偽" }
} */
void require(const bool condition, const std::string& message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

/* {
  "責務": { "elapsed_ms": "開始からの経過時間をミリ秒で返す" },
  "引数": { "start": "開始時刻" },
  "戻り値": { "ms": "経過ミリ秒" },
  "副作用": "なし",
  "エラー": "なし"
} */
long long elapsed_ms(const std::chrono::steady_clock::time_point start) {
    return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count();
}

/* {
  "責務": { "test_proof_deadline_stops_search": "実時間の期限に達した証明探索が、ノード上限より前に BudgetExhausted で止まる" },
  "処理": ["ノード上限を十分大きく、期限を 30ms にして N=9 の証明を調べる", "状態が BudgetExhausted で、経過時間が上限より十分短いことを確かめる"],
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": { "std::runtime_error": "期待と違う" }
} */
void test_proof_deadline_stops_search() {
    const Position root = Position::from_sfen(kHeavy);
    ProofBudget budget{1000000000ULL};
    const auto start = std::chrono::steady_clock::now();
    budget.deadline = start + std::chrono::milliseconds(30);
    const auto result = kadoka::tsumeru::prove_mate_in(root, 9, budget);
    const long long elapsed = elapsed_ms(start);
    require(result.status == ProofStatus::BudgetExhausted, "期限に達した証明は BudgetExhausted のはず");
    require(elapsed < 5000, "期限 30ms の証明が 5 秒を超えた");
}

/* {
  "責務": { "test_engine_time_limit_is_real_time": "時間制限つきの Engine は、制限時間を大きく超えずに time_budget_exhausted で止まる" },
  "処理": ["ノード上限と証明の予算を大きくし、制限時間を 50ms にして平手で探索する", "停止理由が time_budget_exhausted、または完了（found）で、経過時間が 5 秒未満であることを確かめる"],
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": { "std::runtime_error": "期待と違う" }
} */
void test_engine_time_limit_is_real_time() {
    kadoka::tsumeru::TsumeruEngineConfig config;
    config.node_limit = 1000000;
    config.proof_budget.node_limit = 1000000000ULL;
    kadoka::tsumeru::TsumeruEngine engine(config);
    const Position root = Position::from_sfen(kHeavy);
    kadoka::shogi::SearchLimits limits;
    limits.time_limit = std::chrono::milliseconds(50);
    const auto start = std::chrono::steady_clock::now();
    const auto result = engine.search(root, limits);
    const long long elapsed = elapsed_ms(start);
    require(result.info.find("stop=time_budget_exhausted") != std::string::npos,
            "時間制限つきの探索は time_budget_exhausted で止まるはず: " + result.info);
    require(elapsed < 5000, "時間制限 50ms の探索が 5 秒を超えた");
}

} // namespace

/* {
  "責務": { "main": "実時間の打切りの検査をすべて実行する" },
  "戻り値": { "exit_code": "成功なら 0" },
  "副作用": "標準出力に結果を書く（失敗時は例外で終了する）",
  "エラー": "検査が失敗すると std::runtime_error で終了する"
} */
int main() {
    test_proof_deadline_stops_search();
    test_engine_time_limit_is_real_time();
    return 0;
}
