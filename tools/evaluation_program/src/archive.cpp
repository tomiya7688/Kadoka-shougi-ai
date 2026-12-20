#include "kadoka/evaluation_program/archive.hpp"

#include <cstddef>
#include <iomanip>
#include <sstream>
#include <stdexcept>

namespace kadoka::evaluation_program {
namespace {

// 区切りの字句（タブ）。式の正準テキストと hash にはタブを含まない。
constexpr char kSeparator = '\t';

// 個体の行の欄の数（区分・世代・適応度・hash・種類・親・相手・式）。
constexpr std::size_t kEntryFieldCount = 8;

// 親が無いことを表す記号。
constexpr std::string_view kNone = "-";

/*
{
  "責務": {
    "split_fields": "タブで区切った欄の一覧を作る"
  },
  "処理": [
    "1: タブの位置で切る",
    "2: 欄を順に集める"
  ],
  "引数": {
    "line": "1行"
  },
  "戻り値": {
    "fields": "欄の一覧"
  },
  "副作用": {},
  "エラー": {}
}
*/
std::vector<std::string> split_fields(const std::string& line) {
    std::vector<std::string> fields;
    std::string current;
    for (const char c : line) {
        if (c == kSeparator) {
            fields.push_back(current);
            current.clear();
        } else {
            current += c;
        }
    }
    fields.push_back(current);
    return fields;
}

/*
{
  "責務": {
    "kind_from_name": "変異の種類の名前から種類を返す"
  },
  "処理": [
    "1: 名前を種類ごとに比べる",
    "2: 合わなければ例外にする"
  ],
  "引数": {
    "name": "名前"
  },
  "戻り値": {
    "kind": "変異の種類"
  },
  "副作用": {},
  "エラー": {
    "std::invalid_argument": "未知の名前は"
  }
}
*/
MutationKind kind_from_name(const std::string& name) {
    for (const auto kind :
         {MutationKind::Generation, MutationKind::Coefficient, MutationKind::Structure, MutationKind::Crossover}) {
        if (kind_name(kind) == name)
            return kind;
    }
    throw std::invalid_argument("未知の変異の種類です: " + name);
}

/*
{
  "責務": {
    "format_number": "数値を読み戻せる形の文字列にする"
  },
  "処理": [
    "1: 有効桁17桁で書く"
  ],
  "引数": {
    "value": "数値"
  },
  "戻り値": {
    "text": "文字列"
  },
  "副作用": {},
  "エラー": {}
}
*/
std::string format_number(const double value) {
    std::ostringstream out;
    out << std::setprecision(17) << value;
    return out.str();
}

/*
{
  "責務": {
    "write_entry": "個体1つを1行のテキストにして追加する"
  },
  "処理": [
    "1: 区分と世代と適応度を書く",
    "2: hash と種類と親を書く",
    "3: 式の正準テキストを書く"
  ],
  "引数": {
    "out": "出力先",
    "section": "区分",
    "individual": "個体"
  },
  "戻り値": [],
  "副作用": [
    "out に行を追加する"
  ],
  "エラー": {}
}
*/
void write_entry(std::ostringstream& out, const std::string& section, const Individual& individual) {
    out << section << kSeparator << individual.generation << kSeparator << format_number(individual.fitness)
        << kSeparator << individual.hash << kSeparator << kind_name(individual.provenance.kind) << kSeparator
        << (individual.provenance.parent_hash.empty() ? std::string(kNone) : individual.provenance.parent_hash)
        << kSeparator
        << (individual.provenance.second_parent_hash.empty() ? std::string(kNone)
                                                             : individual.provenance.second_parent_hash)
        << kSeparator << to_canonical_text(individual.program) << '\n';
}

} // namespace

/*
{
  "責務": {
    "serialize_archive": "探索結果をアーカイブのテキストにする"
  },
  "処理": [
    "1: 版の行を書く",
    "2: 世代の要約を書く",
    "3: 集団と殿堂の個体を系譜つきで書く"
  ],
  "引数": {
    "outcome": "探索結果"
  },
  "戻り値": {
    "text": "アーカイブのテキスト"
  },
  "副作用": {},
  "エラー": {}
}
*/
std::string serialize_archive(const SearchOutcome& outcome) {
    std::ostringstream out;
    out << kArchiveFormatVersion << '\n';
    out << "dsl_version" << kSeparator << kDslVersion << '\n';
    out << "feature_library_version" << kSeparator << kFeatureLibraryVersion << '\n';
    for (const auto& summary : outcome.generations) {
        out << "generation" << kSeparator << summary.generation << kSeparator << format_number(summary.best_fitness)
            << kSeparator << format_number(summary.mean_fitness) << kSeparator << summary.best_hash << kSeparator
            << summary.evaluated << kSeparator << summary.cache_hits << kSeparator << summary.duplicates_skipped
            << kSeparator << summary.invalid_rejected << '\n';
    }
    for (const auto& individual : outcome.population)
        write_entry(out, "population", individual);
    for (const auto& individual : outcome.hall_of_fame)
        write_entry(out, "hall_of_fame", individual);
    return out.str();
}

/*
{
  "責務": {
    "parse_archive": "アーカイブのテキストを読み込み、版・式・hash を検査する"
  },
  "処理": [
    "1: 版の行を確かめる",
    "2: 各行を区切って読む",
    "3: 式を読み、正準形が一致することを確かめる",
    "4: hash を再計算して一致を確かめる",
    "5: 式の検査を通すことを確かめる"
  ],
  "引数": {
    "text": "アーカイブのテキスト"
  },
  "戻り値": {
    "loaded": "読み込んだ結果"
  },
  "副作用": {},
  "エラー": {
    "std::invalid_argument": "形式・版・式・hash が不正なら"
  }
}
*/
LoadedArchive parse_archive(const std::string_view text) {
    LoadedArchive loaded;
    std::istringstream input{std::string(text)};
    std::string line;
    if (!std::getline(input, line) || line != kArchiveFormatVersion)
        throw std::invalid_argument("アーカイブの版が一致しません");

    while (std::getline(input, line)) {
        if (line.empty())
            continue;
        const auto fields = split_fields(line);
        if (fields[0] == "dsl_version") {
            if (fields.size() != 2 || fields[1] != kDslVersion)
                throw std::invalid_argument("DSL の版が一致しません");
        } else if (fields[0] == "feature_library_version") {
            if (fields.size() != 2 || fields[1] != kFeatureLibraryVersion)
                throw std::invalid_argument("特徴量表の版が一致しません");
        } else if (fields[0] == "generation") {
            if (fields.size() != 9)
                throw std::invalid_argument("世代の行の欄の数が不正です");
            GenerationSummary summary;
            summary.generation = std::stoi(fields[1]);
            summary.best_fitness = std::stod(fields[2]);
            summary.mean_fitness = std::stod(fields[3]);
            summary.best_hash = fields[4];
            summary.evaluated = std::stoi(fields[5]);
            summary.cache_hits = std::stoi(fields[6]);
            summary.duplicates_skipped = std::stoi(fields[7]);
            summary.invalid_rejected = std::stoi(fields[8]);
            loaded.generations.push_back(summary);
        } else if (fields[0] == "population" || fields[0] == "hall_of_fame") {
            if (fields.size() != kEntryFieldCount)
                throw std::invalid_argument("個体の行の欄の数が不正です");
            ArchiveEntry entry;
            entry.section = fields[0];
            entry.generation = std::stoi(fields[1]);
            entry.fitness = std::stod(fields[2]);
            entry.hash = fields[3];
            entry.kind = kind_from_name(fields[4]);
            entry.parent_hash = fields[5] == kNone ? std::string{} : fields[5];
            entry.second_parent_hash = fields[6] == kNone ? std::string{} : fields[6];
            // 式は正準形で保存されているので、読んで同じ文字列になることと hash の一致を確かめる。
            entry.program = parse_program(fields[7]);
            if (to_canonical_text(entry.program) != fields[7])
                throw std::invalid_argument("式が正準形ではありません");
            if (program_hash(entry.program) != entry.hash)
                throw std::invalid_argument("式の hash が一致しません");
            if (check_program(entry.program, DslLimits{}))
                throw std::invalid_argument("式が検査を通りません");
            loaded.entries.push_back(std::move(entry));
        } else {
            throw std::invalid_argument("未知の行です: " + fields[0]);
        }
    }
    return loaded;
}

} // namespace kadoka::evaluation_program
