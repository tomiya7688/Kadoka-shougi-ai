#pragma once
/* {
  "責務": "[Pure / Reference: 十字架のロザリオ（#388）の保険評価の6件を、統合版（insurance_policy）に頼らない単独の参照実装（pure_*_v1）として提供し、統合版との突き合わせに使う]",
  "依存": "[標準ライブラリと insurance_policy.hpp の型のみ]"
} */

#include "kadoka/insurance/insurance_policy.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string_view>

namespace kadoka::insurance {

/* {
  "責務": "[PureReferenceId: 参照実装の技法の識別子（#388 の Pure / Reference の6件）を表す]",
  "値": "[RecoveryValue: pure_recovery_value_v1] [RecoveryDiversity: pure_recovery_diversity_v1] [InsuranceCoverage: pure_insurance_coverage_v1] [UninsuredTail: pure_uninsured_tail_v1] [InsurancePremium: pure_insurance_premium_v1] [InsuredSelector: pure_insured_selector_v1]",
  "副作用": "[なし]",
  "エラー": "[なし]"
} */
enum class PureReferenceId : std::uint8_t {
    RecoveryValue,
    RecoveryDiversity,
    InsuranceCoverage,
    UninsuredTail,
    InsurancePremium,
    InsuredSelector,
};

/* {
  "責務": "[PureReferenceManifest: 参照実装の共通 manifest（#317 の必須項目のうち本実装に関係する項目）をまとめる]",
  "フィールド": "[machine_name: 機械名（pure_*_v1、表示名は付けない）] [technique_id: 技法の識別子] [implementation_version: 実装の版（1以上）] [helper_components: 使ってよい補助部品（本実装は空）] [forbidden_components: 使ってはいけない統合版の部品] [deterministic: 同じ入力に同じ出力を返すか（常に true）]",
  "副作用": "[なし]",
  "エラー": "[なし]"
} */
struct PureReferenceManifest {
    // 機械名（pure_*_v1）
    std::string_view machine_name;
    // 技法の識別子
    std::string_view technique_id;
    // 実装の版（1以上）
    int implementation_version = 1;
    // 使ってよい補助部品（本実装は空）
    std::string_view helper_components;
    // 使ってはいけない統合版の部品
    std::string_view forbidden_components;
    // 同じ入力に同じ出力を返すか
    bool deterministic = true;
};

/* {
  "責務": "[pure_reference_manifest: 技法の参照実装の manifest を返す]",
  "処理": "[1: 識別子ごとに固定の manifest を返す]",
  "引数": "[id: 技法の識別子]",
  "戻り値": "[manifest: 参照実装の manifest（静的な領域）]",
  "副作用": "[なし]",
  "エラー": "[未知の識別子は invalid_argument]"
} */
[[nodiscard]] const PureReferenceManifest& pure_reference_manifest(PureReferenceId id);

/* {
  "責務": "[pure_reference_from_machine_name: 機械名から参照実装の識別子を引く]",
  "処理": "[1: 6件の機械名と文字列を比較する] [2: 一致した識別子を返し、無ければ nullopt]",
  "引数": "[machine_name: 機械名（pure_*_v1）]",
  "戻り値": "[id: 一致した識別子。無ければ nullopt]",
  "副作用": "[なし]",
  "エラー": "[なし]"
} */
[[nodiscard]] std::optional<PureReferenceId> pure_reference_from_machine_name(std::string_view machine_name);

/* {
  "責務": "[pure_reference_value: 候補手1手の入力から、技法の参照実装の値を単独の式で求める（統合版の関数を呼ばない）]",
  "処理": "[1: 入力と重みと経路の上限を検査する] [2: 事故ごとに技法の式を当てはめ、事故の質量で重み付けして合計する] [3: 補償外の質量は切り捨て分を含め1で頭打ちにする] [4: 保険料は内訳の合計、保険つき評価は基準評価と補償・保険料・補償外の式で求める]",
  "引数": "[id: 技法の識別子] [candidate: 候補手の入力] [weights: 保険つき評価の重み] [max_routes: 復旧経路の上限（1以上）]",
  "戻り値": "[value: 技法の値。RecoveryValue は cp、RecoveryDiversity・InsuranceCoverage・UninsuredTail は [0,1]、InsurancePremium は cp、InsuredSelector は保険つき評価（cp）]",
  "副作用": "[なし]",
  "エラー": "[入力・重み・上限が範囲外または非有限、未知の識別子は invalid_argument]",
  "補足": "[統合版 build_policy と突き合わせる検査用。式は統合版と同じ仕様だが、実装は独立させてある]"
} */
[[nodiscard]] double pure_reference_value(PureReferenceId id, const CandidateInput& candidate,
                                          const InsuranceWeights& weights, std::size_t max_routes);

} // namespace kadoka::insurance
