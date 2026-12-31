#include "kadoka/subway/subway_dataset.hpp"

#include <sstream>
#include <stdexcept>

namespace kadoka::shogi::subway {

namespace {

/*
{
  "責務": { "make_sample": "観測結果と局面から1件のサンプルを作る" },
  "引数": { "position": "局面", "snapshot": "観測結果", "color": "見る側", "source": "出どころ" },
  "戻り値": { "sample": "サンプル" }
}
*/
SubwaySample make_sample(const Position& position, const RouteSnapshot& snapshot, Color color, SampleSource source) {
    SubwaySample sample;
    sample.sfen = position.to_sfen();
    sample.color = color;
    sample.state = snapshot.state;
    sample.bucket = bucket_for_state(snapshot.state);
    sample.subway_origin = snapshot.subway_origin;
    sample.reroute_count = snapshot.reroute_count;
    if (snapshot.route) {
        const DescendantRecord record =
            make_descendant_record(*snapshot.route, snapshot.state, snapshot.subway_origin, snapshot.reroute_count);
        sample.underground_rank = record.underground_rank;
        sample.destination_file = record.destination_file;
        sample.surface_exit = record.surface_exit;
    }
    if (snapshot.state != RailwayState::Descendant) {
        const bool disrupted = snapshot.blocked || snapshot.rerouted || snapshot.abandoned;
        if (source == SampleSource::Canonical) {
            sample.bucket = DatasetBucket::Canonical;
        } else if (source == SampleSource::WeirdDeviation) {
            sample.bucket = DatasetBucket::WeirdDeviation;
        } else if (source == SampleSource::AntiSubway && disrupted) {
            sample.bucket = DatasetBucket::AntiSubway;
        }
    }
    return sample;
}

/*
{
  "責務": { "parse_int": "範囲内の整数の列を読む" },
  "引数": { "text": "列の文字列", "maximum": "上限（下限は 0）" },
  "戻り値": { "value": "整数" },
  "エラー": "数字以外や範囲外は std::invalid_argument"
}
*/
int parse_int(const std::string& text, int maximum) {
    if (text.empty() || text.size() > 6 || text.find_first_not_of("0123456789") != std::string::npos) {
        throw std::invalid_argument("subway sample: 整数でない列があります");
    }
    const int value = std::stoi(text);
    if (value > maximum) {
        throw std::invalid_argument("subway sample: 範囲外の値があります");
    }
    return value;
}

} // namespace

/*
{
  "責務": { "collect_subway_samples": "手順を観測してサンプル列を作る" },
  "引数": { "opening": "開始局面", "moves": "手順", "color": "見る側", "source": "出どころ" },
  "戻り値": { "samples": "手数+1 件" }
}
*/
std::vector<SubwaySample> collect_subway_samples(const Position& opening, const std::vector<Move>& moves, Color color,
                                                 SampleSource source) {
    RouteTracker tracker(color);
    Position position = opening;
    std::vector<SubwaySample> samples;
    samples.push_back(make_sample(position, tracker.observe(position), color, source));
    for (const Move& move : moves) {
        position = position.after_move(move);
        samples.push_back(make_sample(position, tracker.observe(position), color, source));
    }
    return samples;
}

/*
{
  "責務": { "serialize_subway_samples": "1行1件のタブ区切りにする" },
  "引数": { "samples": "サンプル列" },
  "戻り値": { "text": "保存形式" }
}
*/
std::string serialize_subway_samples(const std::vector<SubwaySample>& samples) {
    std::ostringstream out;
    for (const SubwaySample& s : samples) {
        out << s.sfen << '\t' << static_cast<int>(s.color) << '\t' << static_cast<int>(s.state) << '\t'
            << static_cast<int>(s.bucket) << '\t' << s.subway_origin << '\t' << s.underground_rank << '\t'
            << s.destination_file << '\t' << s.surface_exit << '\t' << s.reroute_count << '\n';
    }
    return out.str();
}

/*
{
  "責務": { "parse_subway_samples": "保存形式を検証しながら読む" },
  "引数": { "text": "保存形式" },
  "戻り値": { "samples": "サンプル列" },
  "エラー": "列数や値が不正なら std::invalid_argument"
}
*/
std::vector<SubwaySample> parse_subway_samples(std::string_view text) {
    std::istringstream in{std::string(text)};
    std::vector<SubwaySample> samples;
    std::string line;
    while (std::getline(in, line)) {
        std::istringstream row(line);
        std::vector<std::string> columns;
        std::string column;
        while (std::getline(row, column, '\t')) {
            columns.push_back(column);
        }
        if (columns.size() != 9 || columns[0].empty()) {
            throw std::invalid_argument("subway sample: 列数が違います");
        }
        SubwaySample s;
        s.sfen = columns[0];
        s.color = static_cast<Color>(parse_int(columns[1], 1));
        s.state = static_cast<RailwayState>(parse_int(columns[2], static_cast<int>(RailwayState::Outside)));
        s.bucket = static_cast<DatasetBucket>(parse_int(columns[3], static_cast<int>(DatasetBucket::OutsideControl)));
        s.subway_origin = parse_int(columns[4], 1) != 0;
        s.underground_rank = parse_int(columns[5], 9);
        s.destination_file = parse_int(columns[6], 9);
        s.surface_exit = parse_int(columns[7], 1) != 0;
        s.reroute_count = parse_int(columns[8], 999999);
        samples.push_back(std::move(s));
    }
    return samples;
}

} // namespace kadoka::shogi::subway
