#include "kadoka/training/bad_move_label.hpp"

#include "kadoka/json/json_document.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <fstream>
#include <limits>
#include <sstream>
#include <stdexcept>
#include <string>
#include <utility>

namespace kadoka::shogi::training {

namespace {

// 設定ファイルのキー名（JSON のオブジェクトのキーと一致させる）。
constexpr const char* kEvalDropKey = "eval_drop_threshold_cp";
constexpr const char* kMaterialLossKey = "material_loss_threshold";
constexpr const char* kKingSafetyDropKey = "king_safety_drop_threshold_cp";
// 設定JSONの入力上限（バイト）。閾値は3つの数値だけなので、十分に小さい値とする。
constexpr std::size_t kMaxConfigBytes = 4096;

// {
//   責務: [is_non_negative_finite: 閾値として使える値かを判定する],
//   処理: [1: 有限かを確認する 2: 負でないかを確認する],
//   引数: [value: 判定する値],
//   戻り値: [bool: 有限かつ0以上ならtrue]
// }
bool is_non_negative_finite(const double value) {
    return std::isfinite(value) && value >= 0.0;
}

// {
//   責務: [is_valid_confidence: 信頼度が有限かつ[0,1]の範囲にあるかを判定する],
//   処理: [1: 有限かを確認する 2: 0以上1以下かを確認する],
//   引数: [value: 判定する信頼度],
//   戻り値: [bool: 有限かつ[0,1]ならtrue]
// }
bool is_valid_confidence(const double value) {
    return std::isfinite(value) && value >= 0.0 && value <= 1.0;
}

// {
//   責務: [threshold_ratio: 条件の大きさを閾値で割った、打ち切りのない比率を求める],
//   処理: [1: 負の大きさは0とする 2: 閾値が正なら大きさ÷閾値を求める 3: 閾値が0なら大きさが正のとき1（閾値との同値と同じ扱い）、0のとき0とする],
//   引数: [magnitude: 条件の大きさ（有限）] [threshold: 閾値（有限かつ0以上）],
//   戻り値: [double: 0以上の比率（閾値が極小で桁あふれした場合は無限大になりうる）]
// }
double threshold_ratio(const double magnitude, const double threshold) {
    const double positive = magnitude < 0.0 ? 0.0 : magnitude;
    if (threshold > 0.0)
        return positive / threshold;
    return positive > 0.0 ? 1.0 : 0.0;
}

// {
//   責務: [parse_number_literal: JSON の数値の字句を double に変換する],
//   処理: [1: std::strtod で字句を変換する（桁あふれは無限大、桁落ちは小さい値になる） 2: 字句全体が使われたか確認する 3: 変換した値を返す（無限大の検査は validate_thresholds で行う）],
//   引数: [literal: JSON の数値の字句（JSON の文法は解析器で検査済み）],
//   戻り値: [double: 変換した値],
//   エラー: [std::invalid_argument: 字句を数値として変換できない場合]
//   補足: [小数点は JSON の仕様どおり「.」とみなす。ロケールは変更しない前提]
// }
double parse_number_literal(const std::string& literal) {
    char* end = nullptr;
    const double value = std::strtod(literal.c_str(), &end);
    if (end == literal.c_str() || *end != '\0')
        throw std::invalid_argument("threshold value must be a valid JSON number");
    return value;
}

// {
//   責務: [severity_from_ratio: 比率 r を深刻度 r ÷ (1 + r) に写し、有限かつ1未満に収める],
//   処理: [1: 0以下またはNaNは0とする 2: 無限大は有限の最大値へ丸める 3: r ÷ (1 + r) を求める 4: 丸めで1に達した場合は1の直下の値とする],
//   引数: [ratio: 比率（0以上、無限大可）],
//   戻り値: [double: 0以上1未満の有限な深刻度]
// }
double severity_from_ratio(const double ratio) {
    if (!(ratio > 0.0))
        return 0.0;
    const double finite_ratio = std::isinf(ratio) ? std::numeric_limits<double>::max() : ratio;
    const double severity = finite_ratio / (1.0 + finite_ratio);
    // 大きな比率は丸めで1になるため、深刻度は1の直下に抑える。
    return std::min(severity, std::nextafter(1.0, 0.0));
}

} // namespace

// {
//   責務: [validate_thresholds: 閾値が悪手判定に使える値か検査する],
//   処理: [1: 3つの閾値をそれぞれ負でなく有限か確認する 2: 違反があれば例外を投げる 3: 問題なければ入力を返す],
//   引数: [thresholds: 検査する閾値],
//   戻り値: [BadMoveThresholds: 検査を通った閾値],
//   エラー: [std::invalid_argument: 閾値が負または非有限の場合]
// }
BadMoveThresholds validate_thresholds(const BadMoveThresholds& thresholds) {
    if (!is_non_negative_finite(thresholds.eval_drop_threshold_cp))
        throw std::invalid_argument("eval_drop_threshold_cp must be finite and non-negative");
    if (!is_non_negative_finite(thresholds.material_loss_threshold))
        throw std::invalid_argument("material_loss_threshold must be finite and non-negative");
    if (!is_non_negative_finite(thresholds.king_safety_drop_threshold_cp))
        throw std::invalid_argument("king_safety_drop_threshold_cp must be finite and non-negative");
    return thresholds;
}

// {
//   責務: [load_bad_move_thresholds_from_json: JSON文字列の設定から悪手判定の閾値を読み込み、検査する],
//   処理: [1: JSONとして解析する（既定の上限を超える入力は拒否する） 2: トップレベルがオブジェクトであることを確認する 3: 3つの閾値のキーだけを含み、重複・欠落がないことを確認する 4: 各値が数値であることを確認し、数値として変換する 5: validate_thresholds で負・非有限を拒否する],
//   引数: [text: 設定のJSON文字列。形式は {"eval_drop_threshold_cp": 数値, "material_loss_threshold": 数値, "king_safety_drop_threshold_cp": 数値} で、3つのキーをすべて必須とする],
//   戻り値: [BadMoveThresholds: 検査を通った閾値],
//   エラー: [std::invalid_argument: JSONの構文違反、キーの欠落・余分なキー、数値でない値、または閾値が負・非有限の場合],
//   補足: [既定値（仮の値: #52）は読み込みに使わない。欠落したキーを既定値で補うと、仮の値が黙って適用されるため]
// }
BadMoveThresholds load_bad_move_thresholds_from_json(const std::string_view text) {
    ::kadoka::shogi::json::ParseOptions options;
    options.max_input_bytes = kMaxConfigBytes;

    ::kadoka::shogi::json::Node root;
    try {
        root = ::kadoka::shogi::json::parse(text, options);
    } catch (const ::kadoka::shogi::json::ParseError& error) {
        throw std::invalid_argument(std::string("threshold config is not valid JSON: ") + error.what());
    }
    if (root.kind != ::kadoka::shogi::json::Kind::Object)
        throw std::invalid_argument("threshold config must be a JSON object");

    // 余分なキーは拒否する（綴り違いの閾値が黙って無視されるのを防ぐ）。重複キーは解析器が拒否する。
    for (const std::string& key : root.keys) {
        if (key != kEvalDropKey && key != kMaterialLossKey && key != kKingSafetyDropKey)
            throw std::invalid_argument("unknown key in threshold config: " + key);
    }

    // 3つのキーはすべて必須とし、欠落を既定値で補わない。
    const auto read_number = [&root](const char* key) {
        const ::kadoka::shogi::json::Node* node = root.find(key);
        if (node == nullptr)
            throw std::invalid_argument(std::string("missing key in threshold config: ") + key);
        if (node->kind != ::kadoka::shogi::json::Kind::Number)
            throw std::invalid_argument(std::string("threshold must be a JSON number: ") + key);
        return parse_number_literal(node->text);
    };

    BadMoveThresholds thresholds;
    thresholds.eval_drop_threshold_cp = read_number(kEvalDropKey);
    thresholds.material_loss_threshold = read_number(kMaterialLossKey);
    thresholds.king_safety_drop_threshold_cp = read_number(kKingSafetyDropKey);
    return validate_thresholds(thresholds);
}

// {
//   責務: [load_bad_move_thresholds_from_file: 設定ファイルを読み、悪手判定の閾値を読み込む],
//   処理: [1: ファイルをバイナリとして開く 2: 全文を読む 3: load_bad_move_thresholds_from_json で解析・検査する],
//   引数: [path: 設定ファイル（JSON）のパス],
//   戻り値: [BadMoveThresholds: 検査を通った閾値],
//   エラー: [std::runtime_error: ファイルを開けない・読めない場合] [std::invalid_argument: 内容が load_bad_move_thresholds_from_json の条件に違反する場合]
// }
BadMoveThresholds load_bad_move_thresholds_from_file(const std::string& path) {
    std::ifstream stream(path, std::ios::binary);
    if (!stream)
        throw std::runtime_error("cannot open threshold config: " + path);
    std::ostringstream buffer;
    buffer << stream.rdbuf();
    if (stream.bad())
        throw std::runtime_error("cannot read threshold config: " + path);
    return load_bad_move_thresholds_from_json(buffer.str());
}

// {
//   責務: [generate_bad_move_labels: 悪手候補の入力から教師候補を生成する],
//   処理: [1: 閾値を検査する 2: 全入力の評価値・駒損・玉の安全度低下の有限性と信頼度、判定元の空でないことを検査する 3: 急落量・駒損・玉の安全度低下の各条件を判定する 4: いずれかを満たす入力だけを、急落量・駒損・玉の安全度低下の事実値を持たせてラベル化し、比率 r（各条件の閾値割りの最大、打ち切りなし）から深刻度 r / (1 + r) を付けて入力順を保つ],
//   引数: [inputs: 悪手候補の入力一覧] [thresholds: 悪手判定の閾値],
//   戻り値: [std::vector<BadMoveLabel>: 候補になった局面のラベル一覧（入力順）],
//   エラー: [std::invalid_argument: 閾値が負または非有限、評価値・駒損・玉の安全度低下が非有限、評価の急落量（着手前−着手後）が非有限、信頼度が不正、または判定元の識別子・バージョンが空の場合]
// }
std::vector<BadMoveLabel> generate_bad_move_labels(const std::vector<BadMoveCandidateInput>& inputs,
                                                   const BadMoveThresholds& thresholds) {
    const BadMoveThresholds checked = validate_thresholds(thresholds);

    // 数値の不正は、候補かどうかに関係なく全入力で拒否する。
    for (const BadMoveCandidateInput& input : inputs) {
        if (!std::isfinite(input.eval_before_cp) || !std::isfinite(input.eval_after_cp))
            throw std::invalid_argument("eval_before_cp and eval_after_cp must be finite");
        if (!std::isfinite(input.material_loss))
            throw std::invalid_argument("material_loss must be finite");
        if (!std::isfinite(input.king_safety_drop_cp))
            throw std::invalid_argument("king_safety_drop_cp must be finite");
        if (!is_valid_confidence(input.confidence))
            throw std::invalid_argument("confidence must be finite and within [0, 1]");
        // 出力には必ず判定元を持たせるため、空の判定元は拒否する。
        if (input.judge_id.empty() || input.judge_version.empty())
            throw std::invalid_argument("judge_id and judge_version must not be empty");
    }

    std::vector<BadMoveLabel> labels;
    for (const BadMoveCandidateInput& input : inputs) {
        // 評価の急落量は着手前から着手後を引いた値とする（手番の向きは入力側で揃える）。
        const double eval_drop_cp = input.eval_before_cp - input.eval_after_cp;
        // 有限な評価値同士の差でも桁あふれで無限大になりうるため、差分も検査する。
        if (!std::isfinite(eval_drop_cp))
            throw std::invalid_argument("eval drop must be finite");

        std::vector<std::string> reasons;
        if (eval_drop_cp >= checked.eval_drop_threshold_cp)
            reasons.emplace_back("eval_drop");
        if (input.material_loss >= checked.material_loss_threshold)
            reasons.emplace_back("material_loss");
        if (input.king_safety_drop_cp >= checked.king_safety_drop_threshold_cp)
            reasons.emplace_back("king_safety_drop");

        // どの条件も満たさない局面は候補にしない。
        if (reasons.empty())
            continue;

        // 比率 r は3つの条件の閾値割り（打ち切りなし）の最大とし、深刻度は r / (1 + r) とする。信頼度は使わない。
        const double ratio =
            std::max({threshold_ratio(eval_drop_cp, checked.eval_drop_threshold_cp),
                      threshold_ratio(input.material_loss, checked.material_loss_threshold),
                      threshold_ratio(input.king_safety_drop_cp, checked.king_safety_drop_threshold_cp)});
        const double severity = severity_from_ratio(ratio);

        BadMoveLabel label;
        label.game_id = input.game_id;
        label.ply = input.ply;
        label.reasons = std::move(reasons);
        label.severity = severity;
        label.confidence = input.confidence;
        label.provenance = input.provenance;
        label.judge_id = input.judge_id;
        label.judge_version = input.judge_version;
        // 消費側が独自の条件で採否を決められるよう、丸めや打ち切りをしない事実値を渡す。
        label.eval_drop_cp = eval_drop_cp;
        label.material_loss = input.material_loss;
        label.king_safety_drop_cp = input.king_safety_drop_cp;
        labels.push_back(std::move(label));
    }
    return labels;
}

} // namespace kadoka::shogi::training
