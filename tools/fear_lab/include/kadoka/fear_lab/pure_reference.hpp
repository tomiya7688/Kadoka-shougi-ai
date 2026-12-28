#pragma once

/* {
  "責務": "[Pure / Reference: 恐れの各技法を、他の恐れの部品に頼らない単独の参照実装（pure_*_v1）として提供し、統合版との突き合わせに使う]",
  "依存": "[標準ライブラリのみ]"
} */

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>

namespace kadoka::fear_lab {

/* {
  "責務": "[PureReferenceId: 参照実装の技法の識別子（#376 の Pure / Reference の6件）を表す]",
  "値": "[ScariestResponse: pure_scariest_response_v1] [FearAmplification: pure_fear_amplification_v1] [EscapeValue: pure_escape_value_v1]",
  "[UnknownFear": "pure_unknown_fear_v1] [FearSearch: pure_fear_search_v1] [CatastropheAversion: pure_catastrophe_aversion_v1]"
} */
enum class PureReferenceId : std::uint8_t {
    ScariestResponse,
    FearAmplification,
    EscapeValue,
    UnknownFear,
    FearSearch,
    CatastropheAversion,
};

/* {
  "責務": "[PureReferenceManifest: 参照実装の共通 manifest（#317 の必須項目のうち本実装に関係する項目）をまとめる]",
  "フィールド": "[machine_name: 機械名（pure_*_v1、表示名は付けない）] [technique_id: 技法の識別子] [implementation_version: 実装の版（1以上）]",
  "[helper_components": "使ってよい補助部品（本実装は空）] [forbidden_components: 使ってはいけない統合版の部品]",
  "[deterministic": "同じ入力に同じ出力を返すか（常に true）]"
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
  "責務": "[PureReferenceParams: 参照実装の調整値をまとめる（既定値は各フィールドの初期化子で、paranoia 1.0・安全 0.0・破滅 0.5。参照実装の検査用）]",
  "フィールド": "[paranoia: 恐れの強さ（有限で0以上）] [safe_threshold: 安全とみなす評価の下限（[-1,1]）] [catastrophe_threshold: 破滅とみなし始める危険度（[0,1)）]"
} */
struct PureReferenceParams {
    // 恐れの強さ（有限で0以上）
    double paranoia = 1.0;
    // 安全とみなす評価の下限（[-1,1]）
    double safe_threshold = 0.0;
    // 破滅とみなし始める危険度（[0,1)）
    double catastrophe_threshold = 0.5;
};

/* {
  "責務": "[PureReferenceResult: 参照実装の出力（値と代表の応手の添字）をまとめる]",
  "フィールド": "[value: 技法の値（[0,1]）] [index: 代表の応手の添字]"
} */
struct PureReferenceResult {
    // 技法の値（[0,1]）
    double value = 0.0;
    // 代表の応手の添字
    std::size_t index = 0;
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
  "責務": "[pure_reference_evaluate: 応手評価の列から、技法の参照実装の値と代表の応手を求める]",
  "処理": "[1: 応手が空・非有限・paranoia/閾値が範囲外なら invalid_argument] [2: 識別子ごとの式で値を求める（他の恐れの部品を呼ばない）] [3: 値は [0,1] に頭打ちにする]",
  "引数": "[id: 技法の識別子] [replies: 応手ごとの評価（手番側から見て高いほど良い、[-1,1]）] [params: 調整値]",
  "戻り値": "[result: 値と代表の応手の添字]",
  "副作用": "[なし]",
  "エラー": "[応手が空・非有限、paranoia が非有限または負、safe_threshold が [-1,1] の外、catastrophe_threshold が [0,1) の外はいずれも invalid_argument]"
} */
[[nodiscard]] PureReferenceResult pure_reference_evaluate(PureReferenceId id, std::span<const double> replies,
                                                          const PureReferenceParams& params);

} // namespace kadoka::fear_lab
