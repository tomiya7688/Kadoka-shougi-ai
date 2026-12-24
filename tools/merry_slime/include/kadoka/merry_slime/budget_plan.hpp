#pragma once

// {
//   責務: [賢者メリースライムの探索予算の配分を表す型と、残り時間・ノード数を専門AIへ比例配分する純粋関数を提供する（Issue #443）],
//   依存: [kadoka/merry_slime/evidence_fusion.hpp（ExpertSpec）] [標準ライブラリのみ],
//   補足: [最終確定分（reserve）を先に確保し、残りを重みに比例して専門AIへ割り当てる。実行・取消・最後の完了結果への復帰は含まない]
// }

#include "kadoka/merry_slime/evidence_fusion.hpp"

#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace kadoka::merry_slime {

// {
//   責務: [BudgetRequest: 1手の探索に残っている時間・ノード数と、最終確定のために予約する分を保持する],
//   フィールド: [remaining_ms: 残り時間（ミリ秒、0以上の有限値）] [remaining_nodes: 残りノード数]
//              [reserve_ms: 最終確定に予約する時間（0以上、remaining_ms以下）] [reserve_nodes: 最終確定に予約するノード数（remaining_nodes以下）]
// }
struct BudgetRequest {
    double remaining_ms = 0.0;
    std::uint64_t remaining_nodes = 0;
    double reserve_ms = 0.0;
    std::uint64_t reserve_nodes = 0;
};

// {
//   責務: [ExpertShare: 1つの専門AIに割り当てた時間とノード数を保持する],
//   フィールド: [expert_id: 専門AIの識別子] [time_ms: 割り当て時間（ミリ秒）] [nodes: 割り当てノード数]
// }
struct ExpertShare {
    std::string expert_id;
    double time_ms = 0.0;
    std::uint64_t nodes = 0;
};

// {
//   責務: [BudgetPlan: 専門AIごとの割り当てと、予約した最終確定分を保持する],
//   フィールド: [shares: 専門AIごとの割り当て（入力の宣言順）] [reserve_ms: 予約時間] [reserve_nodes: 予約ノード数]
// }
struct BudgetPlan {
    std::vector<ExpertShare> shares;
    double reserve_ms = 0.0;
    std::uint64_t reserve_nodes = 0;
};

// {
//   責務: [plan_expert_budget: 残り予算から最終確定分を予約し、残りを重みに比例して専門AIへ配分する],
//   処理: [1: 予算要求の値（有限・非負・予約が残り以下）を検査する] [2: 専門AIの宣言と重みを検査する（取消可能・識別子は空不可で一意・重みは有限かつ正）]
//         [3: 残り時間から予約を引いた分を重みの比で割る] [4: 残りノード数から予約を引いた分を重みの比で割り、小数は切り捨てる],
//   引数: [request: 予算要求] [experts: 専門AIの宣言列] [weights: 専門AIごとの配分の重み（experts と同じ長さ）],
//   戻り値: [plan: 専門AIごとの割り当てと予約。割り当ての合計は残りから予約を引いた値を超えない],
//   副作用: [なし],
//   エラー: [残り・予約が不正、宣言の識別子が空または重複、取消不可、重みの個数不一致・非有限・0以下の場合 invalid_argument]
// }
[[nodiscard]] BudgetPlan plan_expert_budget(const BudgetRequest& request, std::span<const ExpertSpec> experts,
                                            std::span<const double> weights);

} // namespace kadoka::merry_slime
