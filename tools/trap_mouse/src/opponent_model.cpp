#include "kadoka/trap_mouse/opponent_model.hpp"

#include <charconv>
#include <cmath>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string>
#include <system_error>
#include <vector>

namespace kadoka::trap_mouse {
namespace {

// checkpoint 文書の先頭行（形式の版を含む）。
constexpr std::string_view kCheckpointHeader = "kadoka.trap_mouse.opponent_model.v1";

// {
//   責務: [require_token: 局面キーや応手IDが、タブや改行を含まない表示可能なASCIIの空でない文字列か検証する],
//   処理: [1: 空文字を拒否する] [2: 0x20 から 0x7E 以外の文字を拒否する],
//   引数: [token: 検証する文字列] [what: 失敗時に示す項目名],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [不正ならinvalid_argument]
// }
void require_token(const std::string_view token, const char* what) {
    if (token.empty())
        throw std::invalid_argument(std::string(what) + " must not be empty");
    for (const char c : token) {
        const auto code = static_cast<unsigned char>(c);
        if (code < 0x20 || code > 0x7E)
            throw std::invalid_argument(std::string(what) + " must be printable ASCII");
    }
}

// {
//   責務: [require_positive: 値が有限で0より大きいか検証する],
//   処理: [1: 有限性を判定する] [2: 0以下を拒否する],
//   引数: [value: 検証する値] [message: 失敗時の理由],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [非有限または0以下ならinvalid_argument]
// }
void require_positive(const double value, const char* message) {
    if (!std::isfinite(value) || value <= 0.0)
        throw std::invalid_argument(message);
}

// {
//   責務: [split_tabs: タブ区切りの1行を項目へ分ける],
//   処理: [1: タブの位置で切る] [2: 空の項目も残す],
//   引数: [line: 分ける1行（改行を含まない）],
//   戻り値: [項目の列],
//   副作用: [なし],
//   エラー: [なし]
// }
std::vector<std::string_view> split_tabs(const std::string_view line) {
    std::vector<std::string_view> fields;
    std::size_t start = 0;
    while (true) {
        const std::size_t tab = line.find('\t', start);
        if (tab == std::string_view::npos) {
            fields.push_back(line.substr(start));
            break;
        }
        fields.push_back(line.substr(start, tab - start));
        start = tab + 1;
    }
    return fields;
}

// {
//   責務: [parse_size: 十進の非負整数を全体が数字である文字列から読む],
//   処理: [1: from_chars で読む] [2: 文字列の全体を消費したか確かめる],
//   引数: [text: 読む文字列],
//   戻り値: [読んだ値],
//   副作用: [なし],
//   エラー: [数字以外や範囲外はruntime_error]
// }
std::size_t parse_size(const std::string_view text) {
    std::size_t value = 0;
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value);
    if (error != std::errc() || end != text.data() + text.size())
        throw std::runtime_error("invalid count in opponent model checkpoint");
    return value;
}

// {
//   責務: [parse_double: 浮動小数の文字列を全体が数値であるかを確かめて読む],
//   処理: [1: from_chars で読む] [2: 文字列の全体を消費したか確かめる],
//   引数: [text: 読む文字列],
//   戻り値: [読んだ値],
//   副作用: [なし],
//   エラー: [数値でなければruntime_error]
// }
double parse_double(const std::string_view text) {
    double value = 0.0;
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value);
    if (error != std::errc() || end != text.data() + text.size())
        throw std::runtime_error("invalid number in opponent model checkpoint");
    return value;
}

} // namespace

// {
//   責務: [OpponentModel: 設定を検証して空の学習状態を作る],
//   処理: [1: 事前分布の強さと信頼度の尺度が正の有限値か検証する],
//   引数: [config: 予測の設定],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [設定が不正ならinvalid_argument]
// }
OpponentModel::OpponentModel(const OpponentModelConfig config) : config_(config) {
    require_positive(config_.prior_strength, "prior strength must be positive and finite");
    require_positive(config_.confidence_scale, "confidence scale must be positive and finite");
}

// {
//   責務: [observe: 局面で相手が応手を指したという観測を count 件学習する],
//   処理: [1: 局面キーと応手IDを検証する] [2: 件数が0でないか検証する] [3: 局面の応手数と全体の応手数を count 増やす],
//   引数: [position_key: 局面を表すキー] [reply_id: 相手が指した応手のID] [count: 同じ観測の件数],
//   戻り値: [なし],
//   副作用: [内部の観測数を更新する],
//   エラー: [空または不正な文字を含むキーはinvalid_argument、count が0はinvalid_argument]
// }
void OpponentModel::observe(const std::string_view position_key, const std::string_view reply_id,
                            const std::size_t count) {
    require_token(position_key, "position key");
    require_token(reply_id, "reply id");
    if (count == 0)
        throw std::invalid_argument("observation count must be at least 1");
    position_counts_[std::string(position_key)][std::string(reply_id)] += count;
    general_counts_[std::string(reply_id)] += count;
}

// {
//   責務: [predict: 局面の合法応手ごとの相手の応手確率と信頼度を予測する],
//   処理: [1: 合法応手の一覧を検証する] [2: 全体の観測から応手ごとの事前分布（ラプラス平滑化）を作る] [3: 局面の観測を事前分布へ加えて正規化する] [4: 局面の観測数から信頼度を求める],
//   引数: [position_key: 局面を表すキー] [legal_replies: 合法応手のID（重複と空は不可）],
//   戻り値: [probabilities・confidence・observations を含む予測],
//   副作用: [なし],
//   エラー: [合法応手が空、重複、または不正なIDはinvalid_argument]
// }
OpponentPrediction OpponentModel::predict(const std::string_view position_key,
                                          const std::span<const std::string> legal_replies) const {
    require_token(position_key, "position key");
    if (legal_replies.empty())
        throw std::invalid_argument("legal replies must not be empty");
    std::set<std::string_view> unique;
    for (const std::string& reply : legal_replies) {
        require_token(reply, "reply id");
        if (!unique.insert(reply).second)
            throw std::invalid_argument("legal replies must be unique");
    }

    const double reply_count = static_cast<double>(legal_replies.size());
    // 全体の観測で応手ごとの事前分布を作る。合法応手だけで正規化するので合計は1になる。
    std::size_t general_total = 0;
    for (const std::string& reply : legal_replies) {
        const auto found = general_counts_.find(reply);
        if (found != general_counts_.end())
            general_total += found->second;
    }

    const auto position = position_counts_.find(std::string(position_key));
    std::size_t position_total = 0;
    std::vector<std::size_t> position_hits(legal_replies.size(), 0);
    if (position != position_counts_.end()) {
        for (std::size_t i = 0; i < legal_replies.size(); ++i) {
            const auto found = position->second.find(legal_replies[i]);
            if (found != position->second.end()) {
                position_hits[i] = found->second;
                position_total += found->second;
            }
        }
    }

    OpponentPrediction prediction;
    prediction.observations = position_total;
    prediction.probabilities.reserve(legal_replies.size());
    const double prior = config_.prior_strength;
    for (std::size_t i = 0; i < legal_replies.size(); ++i) {
        const auto found = general_counts_.find(legal_replies[i]);
        const double general_count = found == general_counts_.end() ? 0.0 : static_cast<double>(found->second);
        // 全体の分布は応手ごとに +1 して平滑化する（観測がない時は一様になる）。
        const double general_probability = (general_count + 1.0) / (static_cast<double>(general_total) + reply_count);
        // 局面の観測を、全体の分布を prior 件分の見込みの観測とみなした事前分布へ加える。
        const double value = (static_cast<double>(position_hits[i]) + prior * general_probability) /
                             (static_cast<double>(position_total) + prior);
        prediction.probabilities.push_back(value);
    }
    // 信頼度は局面の観測数が増えるほど 1 へ近づく。
    prediction.confidence =
        static_cast<double>(position_total) / (static_cast<double>(position_total) + config_.confidence_scale);
    return prediction;
}

// {
//   責務: [total_observations: 学習した観測件数の総数を返す],
//   処理: [1: 全体の応手ごとの観測数を合計する],
//   引数: [なし],
//   戻り値: [全観測件数],
//   副作用: [なし],
//   エラー: [なし]
// }
std::size_t OpponentModel::total_observations() const noexcept {
    std::size_t total = 0;
    for (const auto& [reply, count] : general_counts_)
        total += count;
    return total;
}

// {
//   責務: [config: 予測の設定を参照する],
//   引数: [なし],
//   戻り値: [設定への参照],
//   副作用: [なし],
//   エラー: [なし]
// }
const OpponentModelConfig& OpponentModel::config() const noexcept {
    return config_;
}

// {
//   責務: [serialize_opponent_model: 学習状態を version 付きの checkpoint 文書へ変換する],
//   処理: [1: header と設定行を作る] [2: 局面キー・応手ID順に観測行を並べる],
//   引数: [model: 保存する学習状態],
//   戻り値: [UTF-8 の kadoka.trap_mouse.opponent_model.v1 文書（LF改行）],
//   副作用: [なし],
//   エラー: [なし]
// }
std::string serialize_opponent_model(const OpponentModel& model) {
    std::ostringstream out;
    out.precision(17);
    out << kCheckpointHeader << '\n';
    out << "C\t" << model.config().prior_strength << '\t' << model.config().confidence_scale << '\n';
    // std::map が順序を保つので、同じ学習状態からは同じ文書ができる。
    for (const auto& [position, replies] : model.position_counts_) {
        for (const auto& [reply, count] : replies)
            out << "O\t" << position << '\t' << reply << '\t' << count << '\n';
    }
    return out.str();
}

// {
//   責務: [deserialize_opponent_model: checkpoint 文書から学習状態を復元する],
//   処理: [1: header と各行の構文を検査する] [2: 設定行から OpponentModel を作る] [3: 観測行を observe で加算する],
//   引数: [serialized: 読み込む文書],
//   戻り値: [復元した学習状態],
//   副作用: [なし],
//   エラー: [構文不正は runtime_error、設定や観測キーの値が不正は invalid_argument]
// }
OpponentModel deserialize_opponent_model(const std::string_view serialized) {
    std::vector<std::string_view> lines;
    std::size_t start = 0;
    while (start < serialized.size()) {
        const std::size_t newline = serialized.find('\n', start);
        if (newline == std::string_view::npos)
            throw std::runtime_error("opponent model checkpoint lines must end with LF");
        lines.push_back(serialized.substr(start, newline - start));
        start = newline + 1;
    }
    if (lines.size() < 2 || lines[0] != kCheckpointHeader)
        throw std::runtime_error("opponent model checkpoint header is invalid");

    const auto config_fields = split_tabs(lines[1]);
    if (config_fields.size() != 3 || config_fields[0] != "C")
        throw std::runtime_error("opponent model checkpoint config line is invalid");
    OpponentModel model(OpponentModelConfig{parse_double(config_fields[1]), parse_double(config_fields[2])});

    for (std::size_t i = 2; i < lines.size(); ++i) {
        const auto fields = split_tabs(lines[i]);
        if (fields.size() != 4 || fields[0] != "O")
            throw std::runtime_error("opponent model checkpoint observation line is invalid");
        const std::size_t count = parse_size(fields[3]);
        if (count == 0)
            throw std::runtime_error("opponent model checkpoint count must be at least 1");
        model.observe(fields[1], fields[2], count);
    }
    return model;
}

} // namespace kadoka::trap_mouse
