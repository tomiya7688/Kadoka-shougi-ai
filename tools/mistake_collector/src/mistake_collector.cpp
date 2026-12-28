#include "kadoka/mining/mistake_collector.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <set>
#include <stdexcept>
#include <string>
#include <string_view>
#include <tuple>

namespace kadoka::mining {
namespace {

// {
//   責務: [require_unit_interval: 値が有限かつ0以上1以下であることを確認する],
//   処理: [1: 有限性と範囲を検査する],
//   引数: [value: 検査する値] [name: エラーに含める項目名],
//   戻り値: [],
//   エラー: [範囲外または非有限ならinvalid_argument]
// }
void require_unit_interval(const double value, const std::string_view name) {
    if (!std::isfinite(value) || value < 0.0 || value > 1.0)
        throw std::invalid_argument(std::string(name) + " must be finite and within [0, 1]");
}

// {
//   責務: [require_provenance: 出所の識別子が空でないことを確認する],
//   処理: [1: 3つの識別子をそれぞれ検査する],
//   引数: [provenance: 検査する出所],
//   戻り値: [],
//   エラー: [空の識別子があればinvalid_argument]
// }
void require_provenance(const SampleProvenance& provenance) {
    if (provenance.dataset_id.empty() || provenance.dataset_revision.empty() || provenance.sample_id.empty())
        throw std::invalid_argument("dataset_id, dataset_revision, and sample_id must not be empty");
}

// {
//   責務: [provenance_key: 出所を整列と重複検査に使う組として取り出す],
//   処理: [1: 3つの識別子を順に並べた組を返す],
//   引数: [provenance: 出所],
//   戻り値: [key: (dataset_id, dataset_revision, sample_id) の組]
// }
std::tuple<std::string_view, std::string_view, std::string_view> provenance_key(const SampleProvenance& provenance) {
    return {provenance.dataset_id, provenance.dataset_revision, provenance.sample_id};
}

// {
//   責務: [append_json_string: 文字列を JSON の文字列値としてエスケープして追記する],
//   処理: [1: 引用符と逆斜線を退避する] [2: 制御文字は \\u00XX にする] [3: それ以外はそのまま書く],
//   引数: [out: 追記先] [value: 追記する文字列（UTF-8）],
//   戻り値: []
// }
void append_json_string(std::string& out, const std::string_view value) {
    constexpr std::string_view hex = "0123456789abcdef";
    out += '"';
    for (const char character : value) {
        const auto code = static_cast<unsigned char>(character);
        if (character == '"' || character == '\\') {
            out += '\\';
            out += character;
        } else if (code < 0x20) {
            out += "\\u00";
            out += hex[code >> 4];
            out += hex[code & 0x0f];
        } else {
            out += character;
        }
    }
    out += '"';
}

} // namespace

MistakeKind classify_mistake(const SafetyVerdict predicted, const SafetyVerdict observed) {
    if (predicted == observed)
        return MistakeKind::none;
    if (predicted == SafetyVerdict::safe)
        return MistakeKind::false_negative;
    return MistakeKind::false_positive;
}

CollectionResult collect_mistakes(const std::span<const JudgementCase> cases, const MistakeThresholds& thresholds) {
    // 1: 閾値の値域を検査する。高優先度の下限は収集の下限以上でなければならない
    require_unit_interval(thresholds.min_confidence, "min_confidence");
    require_unit_interval(thresholds.high_priority_confidence, "high_priority_confidence");
    if (thresholds.high_priority_confidence < thresholds.min_confidence)
        throw std::invalid_argument("high_priority_confidence must not be below min_confidence");

    // 2: 入力を検査し、出所の重複を拒否する
    std::set<std::tuple<std::string_view, std::string_view, std::string_view>> seen;
    for (const auto& judgement : cases) {
        require_provenance(judgement.provenance);
        require_unit_interval(judgement.observed_confidence, "observed_confidence");
        if (!seen.insert(provenance_key(judgement.provenance)).second)
            throw std::invalid_argument("duplicate sample provenance: " + judgement.provenance.sample_id);
    }

    // 3: 各サンプルを分類し、信頼度の閾値で収集するか決める
    CollectionResult result;
    for (const auto& judgement : cases) {
        const MistakeKind kind = classify_mistake(judgement.predicted, judgement.observed);
        if (kind == MistakeKind::none) {
            result.agreed += 1;
            continue;
        }
        if (judgement.observed_confidence < thresholds.min_confidence) {
            result.skipped_low_confidence += 1;
            continue;
        }
        // 安全と判定したのに危険だった false negative を、信頼度が高いものほど優先する
        const bool high =
            kind == MistakeKind::false_negative && judgement.observed_confidence >= thresholds.high_priority_confidence;
        result.mistakes.push_back(CollectedMistake{judgement.provenance, kind,
                                                   high ? MistakePriority::high : MistakePriority::normal,
                                                   judgement.observed_confidence});
    }

    // 4: 出所の順に整列し、入力順への依存をなくす
    std::sort(result.mistakes.begin(), result.mistakes.end(), [](const CollectedMistake& a, const CollectedMistake& b) {
        return provenance_key(a.provenance) < provenance_key(b.provenance);
    });
    return result;
}

std::string serialize_mistakes_jsonl(const std::span<const CollectedMistake> mistakes) {
    std::string out;
    for (const auto& mistake : mistakes) {
        if (mistake.kind == MistakeKind::none)
            throw std::invalid_argument("a collected mistake must not have kind none");
        require_provenance(mistake.provenance);
        require_unit_interval(mistake.observed_confidence, "observed_confidence");

        out += R"({"schema":"kadoka.mistake","schema_version":1,"dataset_id":)";
        append_json_string(out, mistake.provenance.dataset_id);
        out += R"(,"dataset_revision":)";
        append_json_string(out, mistake.provenance.dataset_revision);
        out += R"(,"sample_id":)";
        append_json_string(out, mistake.provenance.sample_id);
        out += R"(,"kind":)";
        append_json_string(out, mistake.kind == MistakeKind::false_negative ? "false_negative" : "false_positive");
        out += R"(,"priority":)";
        append_json_string(out, mistake.priority == MistakePriority::high ? "high" : "normal");
        out += R"(,"observed_confidence":)";
        // 地域設定に依存せず、往復で同じ値になる最短表記で書く
        std::array<char, 32> number{};
        const auto written = std::to_chars(number.data(), number.data() + number.size(), mistake.observed_confidence);
        out.append(number.data(), written.ptr);
        out += "}\n";
    }
    return out;
}

} // namespace kadoka::mining
