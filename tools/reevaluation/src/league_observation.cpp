#include "kadoka/reevaluation/league_observation.hpp"

#include "kadoka/reevaluation/reevaluation.hpp"

#include <cerrno>
#include <cmath>
#include <cstddef>
#include <cstdlib>
#include <limits>
#include <map>
#include <optional>
#include <stdexcept>
#include <string>
#include <tuple>
#include <vector>

namespace {

/* 1行目に必須の列名。列順も含めて完全一致を要求する（#212 の TSV 契約） */
const std::string kHeader = "game\tdataset_id\tdataset_revision\tsample_id\tconfidence\tuncertainty\tengine_"
                            "disagreement\tevidence_count\toutcome";

/* 1行の列数。kHeader の列数と一致させる（#212） */
constexpr std::size_t kColumnCount = 9;

/* 同じ根拠とみなす項目の組。SampleKey の4項目と ReevaluationEvidence の4項目からなり、未提供の不一致は nullopt のまま比較する */
using GroupKey =
    std::tuple<std::string, std::string, std::string, std::string, double, double, std::optional<double>, std::size_t>;

/* {
  "責務": "根拠ごとに集計中の対局数と負け数を保持する",
  "フィールド": {
    "games": "この根拠を使った対局数",
    "losses": "そのうち負けた対局数（games以下）"
  },
  "補足": "outcome が win なら games だけを増やし、loss なら両方を増やす"
} */
struct GroupCounts {
    std::size_t games = 0;
    std::size_t losses = 0;
};

/* {
  "責務": "TSVの1行を、タブで区切った列の一覧に分ける",
  "処理": [
    "1: 末尾のCR（CRLF由来）を取り除く",
    "2: タブ区切りで列に分ける。空の列も残す"
  ],
  "引数": {"line": "分ける1行"},
  "戻り値": "列の一覧",
  "副作用": "なし",
  "エラー": "なし"
} */
std::vector<std::string> split_columns(std::string line) {
    if (!line.empty() && line.back() == '\r')
        line.pop_back();
    std::vector<std::string> columns;
    std::string current;
    for (const char ch : line) {
        if (ch == '\t') {
            columns.push_back(current);
            current.clear();
        } else {
            current.push_back(ch);
        }
    }
    columns.push_back(current);
    return columns;
}

/* {
  "責務": "列の文字列を有限の実数として厳密に読む",
  "処理": [
    "1: 空でないか確かめる",
    "2: 文字列全体を数値として読めるか確かめる",
    "3: 有限（NaNと無限大でない）か確かめる"
  ],
  "引数": {
    "text": "読む列の文字列",
    "name": "エラー文に出す列名"
  },
  "戻り値": "読んだ実数",
  "副作用": "なし",
  "エラー": "空・数値として不完全・非有限の時はstd::invalid_argument"
} */
double parse_finite_double(const std::string& text, const std::string& name) {
    if (text.empty())
        throw std::invalid_argument(name + " must not be empty");
    char* end = nullptr;
    const double value = std::strtod(text.c_str(), &end);
    if (end != text.c_str() + text.size())
        throw std::invalid_argument(name + " must be a number: " + text);
    if (!std::isfinite(value))
        throw std::invalid_argument(name + " must be finite: " + text);
    return value;
}

/* {
  "責務": "列の文字列を0以上の整数として厳密に読む",
  "処理": [
    "1: 空でなく、すべて数字からなるか確かめる（符号や小数点は不可）",
    "2: 値に変換する"
  ],
  "引数": {
    "text": "読む列の文字列",
    "name": "エラー文に出す列名"
  },
  "戻り値": "読んだ整数",
  "副作用": "なし",
  "エラー": "空・数字以外を含む・範囲外の時はstd::invalid_argument"
} */
std::size_t parse_count(const std::string& text, const std::string& name) {
    if (text.empty())
        throw std::invalid_argument(name + " must not be empty");
    for (const char ch : text) {
        if (ch < '0' || ch > '9')
            throw std::invalid_argument(name + " must be a nonnegative integer: " + text);
    }
    errno = 0;
    char* end = nullptr;
    const unsigned long long value = std::strtoull(text.c_str(), &end, 10);
    if (errno == ERANGE || value > std::numeric_limits<std::size_t>::max())
        throw std::invalid_argument(name + " is out of range: " + text);
    return static_cast<std::size_t>(value);
}

/* {
  "責務": "根拠の不一致の列を、未提供（空）と提供済みに分けて読む",
  "処理": [
    "1: 空なら未提供としてnulloptを返す",
    "2: 空でなければ有限の実数として読む"
  ],
  "引数": {"text": "不一致の列の文字列"},
  "戻り値": "提供された不一致、または未提供のnullopt",
  "副作用": "なし",
  "エラー": "空でなく数値として不正な時はstd::invalid_argument"
} */
std::optional<double> parse_disagreement(const std::string& text) {
    if (text.empty())
        return std::nullopt;
    return parse_finite_double(text, "engine_disagreement");
}

} /* namespace */

namespace kadoka::reevaluation {

/* {
  "責務": "リーグ対局の勝敗TSVから、根拠ごとの対局数と負け数を集計して観測の一覧を組み立てる",
  "処理": [
    "1: 1行目が固定の列名ヘッダと完全一致するか確かめる（#212 の列順は下の定義に従う）",
    "2: 空行を読み飛ばし、各行を9列に分ける",
    "3: 信頼度・uncertainty・不一致・根拠数を有限の数値として読む。不一致の列が空なら未提供（nullopt）とする",
    "4: outcome が win か loss かを確かめ、対局数を1増やす（loss なら負け数も1増やす）",
    "5: SampleKey と根拠の全項目が同じ行をひとまとめにし、対局数と負け数を集計する",
    "6: 集計した各観測の SampleKey と根拠を検証し、キーの辞書順で返す"
  ],
  "引数": {
    "tsv": "1行目を列名ヘッダ、2行目以降を1対局1行とするTSV本文。改行はLFまたはCRLF"
  },
  "戻り値": "根拠ごとに集計したリーグ観測の一覧。データ行が無い場合は空の一覧",
  "副作用": "なし",
  "エラー": "ヘッダ不一致、列数不一致、数値の解釈失敗、outcome が win/loss 以外、検証に失敗した観測があればstd::invalid_argument。空の文字列（ヘッダが無い入力）も拒否する"
} */
std::vector<LeagueReevaluationObservation> build_league_observations_from_tsv(const std::string& tsv) {
    if (tsv.empty())
        throw std::invalid_argument("league TSV must contain a header line");

    std::map<GroupKey, GroupCounts> groups;
    std::size_t line_number = 0;
    std::size_t start = 0;
    bool header_seen = false;
    while (start <= tsv.size()) {
        const std::size_t newline = tsv.find('\n', start);
        const std::size_t stop = newline == std::string::npos ? tsv.size() : newline;
        std::string line = tsv.substr(start, stop - start);
        start = newline == std::string::npos ? tsv.size() + 1 : newline + 1;
        ++line_number;

        if (!line.empty() && line.back() == '\r')
            line.pop_back();
        if (!header_seen) {
            if (line != kHeader)
                throw std::invalid_argument("league TSV header does not match the required columns");
            header_seen = true;
            continue;
        }
        if (line.empty())
            continue;

        const std::vector<std::string> columns = split_columns(line);
        if (columns.size() != kColumnCount)
            throw std::invalid_argument("league TSV row " + std::to_string(line_number) + " must have 9 columns");

        const double confidence = parse_finite_double(columns[4], "confidence");
        const double uncertainty = parse_finite_double(columns[5], "uncertainty");
        const std::optional<double> disagreement = parse_disagreement(columns[6]);
        const std::size_t evidence_count = parse_count(columns[7], "evidence_count");

        const std::string& outcome = columns[8];
        if (outcome != "win" && outcome != "loss")
            throw std::invalid_argument("league TSV outcome must be win or loss: " + outcome);

        const GroupKey key{columns[0], columns[1],  columns[2],   columns[3],
                           confidence, uncertainty, disagreement, evidence_count};
        GroupCounts& counts = groups[key];
        ++counts.games;
        if (outcome == "loss")
            ++counts.losses;
    }

    std::vector<LeagueReevaluationObservation> observations;
    observations.reserve(groups.size());
    for (const auto& [key, counts] : groups) {
        LeagueReevaluationObservation observation;
        observation.key = SampleKey{std::get<0>(key), std::get<1>(key), std::get<2>(key), std::get<3>(key)};
        observation.evidence.confidence = std::get<4>(key);
        observation.evidence.uncertainty = std::get<5>(key);
        observation.evidence.engine_disagreement = std::get<6>(key);
        observation.evidence.evidence_count = std::get<7>(key);
        observation.league_games = counts.games;
        observation.league_losses = counts.losses;

        validate_sample_key(observation.key);
        validate_evidence(observation.evidence);
        if (observation.league_games == 0 || observation.league_losses > observation.league_games)
            throw std::invalid_argument("aggregated league counts are inconsistent");
        observations.push_back(observation);
    }
    return observations;
}

} /* namespace kadoka::reevaluation */
