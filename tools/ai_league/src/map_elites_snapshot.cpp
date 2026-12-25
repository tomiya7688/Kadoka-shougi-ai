#include "kadoka/league/map_elites_snapshot.hpp"

#include <charconv>
#include <cstdint>
#include <iomanip>
#include <locale>
#include <set>
#include <sstream>
#include <stdexcept>
#include <system_error>
#include <utility>
#include <vector>

namespace kadoka::league {
namespace {

/* 版付きの先頭行。版が違う入力は読まない。 */
constexpr const char* kSnapshotHeader = "kadoka-map-elites-archive v1";

/* 終端行。途中で切れた入力を見分けるために必ず書く。 */
constexpr const char* kSnapshotEnd = "end";

/*
{
  "責務": {
    "validate_token": "text 形式の1項目として使えるか（空でなく、空白や制御文字を含まないか）を検査する"
  },
  "引数": {
    "token": "検査する文字列",
    "what": "エラー文に出す項目名"
  },
  "エラー": {
    "invalid_argument": "空、または空白や制御文字を含む"
  }
}
*/
void validate_token(const std::string& token, const char* what) {
    if (token.empty())
        throw std::invalid_argument(std::string(what) + " must not be empty");
    for (const unsigned char c : token) {
        /* 0x20 以下（空白と制御文字）と DEL は区切りを壊すため拒否する。 */
        if (c <= 0x20 || c == 0x7f)
            throw std::invalid_argument(std::string(what) + " must not contain spaces or control characters");
    }
}

/*
{
  "責務": {
    "format_double": "実数を、読込時に同じ値へ戻る 17 桁の表記にする"
  },
  "引数": {
    "value": "書き出す実数"
  },
  "戻り値": {
    "text": "ロケールに依らない表記の文字列"
  },
  "補足": [
    "17 桁は IEEE 754 倍精度の値を一意に戻すための桁数"
  ]
}
*/
std::string format_double(double value) {
    std::ostringstream out;
    out.imbue(std::locale::classic());
    out << std::setprecision(17) << value;
    return out.str();
}

/*
{
  "責務": {
    "parse_double": "1つの token を実数として読み、余りが無いことを確かめる"
  },
  "引数": {
    "token": "読む文字列"
  },
  "戻り値": {
    "value": "読み取った実数"
  },
  "エラー": {
    "invalid_argument": "実数として読めない、または余りがある"
  }
}
*/
double parse_double(const std::string& token) {
    std::istringstream in(token);
    in.imbue(std::locale::classic());
    double value = 0.0;
    in >> value;
    if (in.fail() || in.peek() != std::char_traits<char>::eof())
        throw std::invalid_argument("snapshot number is malformed");
    return value;
}

/*
{
  "責務": {
    "parse_bins": "axis 行の分割数を、符号を含まない 32 bit の整数として読む"
  },
  "引数": {
    "token": "読む文字列"
  },
  "戻り値": {
    "bins": "読み取った分割数"
  },
  "エラー": {
    "invalid_argument": "整数として読めない、または余りがある"
  },
  "補足": [
    "負の値は from_chars が拒否するため、範囲の検査は MapElitesConfig 側に任せる"
  ]
}
*/
std::uint32_t parse_bins(const std::string& token) {
    std::uint32_t bins = 0;
    const char* first = token.data();
    const char* last = token.data() + token.size();
    const auto result = std::from_chars(first, last, bins);
    if (result.ec != std::errc() || result.ptr != last)
        throw std::invalid_argument("snapshot bins are malformed");
    return bins;
}

/*
{
  "責務": {
    "split_lines": "text を行に分け、各行が改行で終わっていることを確かめる"
  },
  "引数": {
    "text": "分割する文字列"
  },
  "戻り値": {
    "lines": "改行を除いた各行"
  },
  "エラー": {
    "invalid_argument": "最後の行が改行で終わっていない"
  }
}
*/
std::vector<std::string> split_lines(const std::string& text) {
    std::vector<std::string> lines;
    std::size_t start = 0;
    while (start < text.size()) {
        const std::size_t newline = text.find('\n', start);
        if (newline == std::string::npos)
            throw std::invalid_argument("snapshot line must end with a newline");
        lines.push_back(text.substr(start, newline - start));
        start = newline + 1;
    }
    return lines;
}

/*
{
  "責務": {
    "split_tokens": "1行を空白1つで区切った項目に分ける"
  },
  "引数": {
    "line": "分割する行"
  },
  "戻り値": {
    "tokens": "区切った項目。連続した空白からは空の項目が出る"
  }
}
*/
std::vector<std::string> split_tokens(const std::string& line) {
    std::vector<std::string> tokens;
    std::size_t start = 0;
    while (true) {
        const std::size_t space = line.find(' ', start);
        if (space == std::string::npos) {
            tokens.push_back(line.substr(start));
            break;
        }
        tokens.push_back(line.substr(start, space - start));
        start = space + 1;
    }
    return tokens;
}

} /* namespace */

/*
{
  "責務": {
    "encode_map_elites_snapshot": "archive の軸構成と elite を、版付きの text 形式（v1）へ書き出す"
  },
  "引数": {
    "archive": "書き出す MapElitesArchive"
  },
  "戻り値": {
    "text": "v1 形式の文字列"
  },
  "処理": [
    "ヘッダ行を書く",
    "軸を構成の順に axis 行で書く",
    "elite をセル番号の順に elite 行で書く",
    "end 行で終える"
  ],
  "エラー": {
    "invalid_argument": "軸名または個体IDが空、または空白や制御文字を含む"
  }
}
*/
std::string encode_map_elites_snapshot(const MapElitesArchive& archive) {
    std::ostringstream out;
    out.imbue(std::locale::classic());
    out << kSnapshotHeader << '\n';

    for (const BehaviorAxis& axis : archive.config().axes) {
        validate_token(axis.name, "behavior axis name");
        out << "axis " << axis.name << ' ' << axis.bins << '\n';
    }

    /* elites() はセル番号の辞書順なので、同じ archive からは同じ text になる。 */
    for (const auto& item : archive.elites()) {
        const EliteEntry& entry = item.second;
        validate_token(entry.participant.value, "participant id");
        out << "elite " << entry.participant.value << ' ' << format_double(entry.rating);
        for (const double value : entry.descriptor)
            out << ' ' << format_double(value);
        out << '\n';
    }

    out << kSnapshotEnd << '\n';
    return out.str();
}

/*
{
  "責務": {
    "decode_map_elites_snapshot": "v1 形式の text から MapElitesArchive を復元する"
  },
  "引数": {
    "text": "encode_map_elites_snapshot が書いた v1 形式の文字列"
  },
  "戻り値": {
    "archive": "軸構成と elite を復元した archive"
  },
  "処理": [
    "ヘッダ行の版が v1 であることを確認する",
    "axis 行から軸構成を作り、MapElitesArchive の検査を通す",
    "elite 行を読み、個体の重複を拒否してから archive へ投入する。結果が added でなければ拒否する",
    "end 行が最後にあることを確認する"
  ],
  "エラー": {
    "invalid_argument": "版が違う、行の形式や項目数が不正、数値が読めない、軸構成や elite が不正、end 行が無い、セルや個体が重複する"
  },
  "補足": [
    "セル番号は書かれていないため、descriptor から再計算する",
    "途中で切れた入力は end 行が無いので拒否する"
  ]
}
*/
MapElitesArchive decode_map_elites_snapshot(const std::string& text) {
    const std::vector<std::string> lines = split_lines(text);
    if (lines.empty() || lines.front() != kSnapshotHeader)
        throw std::invalid_argument("unsupported map elites snapshot version");

    /* axis 行を読んで軸構成を作る。 */
    MapElitesConfig config;
    std::size_t index = 1;
    for (; index < lines.size(); ++index) {
        const std::vector<std::string> tokens = split_tokens(lines[index]);
        if (tokens.empty() || tokens.front() != "axis")
            break;
        if (tokens.size() != 3)
            throw std::invalid_argument("axis line must have a name and bins");
        config.axes.push_back(BehaviorAxis{tokens[1], parse_bins(tokens[2])});
    }

    /* 軸構成が不正なら、ここで MapElitesArchive の検査により拒否される。 */
    MapElitesArchive archive(config);
    const std::size_t axis_count = config.axes.size();
    /* insert は同じ個体の再投入を移動として扱うため、読込側で個体の重複を先に拒否する。 */
    std::set<std::string> seen_participants;

    for (; index < lines.size(); ++index) {
        const std::string& line = lines[index];
        if (line == kSnapshotEnd) {
            if (index + 1 != lines.size())
                throw std::invalid_argument("no line may follow the end line");
            return archive;
        }

        const std::vector<std::string> tokens = split_tokens(line);
        if (tokens.front() != "elite")
            throw std::invalid_argument("snapshot line must be an elite or end line");
        if (tokens.size() != 3 + axis_count)
            throw std::invalid_argument("elite line has the wrong number of values");

        EliteCandidate candidate;
        candidate.participant.value = tokens[1];
        candidate.rating = parse_double(tokens[2]);
        candidate.descriptor.reserve(axis_count);
        for (std::size_t k = 3; k < tokens.size(); ++k)
            candidate.descriptor.push_back(parse_double(tokens[k]));

        if (!seen_participants.insert(candidate.participant.value).second)
            throw std::invalid_argument("snapshot elites must not repeat a participant");
        /* 保存された elite はセルごとに1つなので、全て added になる。 */
        if (archive.insert(std::move(candidate)) != InsertOutcome::added)
            throw std::invalid_argument("snapshot elites conflict on a cell or a participant");
    }

    throw std::invalid_argument("map elites snapshot must end with an end line");
}

} /* namespace kadoka::league */
