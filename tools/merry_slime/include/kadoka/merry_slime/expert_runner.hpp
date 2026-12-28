#pragma once

// {
//   責務: [賢者メリースライムの専門AI実行器（ExpertRunner）を提供する。予算配分（BudgetPlan）に従って専門AIを宣言順に1つずつ実行し、完了した根の評価だけを集める。時間・ノードの超過、例外、未登録、出力の不整合は失敗として記録する（Issue #443、#498）],
//   依存: [kadoka/merry_slime/budget_plan.hpp（BudgetPlan・ExpertShare）] [kadoka/merry_slime/evidence_fusion.hpp（ExpertSpec・RootEvidence・EvidenceStatus）] [標準ライブラリのみ],
//   補足: [取消の実行は含まない。超過は専門AIが返す自己申告の時間とノード数で判定し、実行中の強制停止は行わない（取消契約の実装は未実装。Issue #498）。共通時計で実行時間を計測して記録するが、判定には使わない。個々の公式AIの adapter は未接続]
// }

#include "kadoka/merry_slime/budget_plan.hpp"
#include "kadoka/merry_slime/common_clock.hpp"
#include "kadoka/merry_slime/evidence_fusion.hpp"

#include <cstdint>
#include <functional>
#include <span>
#include <string>
#include <vector>

namespace kadoka::merry_slime {

// {
//   責務: [ExpertCallResult: 専門AI1回の実行が返す根の評価と、使った時間・ノード数を保持する],
//   フィールド: [evidences: 根の評価の列（expert_id は実行した専門AIと一致している必要がある）] [elapsed_ms: 使った時間（ミリ秒、0以上の有限値）] [nodes_used: 使ったノード数]
// }
struct ExpertCallResult {
    std::vector<RootEvidence> evidences;
    double elapsed_ms = 0.0;
    std::uint64_t nodes_used = 0;
};

// {
//   責務: [ExpertCall: 専門AI1回の実行関数の型。割り当て（時間・ノード数）を受け取り、結果を返す],
//   引数: [share: 専門AIへの割り当て（識別子・時間・ノード数）],
//   戻り値: [ExpertCallResult: 実行結果],
//   補足: [例外を送出すると、その専門AIは Failed として記録される]
// }
using ExpertCall = std::function<ExpertCallResult(const ExpertShare& share)>;

// {
//   責務: [ExpertRunRecord: 1つの専門AIの実行結果（完了状態・理由・使った時間とノード数・評価の件数・共通時計で計測した時間）を保持する],
//   フィールド: [expert_id: 専門AIの識別子] [status: 完了状態（Completed・TimedOut・Failed）] [reason: 超過または失敗の理由（完了時は空）]
//              [elapsed_ms: 専門AIが自己申告した使った時間（判定に使う）] [nodes_used: 使ったノード数] [evidence_count: 採用した根の評価の件数（完了時のみ）]
//              [measured_ms: 共通時計で計った実行関数の呼び出しの前後の差（テレメトリ。判定には使わない）]
// }
struct ExpertRunRecord {
    std::string expert_id;
    EvidenceStatus status = EvidenceStatus::Failed;
    std::string reason;
    double elapsed_ms = 0.0;
    std::uint64_t nodes_used = 0;
    std::size_t evidence_count = 0;
    double measured_ms = 0.0;
};

// {
//   責務: [ExpertRunReport: 全専門AIの実行記録と、完了した専門AIの根の評価を保持する],
//   フィールド: [records: 割り当ての宣言順に並んだ実行記録] [evidences: 完了した専門AIの根の評価（宣言順）。統合（fuse_root_evidence）にそのまま渡せる]
// }
struct ExpertRunReport {
    std::vector<ExpertRunRecord> records;
    std::vector<RootEvidence> evidences;
};

// {
//   責務: [ExpertRunner: 登録された専門AIの実行関数を、予算配分に従って宣言順に実行し、結果を集める],
//   補足: [同じ入力と同じ実行関数なら、結果は常に同じ順序で並ぶ（逐次実行のため）。wall-clock の並列再現は保証しない]
// }
class ExpertRunner {
  public:
    // {
    //   責務: [register_expert: 専門AIの宣言と実行関数を登録する],
    //   処理: [1: 宣言の識別子・系統・版が空でないことを確かめる] [2: 取消可能で、費用が0以上の有限値であることを確かめる]
    //         [3: 実行関数が空でないことを確かめる] [4: 識別子が既存の登録と重複しないことを確かめる] [5: 登録する],
    //   引数: [spec: 専門AIの宣言] [call: 実行関数],
    //   戻り値: [なし],
    //   副作用: [登録一覧に1件追加する],
    //   エラー: [宣言の不正・取消不可・実行関数の空・識別子の重複は invalid_argument]
    // }
    void register_expert(ExpertSpec spec, ExpertCall call);

    // {
    //   責務: [run: 予算配分の割り当てに従って専門AIを宣言順に実行し、完了した根の評価だけを集める。実時間の計測には実時間の時計（SteadyClock）を使う],
    //   処理: [1: 実時間の時計を作り、run(plan, clock) に委ねる],
    //   引数: [plan: 予算配分（BudgetPlanner の結果）],
    //   戻り値: [report: 実行記録と、完了した専門AIの根の評価],
    //   副作用: [登録された実行関数を呼ぶ（実行関数の副作用は呼び出し側の責任）],
    //   エラー: [個々の専門AIの失敗は例外にせず記録する。例外は送出しない]
    // }
    [[nodiscard]] ExpertRunReport run(const BudgetPlan& plan) const;

    // {
    //   責務: [run: 指定した時計で計測しながら、予算配分の割り当てに従って専門AIを宣言順に実行し、完了した根の評価だけを集める],
    //   処理: [1: 割り当てごとに登録を探す（無ければ Failed）] [2: 実行関数の呼び出しの前後の時刻を時計で読み、measured_ms とする]
    //         [3: 例外は Failed とする] [4: 返した時間が無効なら Failed とする] [5: 評価の expert_id が一致しなければ Failed とする]
    //         [6: 時間超過は TimedOut、ノード超過も TimedOut とし、その評価は採用しない] [7: 完了した評価だけを集める],
    //   引数: [plan: 予算配分（BudgetPlanner の結果）] [clock: 計測に使う共通時計],
    //   戻り値: [report: 実行記録と、完了した専門AIの根の評価],
    //   副作用: [登録された実行関数を呼ぶ（実行関数の副作用は呼び出し側の責任）],
    //   エラー: [個々の専門AIの失敗は例外にせず記録する。例外は送出しない]
    //   補足: [判定は従来どおり自己申告の elapsed_ms で行う。measured_ms は記録のみ。共通時計による強制停止は取消契約（#498）の後に扱う]
    // }
    [[nodiscard]] ExpertRunReport run(const BudgetPlan& plan, const Clock& clock) const;

  private:
    // {
    //   責務: [Registered: 登録された専門AIの宣言と実行関数の組を保持する],
    //   フィールド: [spec: 専門AIの宣言] [call: 実行関数]
    // }
    struct Registered {
        ExpertSpec spec;
        ExpertCall call;
    };

    // {
    //   責務: [find: 識別子から登録を探す],
    //   処理: [1: 登録を宣言順に調べる] [2: 一致する登録があればそれを返す],
    //   引数: [id: 専門AIの識別子],
    //   戻り値: [登録へのポインタ。無ければ nullptr],
    //   副作用: [なし],
    //   エラー: [なし]
    // }
    [[nodiscard]] const Registered* find(const std::string& id) const;

    std::vector<Registered> experts_;
};

} // namespace kadoka::merry_slime
