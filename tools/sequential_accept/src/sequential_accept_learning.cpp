#include "kadoka/sequential_accept/sequential_accept_learning.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

namespace kadoka::sequential_accept {

namespace {

/* {"責務": "kCheckpointName: チェックポイントの先頭行の名前（別の種類のファイルを読まないための目印）", "補足": "版番号は version 1 の行に書く"} */
constexpr char kCheckpointName[] = "kadoka_sequential_accept_checkpoint";

/* {"責務": "kCheckpointVersion: 読み書きできる版番号。これ以外の版は読まない", "補足": "版を上げる時は読み込みの分岐を増やす"} */
constexpr int kCheckpointVersion = 1;

/* {"責務": "kGateLowerBound: 採用の基準となる得点の下限（0.5を超えた時だけ採用する）", "補足": "勝率の五分（0.5）を基準にする。学習中に変えない固定の判定基準"} */
constexpr double kGateLowerBound = 0.5;

/* {"責務": "order_name: 候補順の方式をチェックポイントの表記にする", "処理": ["1: 方式を canonical・reverse・shuffled のいずれかにする"], "引数": {"order": "候補順の方式"}, "戻り値": {"name": "表記"}, "副作用": "なし", "エラー": "なし"} */
std::string order_name(OrderMethod order) {
    switch (order) {
    case OrderMethod::Canonical:
        return "canonical";
    case OrderMethod::Reverse:
        return "reverse";
    case OrderMethod::Shuffled:
        return "shuffled";
    }
    return "canonical";
}

/* {"責務": "parse_order_name: チェックポイントの表記を候補順の方式へ戻す", "処理": ["1: canonical・reverse・shuffled のいずれかなら対応する方式にする", "2: それ以外は拒否する"], "引数": {"name": "表記"}, "戻り値": {"order": "候補順の方式"}, "副作用": "なし", "エラー": "未知の表記ならinvalid_argument"} */
OrderMethod parse_order_name(std::string_view name) {
    if (name == "canonical")
        return OrderMethod::Canonical;
    if (name == "reverse")
        return OrderMethod::Reverse;
    if (name == "shuffled")
        return OrderMethod::Shuffled;
    throw std::invalid_argument("unknown order name in checkpoint");
}

/* {"責務": "same_settings: 2つの設定が判定の上で同じかを求める（世代番号は比べない。seedは shuffled の時だけ比べる）", "処理": ["1: 下限と順序を比べる", "2: 順序が shuffled の時だけ seed を比べる"], "引数": {"a": "比べる設定", "b": "比べる設定"}, "戻り値": {"same": "同じならtrue"}, "副作用": "なし", "エラー": "なし"} */
bool same_settings(const LearnedSettings& a, const LearnedSettings& b) {
    if (a.accept_threshold != b.accept_threshold || a.order != b.order)
        return false;
    return a.order != OrderMethod::Shuffled || a.seed == b.seed;
}

/* {"責務": "validate_training: 学習の設定が使える値か検査する", "処理": ["1: 1世代の対局数が1未満なら例外にする", "2: z が正の有限値でなければ例外にする", "3: threshold_step が1未満、threshold_limit が負なら例外にする"], "引数": {"options": "検査する設定"}, "戻り値": {}, "副作用": "なし", "エラー": "範囲外ならinvalid_argument"} */
void validate_training(const TrainingOptions& options) {
    if (options.games_per_generation == 0)
        throw std::invalid_argument("games_per_generation must be 1 or more");
    if (!(options.z > 0.0) || !std::isfinite(options.z))
        throw std::invalid_argument("z must be a positive finite value");
    if (options.threshold_step < 1)
        throw std::invalid_argument("threshold_step must be 1 or more");
    if (options.threshold_limit < 0)
        throw std::invalid_argument("threshold_limit must be 0 or more");
}

/* {"責務": "split_lines: 本文を行に分ける（末尾の改行による空行は除く）", "処理": ["1: 改行で区切る", "2: 末尾が改行で終わる時は最後の空要素を取り除く"], "引数": {"text": "本文"}, "戻り値": {"lines": "行の列"}, "副作用": "なし", "エラー": "なし"} */
std::vector<std::string> split_lines(const std::string& text) {
    std::vector<std::string> lines;
    std::size_t start = 0;
    while (start <= text.size()) {
        const std::size_t end = text.find('\n', start);
        if (end == std::string::npos) {
            if (start < text.size())
                lines.push_back(text.substr(start));
            break;
        }
        lines.push_back(text.substr(start, end - start));
        start = end + 1;
    }
    return lines;
}

/* {"責務": "field_value: 「項目名 値」の行から値を取り出す（項目名が違えば拒否する）", "処理": ["1: 行が「項目名 」で始まるかを確かめる", "2: 残りを値として返す"], "引数": {"line": "行", "key": "項目名"}, "戻り値": {"value": "値"}, "副作用": "なし", "エラー": "項目名が違う、または値が空ならinvalid_argument"} */
std::string field_value(const std::string& line, std::string_view key) {
    const std::string prefix = std::string(key) + " ";
    if (line.size() <= prefix.size() || line.compare(0, prefix.size(), prefix) != 0)
        throw std::invalid_argument("checkpoint field mismatch: " + std::string(key));
    return line.substr(prefix.size());
}

/* {"責務": "parse_int64: 値の文字列を全体が数字の整数として読む", "処理": ["1: from_chars で読む", "2: 全部を消費していなければ拒否する"], "引数": {"text": "値"}, "戻り値": {"value": "整数"}, "副作用": "なし", "エラー": "読めない時はinvalid_argument"} */
std::int64_t parse_int64(const std::string& text) {
    std::int64_t value = 0;
    const char* last = text.data() + text.size();
    const auto [ptr, ec] = std::from_chars(text.data(), last, value);
    if (ec != std::errc() || ptr != last)
        throw std::invalid_argument("checkpoint integer is invalid");
    return value;
}

/* {"責務": "parse_uint64: 値の文字列を全体が数字の非負整数として読む", "処理": ["1: from_chars で読む", "2: 全部を消費していなければ拒否する"], "引数": {"text": "値"}, "戻り値": {"value": "非負整数"}, "副作用": "なし", "エラー": "読めない時はinvalid_argument"} */
std::uint64_t parse_uint64(const std::string& text) {
    std::uint64_t value = 0;
    const char* last = text.data() + text.size();
    const auto [ptr, ec] = std::from_chars(text.data(), last, value);
    if (ec != std::errc() || ptr != last)
        throw std::invalid_argument("checkpoint unsigned integer is invalid");
    return value;
}

} // namespace

/* {"責務": "initial_settings: 純粋版の既定設定から、学習の初期設定（世代0）を作る", "処理": ["1: 設定の下限・順序・seedを写す", "2: 世代番号を0にする"], "引数": {"options": "基にする設定（通常は pure_options）"}, "戻り値": {"settings": "学習の初期設定"}, "副作用": "なし", "エラー": "なし"} */
LearnedSettings initial_settings(const SequentialAcceptOptions& options) {
    LearnedSettings settings;
    settings.generation = 0;
    settings.accept_threshold = options.accept_threshold;
    settings.order = options.order;
    settings.seed = options.seed;
    return settings;
}

/* {"責務": "apply_settings: 学習した設定を判定用の設定へ反映する。判定中の設定は変えず、新しい設定を返す", "処理": ["1: 基の設定を複製する", "2: 下限・順序・seed だけを差し替える"], "引数": {"base": "基の判定設定", "settings": "学習した設定"}, "戻り値": {"options": "反映後の判定設定"}, "副作用": "なし", "エラー": "なし"} */
SequentialAcceptOptions apply_settings(const SequentialAcceptOptions& base, const LearnedSettings& settings) {
    SequentialAcceptOptions options = base;
    options.accept_threshold = settings.accept_threshold;
    options.order = settings.order;
    options.seed = settings.seed;
    return options;
}

/* {"責務": "score_of: 1局の結果を候補側の得点に換算する", "処理": ["1: 詰みと投了は勝ちを1、負けを0にする", "2: 千日手と手数上限は0.5にする", "3: 違法手と例外は得点なしにする"], "引数": {"record": "1局の結果"}, "戻り値": {"score": "得点（数えない時はnullopt）"}, "副作用": "なし", "エラー": "なし"} */
std::optional<double> score_of(const GameRecord& record) {
    switch (record.end) {
    case GameEnd::Mate:
    case GameEnd::Resign:
        return record.candidate_won ? 1.0 : 0.0;
    case GameEnd::Sennichite:
    case GameEnd::MoveLimit:
        return 0.5;
    case GameEnd::IllegalMove:
    case GameEnd::Exception:
        return std::nullopt;
    }
    return std::nullopt;
}

/* {"責務": "propose_candidate: 現在の設定と世代番号から、この世代で試す候補を決定的に作る", "処理": ["1: 偶数の世代は下限を ±step（方向は世代ごとに交互）し、±limit の範囲に収める", "2: 奇数の世代は順序の方式を正準順・逆順・seed付き順の順に一つ進め、seed付き順の seed は世代番号にする", "3: 候補の世代番号は現在の世代番号と同じにする"], "引数": {"current": "現在の設定", "options": "学習の設定"}, "戻り値": {"candidate": "候補の設定（現在と同じなら変化なし）"}, "副作用": "なし", "エラー": "なし"} */
LearnedSettings propose_candidate(const LearnedSettings& current, const TrainingOptions& options) {
    LearnedSettings candidate = current;
    const int generation = current.generation;
    if (generation % 2 == 0) {
        // 下限の上げ下げは、偶数の世代を2つ数えるごとに入れ替える。
        const long long direction = ((generation / 2) % 2 == 0) ? 1 : -1;
        const long long moved = static_cast<long long>(current.accept_threshold) + direction * options.threshold_step;
        const long long limit = options.threshold_limit;
        candidate.accept_threshold = static_cast<int>(std::clamp(moved, -limit, limit));
    } else {
        constexpr std::array<OrderMethod, 3> kOrders = {OrderMethod::Canonical, OrderMethod::Reverse,
                                                        OrderMethod::Shuffled};
        candidate.order = kOrders[static_cast<std::size_t>((generation / 2) % 3)];
        candidate.seed = candidate.order == OrderMethod::Shuffled ? static_cast<std::uint64_t>(generation) : 0;
    }
    return candidate;
}

/* {"責務": "train_generation: 1世代分の対局で候補を試し、信頼区間の下限で採用するかを決める。明示的に呼んだ時だけ動く", "処理": ["1: 設定を検証し、候補を作る", "2: 候補が現在と同じなら対局せず不採用にする", "3: games_per_generation 局を match で指し、違法手と例外は件数だけ数える", "4: 有効な対局の得点の平均と信頼区間の下限を求める", "5: 下限が0.5を超えた時だけ候補を採用し、世代番号を1増やす"], "引数": {"current": "現在の設定", "options": "学習の設定", "match": "対局の口"}, "戻り値": {"report": "1世代の結果"}, "副作用": "match を games_per_generation 回呼ぶ（対局の実行）", "エラー": "設定が不正ならinvalid_argument"} */
GenerationReport train_generation(const LearnedSettings& current, const TrainingOptions& options,
                                  const MatchFn& match) {
    validate_training(options);
    GenerationReport report;
    report.candidate = propose_candidate(current, options);
    report.next = current;
    report.next.generation = current.generation + 1;

    if (same_settings(report.candidate, current)) {
        report.reason = GateReason::NoChange;
        return report;
    }

    std::vector<double> scores;
    scores.reserve(options.games_per_generation);
    for (std::size_t game = 0; game < options.games_per_generation; ++game) {
        GameRecord record{GameEnd::Exception, false};
        try {
            record = match(report.candidate, current, game);
        } catch (...) {
            // 例外で終わった対局は結果に数えず、件数だけ記録する。
            record = GameRecord{GameEnd::Exception, false};
        }
        const std::optional<double> score = score_of(record);
        if (score)
            scores.push_back(*score);
        else
            ++report.invalid_games;
    }
    report.counted = scores.size();
    if (scores.size() < 2) {
        report.reason = GateReason::TooFewGames;
        return report;
    }

    double sum = 0.0;
    for (const double score : scores)
        sum += score;
    const double n = static_cast<double>(scores.size());
    const double mean = sum / n;
    double squares = 0.0;
    for (const double score : scores)
        squares += (score - mean) * (score - mean);
    const double variance = squares / (n - 1.0);
    const double lower = mean - options.z * std::sqrt(variance / n);
    report.mean_score = mean;
    report.lower_bound = lower;

    if (lower > kGateLowerBound) {
        report.adopted = true;
        report.reason = GateReason::Adopted;
        report.next = report.candidate;
        report.next.generation = current.generation + 1;
    } else {
        report.reason = GateReason::LowerBoundNotAboveHalf;
    }
    return report;
}

/* {"責務": "checkpoint_to_text: 学習した設定を版番号付きのテキストにする", "処理": ["1: 先頭行の名前、version 1、世代番号・下限・順序・seedの行を書く"], "引数": {"settings": "学習した設定"}, "戻り値": {"text": "チェックポイントの本文"}, "副作用": "なし", "エラー": "なし"} */
std::string checkpoint_to_text(const LearnedSettings& settings) {
    std::string text;
    text += kCheckpointName;
    text += "\n";
    text += "version " + std::to_string(kCheckpointVersion) + "\n";
    text += "generation " + std::to_string(settings.generation) + "\n";
    text += "accept_threshold " + std::to_string(settings.accept_threshold) + "\n";
    text += "order " + order_name(settings.order) + "\n";
    text += "seed " + std::to_string(settings.seed) + "\n";
    return text;
}

/* {"責務": "checkpoint_from_text: チェックポイントの本文を読む。版が違う、項目が欠ける、余分な行がある時は読まない", "処理": ["1: 先頭行の名前と version 1 を確かめる", "2: 4つの項目を順に読み、値の範囲を確かめる", "3: 余分な行があれば拒否する"], "引数": {"text": "チェックポイントの本文"}, "戻り値": {"settings": "読み込んだ設定"}, "副作用": "なし", "エラー": "読めない時は invalid_argument"} */
LearnedSettings checkpoint_from_text(const std::string& text) {
    const std::vector<std::string> lines = split_lines(text);
    if (lines.size() != 6)
        throw std::invalid_argument("checkpoint must have exactly 6 lines");
    if (lines[0] != kCheckpointName)
        throw std::invalid_argument("checkpoint name mismatch");
    if (lines[1] != "version " + std::to_string(kCheckpointVersion))
        throw std::invalid_argument("unsupported checkpoint version");

    LearnedSettings settings;
    const std::int64_t generation = parse_int64(field_value(lines[2], "generation"));
    if (generation < 0)
        throw std::invalid_argument("checkpoint generation must be 0 or more");
    settings.generation = static_cast<int>(generation);

    const std::int64_t threshold = parse_int64(field_value(lines[3], "accept_threshold"));
    if (threshold < INT32_MIN || threshold > INT32_MAX)
        throw std::invalid_argument("checkpoint accept_threshold is out of range");
    settings.accept_threshold = static_cast<int>(threshold);

    settings.order = parse_order_name(field_value(lines[4], "order"));
    settings.seed = parse_uint64(field_value(lines[5], "seed"));
    return settings;
}

} // namespace kadoka::sequential_accept
