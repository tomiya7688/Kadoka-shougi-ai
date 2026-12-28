#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace kadoka::mining {

// {
//   責務: [SafetyVerdict: 安全判定の結果（安全または危険）を表す],
//   フィールド: [safe: 安全と判定した] [unsafe: 危険と判定した]
// }
enum class SafetyVerdict : std::uint8_t { safe, unsafe };

// {
//   責務: [MistakeKind: 安全判定と後続評価の不一致の種類を表す],
//   フィールド: [none: 一致した] [false_negative: 安全と判定したが後続評価では危険だった]
//              [false_positive: 危険と判定したが後続評価では安全だった]
// }
enum class MistakeKind : std::uint8_t { none, false_negative, false_positive };

// {
//   責務: [MistakePriority: 再学習候補の優先度を表す],
//   フィールド: [high: 優先して再学習する] [normal: 通常の候補として扱う]
// }
enum class MistakePriority : std::uint8_t { high, normal };

// {
//   責務: [SampleProvenance: 判定した元サンプルの出所を、識別子の組で表す],
//   フィールド: [dataset_id: データセットID] [dataset_revision: データセットの版] [sample_id: サンプルID]
// }
struct SampleProvenance {
    std::string dataset_id;
    std::string dataset_revision;
    std::string sample_id;
};

// {
//   責務: [JudgementCase: 1サンプルの安全判定と後続評価の結果を表す],
//   フィールド: [provenance: 元サンプルの出所] [predicted: 安全判定の結果]
//              [observed: 後続評価の結果] [observed_confidence: 後続評価の信頼度（0以上1以下）]
// }
struct JudgementCase {
    SampleProvenance provenance;
    SafetyVerdict predicted = SafetyVerdict::safe;
    SafetyVerdict observed = SafetyVerdict::safe;
    double observed_confidence = 0.0;
};

// {
//   責務: [MistakeThresholds: 収集する信頼度の下限と高優先度の下限を設定する],
//   フィールド: [min_confidence: 収集に必要な後続評価の信頼度の下限]
//              [high_priority_confidence: false negative を高優先度にする信頼度の下限],
//   補足: [既定値は仮の値で、実測の後続評価で較正する（#71）]
// }
struct MistakeThresholds {
    double min_confidence = 0.6;           // 仮の値: #71
    double high_priority_confidence = 0.9; // 仮の値: #71
};

// {
//   責務: [CollectedMistake: 収集した不一致の1件と、その優先度を表す],
//   フィールド: [provenance: 元サンプルの出所] [kind: 不一致の種類] [priority: 再学習の優先度]
//              [observed_confidence: 後続評価の信頼度]
// }
struct CollectedMistake {
    SampleProvenance provenance;
    MistakeKind kind = MistakeKind::none;
    MistakePriority priority = MistakePriority::normal;
    double observed_confidence = 0.0;
};

// {
//   責務: [CollectionResult: 収集結果と件数の内訳を保持する],
//   フィールド: [mistakes: 収集した不一致（出所の順に整列）] [agreed: 一致したサンプル数]
//              [skipped_low_confidence: 信頼度が閾値未満で収集しなかったサンプル数]
// }
struct CollectionResult {
    std::vector<CollectedMistake> mistakes;
    std::size_t agreed = 0;
    std::size_t skipped_low_confidence = 0;
};

// {
//   責務: [classify_mistake: 安全判定と後続評価の組から不一致の種類を決める],
//   処理: [1: 一致なら none を返す] [2: 安全判定が安全で後続が危険なら false_negative を返す]
//        [3: 安全判定が危険で後続が安全なら false_positive を返す],
//   引数: [predicted: 安全判定の結果] [observed: 後続評価の結果],
//   戻り値: [kind: 不一致の種類]
// }
MistakeKind classify_mistake(SafetyVerdict predicted, SafetyVerdict observed);

// {
//   責務: [collect_mistakes: 判定結果から再学習候補を収集し、優先度を付ける],
//   処理: [1: 閾値と入力の値域を検査する] [2: 出所の重複を拒否する] [3: 各サンプルを分類し、信頼度で収集するか決める]
//        [4: 出所の順に整列する],
//   引数: [cases: 判定結果の一覧] [thresholds: 収集と優先度の閾値],
//   戻り値: [result: 収集結果と件数の内訳],
//   エラー: [閾値や信頼度が非有限・範囲外、出所の識別子が空、出所が重複する場合はinvalid_argument]
// }
CollectionResult collect_mistakes(std::span<const JudgementCase> cases, const MistakeThresholds& thresholds);

// {
//   責務: [serialize_mistakes_jsonl: 収集した不一致を、再学習候補の記録として JSONL（1件1行）へ直列化する],
//   処理: [1: 全件の種類・出所・信頼度を検査する] [2: 固定のキー順で1件ずつ書き、各行の後ろに改行を付ける],
//   引数: [mistakes: 収集した不一致の一覧（順序は保持する）],
//   戻り値: [jsonl: schema "kadoka.mistake" 版1の行の列。0件なら空文字列],
//   エラー: [種類が none、出所の識別子が空、信頼度が非有限または範囲外なら invalid_argument]
// }
std::string serialize_mistakes_jsonl(std::span<const CollectedMistake> mistakes);

} // namespace kadoka::mining
