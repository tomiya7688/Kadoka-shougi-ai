#include "kadoka/evaluation_program/archive.hpp"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <stdexcept>

namespace kadoka::evaluation_program {

namespace {

/*
{
  "責務": {"split_lines": "LF 区切りの文字列を行に分ける（末尾の改行を必要とする）"},
  "引数": {"text": "対象の文字列"},
  "戻り値": {"lines": "改行を除いた行の列"},
  "副作用": {},
  "エラー": {},
  "補足": ["末尾に改行が無い、または空の文字列は std::invalid_argument"]
}
*/
std::vector<std::string> split_lines(std::string_view text) {
    if (text.empty() || text.back() != '\n')
        throw std::invalid_argument("保存テキストは末尾の改行が必要です");
    std::vector<std::string> lines;
    std::size_t start = 0;
    for (std::size_t i = 0; i < text.size(); ++i) {
        if (text[i] == '\n') {
            lines.emplace_back(text.substr(start, i - start));
            start = i + 1;
        }
    }
    return lines;
}

/*
{
  "責務": {"split_tabs": "行を tab で分ける"},
  "引数": {"line": "対象の行"},
  "戻り値": {"fields": "分けた列"},
  "副作用": {},
  "エラー": {}
}
*/
std::vector<std::string> split_tabs(const std::string& line) {
    std::vector<std::string> fields;
    std::size_t start = 0;
    while (true) {
        const std::size_t tab = line.find('\t', start);
        if (tab == std::string::npos) {
            fields.push_back(line.substr(start));
            break;
        }
        fields.push_back(line.substr(start, tab - start));
        start = tab + 1;
    }
    return fields;
}

/*
{
  "責務": {"format_double": "浮動小数を往復できる十進表記にする"},
  "引数": {"value": "値"},
  "戻り値": {"text": "17桁有効数字の表記"},
  "副作用": {},
  "エラー": {}
}
*/
std::string format_double(double value) {
    char buffer[64];
    std::snprintf(buffer, sizeof(buffer), "%.17g", value);
    return buffer;
}

/*
{
  "責務": {"parse_double": "有限の浮動小数を読む"},
  "引数": {"text": "読む文字列"},
  "戻り値": {"value": "読んだ値"},
  "副作用": {},
  "エラー": {},
  "補足": ["数値でない・非有限は std::invalid_argument"]
}
*/
double parse_double(const std::string& text) {
    char* end = nullptr;
    const double value = std::strtod(text.c_str(), &end);
    if (text.empty() || *end != '\0' || !std::isfinite(value))
        throw std::invalid_argument("有限の数値ではありません: " + text);
    return value;
}

/*
{
  "責務": {"parse_count": "非負の整数を読む"},
  "引数": {"text": "読む文字列"},
  "戻り値": {"value": "読んだ値"},
  "副作用": {},
  "エラー": {},
  "補足": ["整数でなければ std::invalid_argument"]
}
*/
std::size_t parse_count(const std::string& text) {
    char* end = nullptr;
    const long long value = std::strtoll(text.c_str(), &end, 10);
    if (text.empty() || *end != '\0' || value < 0)
        throw std::invalid_argument("非負の整数ではありません: " + text);
    return static_cast<std::size_t>(value);
}

/*
{
  "責務": {"serialize_lineage": "系譜を1つの欄にする（gen|kind|op|parent|child を ~ で並べる。空は -）"},
  "引数": {"lineage": "系譜"},
  "戻り値": {"text": "欄の文字列"},
  "副作用": {},
  "エラー": {}
}
*/
std::string serialize_lineage(const std::vector<Provenance>& lineage) {
    if (lineage.empty())
        return "-";
    std::string text;
    for (std::size_t i = 0; i < lineage.size(); ++i) {
        const auto& item = lineage[i];
        if (i > 0)
            text += '~';
        text += std::to_string(item.generation) + '|' + std::to_string(static_cast<int>(item.kind)) + '|' + item.op +
                '|' + item.parent_hash + '|' + item.child_hash;
    }
    return text;
}

/*
{
  "責務": {"parse_lineage": "系譜の欄を読む"},
  "引数": {"text": "欄の文字列"},
  "戻り値": {"lineage": "系譜"},
  "副作用": {},
  "エラー": {},
  "補足": ["形式の不正は std::invalid_argument"]
}
*/
std::vector<Provenance> parse_lineage(const std::string& text) {
    std::vector<Provenance> lineage;
    if (text == "-")
        return lineage;
    std::size_t start = 0;
    while (true) {
        const std::size_t tilde = text.find('~', start);
        const std::string item = text.substr(start, tilde == std::string::npos ? std::string::npos : tilde - start);
        std::vector<std::string> parts;
        std::size_t field_start = 0;
        while (true) {
            const std::size_t bar = item.find('|', field_start);
            if (bar == std::string::npos) {
                parts.push_back(item.substr(field_start));
                break;
            }
            parts.push_back(item.substr(field_start, bar - field_start));
            field_start = bar + 1;
        }
        if (parts.size() != 5)
            throw std::invalid_argument("系譜の項目の形式が不正です");
        Provenance provenance;
        provenance.generation = parse_count(parts[0]);
        const std::size_t kind = parse_count(parts[1]);
        if (kind > 2)
            throw std::invalid_argument("変異の種類が不正です");
        provenance.kind = static_cast<MutationKind>(kind);
        provenance.op = parts[2];
        provenance.parent_hash = parts[3];
        provenance.child_hash = parts[4];
        lineage.push_back(provenance);
        if (tilde == std::string::npos)
            break;
        start = tilde + 1;
    }
    return lineage;
}

/*
{
  "責務": {"individual_line": "個体1つを保存行にする"},
  "引数": {"section": "区分（champion・population・hall）", "individual": "個体", "library": "特徴量の表（正準テキストの作成に使う）"},
  "戻り値": {"line": "行（改行なし）"},
  "副作用": {},
  "エラー": {}
}
*/
std::string individual_line(const std::string& section, const Individual& individual) {
    return "individual\t" + section + '\t' + std::to_string(individual.generation) + '\t' +
           format_double(individual.fitness) + '\t' + individual.hash + '\t' + individual.canonical_text + '\t' +
           serialize_lineage(individual.lineage);
}

} // namespace

std::string serialize_search_archive(const SearchResult& result, const FeatureLibrary& library) {
    std::string text = std::string(kArchiveHeader) + '\n';
    text += "feature_library\t" + std::string(kFeatureLibraryVersion) + '\n';
    text += "dsl\t" + std::string(kDslVersion) + '\n';
    text += "evaluations\t" + std::to_string(result.evaluations) + '\n';
    text += individual_line("champion", result.champion) + '\n';
    for (const auto& individual : result.population)
        text += individual_line("population", individual) + '\n';
    for (const auto& individual : result.hall_of_fame)
        text += individual_line("hall", individual) + '\n';
    for (const auto& record : result.history) {
        text += "generation\t" + std::to_string(record.generation) + '\t' + format_double(record.best) + '\t' +
                format_double(record.mean) + '\t' + std::to_string(record.population) + '\t' +
                std::to_string(record.evaluated) + '\t' + std::to_string(record.duplicates) + '\t' +
                std::to_string(record.rejected) + '\n';
    }
    (void)library;
    return text;
}

SearchResult deserialize_search_archive(std::string_view text, const FeatureLibrary& library,
                                        const ProgramLimits& limits) {
    const std::vector<std::string> lines = split_lines(text);
    if (lines.size() < 4 || lines[0] != kArchiveHeader)
        throw std::invalid_argument("アーカイブの版が不正です");
    if (lines[1] != "feature_library\t" + std::string(kFeatureLibraryVersion))
        throw std::invalid_argument("特徴量表の版が一致しません");
    if (lines[2] != "dsl\t" + std::string(kDslVersion))
        throw std::invalid_argument("DSL の版が一致しません");
    const auto evaluations_fields = split_tabs(lines[3]);
    if (evaluations_fields.size() != 2 || evaluations_fields[0] != "evaluations")
        throw std::invalid_argument("評価回数の行が不正です");

    SearchResult result;
    result.evaluations = parse_count(evaluations_fields[1]);
    bool has_champion = false;
    for (std::size_t i = 4; i < lines.size(); ++i) {
        const auto fields = split_tabs(lines[i]);
        if (fields.empty())
            throw std::invalid_argument("空の行があります");
        if (fields[0] == "individual") {
            if (fields.size() != 7)
                throw std::invalid_argument("個体の列数が不正です");
            Individual individual;
            individual.root = parse_program(fields[5], library, limits);
            individual.canonical_text = to_canonical_text(individual.root, library);
            individual.hash = program_hash(individual.root, library);
            if (individual.canonical_text != fields[5] || individual.hash != fields[4])
                throw std::invalid_argument("式の正準テキストまたは hash が一致しません");
            individual.generation = parse_count(fields[2]);
            individual.fitness = parse_double(fields[3]);
            individual.lineage = parse_lineage(fields[6]);
            if (fields[1] == "champion") {
                if (has_champion)
                    throw std::invalid_argument("最良の個体が2つあります");
                has_champion = true;
                result.champion = individual;
            } else if (fields[1] == "population") {
                result.population.push_back(individual);
            } else if (fields[1] == "hall") {
                result.hall_of_fame.push_back(individual);
            } else {
                throw std::invalid_argument("個体の区分が不正です");
            }
        } else if (fields[0] == "generation") {
            if (fields.size() != 8)
                throw std::invalid_argument("世代の列数が不正です");
            GenerationRecord record;
            record.generation = parse_count(fields[1]);
            record.best = parse_double(fields[2]);
            record.mean = parse_double(fields[3]);
            record.population = parse_count(fields[4]);
            record.evaluated = parse_count(fields[5]);
            record.duplicates = parse_count(fields[6]);
            record.rejected = parse_count(fields[7]);
            result.history.push_back(record);
        } else {
            throw std::invalid_argument("未知の行があります");
        }
    }
    if (!has_champion)
        throw std::invalid_argument("最良の個体がありません");
    return result;
}

ContributionRecord make_contribution_record(const ProgramEvaluator& evaluator, const shogi::Position& position) {
    const EvaluationTrace trace = evaluator.explain(position);
    ContributionRecord record;
    record.program_hash = evaluator.hash();
    record.sfen = position.to_sfen();
    record.score = trace.score;
    record.entries = trace.entries;
    return record;
}

std::string serialize_contributions(const std::vector<ContributionRecord>& records) {
    std::string text = std::string(kContributionHeader) + '\n';
    for (const auto& record : records) {
        text += "R\t" + record.program_hash + '\t' + std::to_string(record.score) + '\t' + record.sfen + '\n';
        for (const auto& entry : record.entries)
            text += "E\t" + entry.path + '\t' + entry.op + '\t' + std::to_string(entry.value) + '\n';
    }
    return text;
}

std::vector<ContributionRecord> deserialize_contributions(std::string_view text) {
    const std::vector<std::string> lines = split_lines(text);
    if (lines.empty() || lines[0] != kContributionHeader)
        throw std::invalid_argument("内訳の版が不正です");
    std::vector<ContributionRecord> records;
    for (std::size_t i = 1; i < lines.size(); ++i) {
        const auto fields = split_tabs(lines[i]);
        if (fields[0] == "R") {
            if (fields.size() != 4)
                throw std::invalid_argument("内訳の R 行の列数が不正です");
            ContributionRecord record;
            record.program_hash = fields[1];
            char* end = nullptr;
            const long score = std::strtol(fields[2].c_str(), &end, 10);
            if (fields[2].empty() || *end != '\0')
                throw std::invalid_argument("評価値が整数ではありません");
            record.score = static_cast<int>(score);
            record.sfen = fields[3];
            records.push_back(record);
        } else if (fields[0] == "E") {
            if (fields.size() != 4 || records.empty())
                throw std::invalid_argument("内訳の E 行が不正です");
            char* end = nullptr;
            const long long value = std::strtoll(fields[3].c_str(), &end, 10);
            if (fields[3].empty() || *end != '\0')
                throw std::invalid_argument("節点の値が整数ではありません");
            records.back().entries.push_back(TraceEntry{fields[1], fields[2], value});
        } else {
            throw std::invalid_argument("内訳の未知の行があります");
        }
    }
    return records;
}

void save_text_file(const std::string& path, const std::string& text) {
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    if (!out)
        throw std::runtime_error("ファイルを書けません: " + path);
    out << text;
    if (!out)
        throw std::runtime_error("ファイルの書き込みに失敗しました: " + path);
}

std::string load_text_file(const std::string& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in)
        throw std::runtime_error("ファイルを読めません: " + path);
    std::ostringstream buffer;
    buffer << in.rdbuf();
    return buffer.str();
}

} // namespace kadoka::evaluation_program
