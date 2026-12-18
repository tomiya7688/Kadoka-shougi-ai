#include "kadoka/training_sample/move_score_table.hpp"

#include <algorithm>
#include <cmath>
#include <iomanip>
#include <istream>
#include <map>
#include <ostream>
#include <sstream>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <utility>

namespace kadoka::training_sample {
namespace {

constexpr const char* kTableHeader = "kadoka.move_score_table.v1";

/*
{
  "責務": "check_move_name: 着手名がタブ区切りの1列として安全かを確かめる",
  "引数": "move_usi: 検査する着手名",
  "エラー": "空、またはタブ・改行を含む場合は std::invalid_argument"
}
*/
void check_move_name(const std::string& move_usi) {
    if (move_usi.empty() || move_usi.find_first_of("\t\r\n") != std::string::npos) {
        throw std::invalid_argument("move name must be non-empty and free of tabs and newlines");
    }
}

/*
{
  "責務": "check_finite: 評価値が有限かを確かめる",
  "引数": "score: 検査する評価値",
  "エラー": "有限でなければ std::invalid_argument"
}
*/
void check_finite(double score) {
    if (!std::isfinite(score)) {
        throw std::invalid_argument("move score must be finite");
    }
}

} // namespace

/*
{
  "責務": "build_move_score_table: 学習sampleから着手ごとの評価表を作る",
  "処理": "1: 空を拒否する 2: 全sampleを検証し出現回数と結果の合計を数える 3: 合計を出現回数で割る",
  "引数": "samples: 学習に使うsample",
  "戻り値": "着手ごとの評価表",
  "エラー": "空、または不正なsampleなら std::invalid_argument"
}
*/
kadoka::shogi::ai_package::MoveScoreTable build_move_score_table(const std::vector<TrainingSample>& samples) {
    if (samples.empty()) {
        throw std::invalid_argument("cannot build a move score table from no samples");
    }
    std::unordered_map<std::string, long long> appearances;
    std::unordered_map<std::string, long long> result_sums;
    for (const TrainingSample& sample : samples) {
        validate(sample);
        for (const Candidate& candidate : sample.candidates) {
            ++appearances[candidate.move_usi];
        }
        result_sums[sample.chosen_move] += sample.result;
    }
    kadoka::shogi::ai_package::MoveScoreTable table;
    for (const auto& [move_usi, count] : appearances) {
        const auto sum = result_sums.find(move_usi);
        const long long total = sum == result_sums.end() ? 0 : sum->second;
        table.emplace(move_usi, static_cast<double>(total) / static_cast<double>(count));
    }
    return table;
}

/*
{
  "責務": "write_move_score_table: 評価表を版付きのタブ区切りテキストとして書き出す",
  "処理": "1: 版行を書く 2: 着手名順に評価値を書く（倍精度を往復可能な桁数で書く）",
  "引数": "out: 書き出し先, table: 評価表",
  "戻り値": "",
  "エラー": "不正な着手名・非有限値は std::invalid_argument"
}
*/
void write_move_score_table(std::ostream& out, const kadoka::shogi::ai_package::MoveScoreTable& table) {
    std::map<std::string, double> ordered;
    for (const auto& [move_usi, score] : table) {
        check_move_name(move_usi);
        check_finite(score);
        ordered.emplace(move_usi, score);
    }
    out << kTableHeader << '\n';
    out << std::setprecision(17);
    for (const auto& [move_usi, score] : ordered) {
        out << move_usi << '\t' << score << '\n';
    }
}

/*
{
  "責務": "read_move_score_table: write_move_score_table の出力から評価表を復元する",
  "処理": "1: 版行を確かめる 2: 各行を着手と評価値に分け、重複と不正値を拒否する",
  "引数": "in: 読み込み元",
  "戻り値": "復元した評価表",
  "エラー": "版違い・行形式違い・重複・非有限値は std::invalid_argument"
}
*/
kadoka::shogi::ai_package::MoveScoreTable read_move_score_table(std::istream& in) {
    std::string line;
    if (!std::getline(in, line) || line != kTableHeader) {
        throw std::invalid_argument("unknown move score table header");
    }
    kadoka::shogi::ai_package::MoveScoreTable table;
    while (std::getline(in, line)) {
        const std::size_t tab = line.find('\t');
        if (tab == std::string::npos) {
            throw std::invalid_argument("move score line needs a tab");
        }
        std::string move_usi = line.substr(0, tab);
        check_move_name(move_usi);
        std::istringstream value_stream(line.substr(tab + 1));
        double score = 0.0;
        if (!(value_stream >> score) || !(value_stream >> std::ws).eof()) {
            throw std::invalid_argument("move score is not a number");
        }
        check_finite(score);
        if (!table.emplace(std::move(move_usi), score).second) {
            throw std::invalid_argument("duplicate move in move score table");
        }
    }
    return table;
}

} // namespace kadoka::training_sample
