#include "kadoka/dataset/dataset_splitter.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <iomanip>
#include <map>
#include <random>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>

namespace kadoka::dataset {
namespace {

constexpr double kRatioTolerance = 1e-9; // 仮の値（#42）: 比率合計の許容差。Issue本文に値は無い
constexpr std::size_t kSplitCount = 3;

// {
//   責務: [require_ratio: 比率が有限かつ0以上であることを確認する],
//   処理: [1: 有限性と非負を検査する],
//   引数: [value: 検査する比率] [name: エラーに含める分割名],
//   戻り値: [],
//   エラー: [負または非有限ならinvalid_argument]
// }
void require_ratio(const double value, const std::string_view name) {
    if (!std::isfinite(value) || value < 0.0)
        throw std::invalid_argument(std::string(name) + " ratio must be finite and non-negative");
}

// {
//   責務: [validate_ratios: 3分割の比率の合計が1であることを確認する],
//   処理: [1: 各比率を検査する] [2: 合計が1から許容差以内か検査する],
//   引数: [ratios: 分割比率],
//   戻り値: [],
//   エラー: [比率が不正、または合計が1でなければinvalid_argument]
// }
void validate_ratios(const SplitRatios& ratios) {
    require_ratio(ratios.training, "training");
    require_ratio(ratios.validation, "validation");
    require_ratio(ratios.test, "test");
    if (std::fabs(ratios.training + ratios.validation + ratios.test - 1.0) > kRatioTolerance)
        throw std::invalid_argument("split ratios must sum to 1");
}

// {
//   責務: [uniform_index: 乱数エンジンから[0, n)の一様な整数を取り出す],
//   処理: [1: 剰余偏りを避けるしきい値を計算する] [2: しきい値以上の出力だけをn で割った余りとして使う],
//   引数: [engine: 乱数エンジン] [n: 取り得る値の個数（1以上）],
//   戻り値: [index: 0以上n未満の整数]
// }
std::size_t uniform_index(std::mt19937_64& engine, const std::size_t n) {
    const auto bound = static_cast<std::uint64_t>(n);
    // 2^64 を n で割った余りに相当するしきい値。これ未満の出力は捨て、剰余の偏りを防ぐ。
    const std::uint64_t threshold = (0 - bound) % bound;
    while (true) {
        const std::uint64_t value = engine();
        if (value >= threshold)
            return static_cast<std::size_t>(value % bound);
    }
}

// {
//   責務: [split_index: 分割名を配列添字へ変換する],
//   処理: [1: 列挙値を整数へ変換する],
//   引数: [name: 分割名],
//   戻り値: [index: 0から2の添字]
// }
std::size_t split_index(const SplitName name) {
    return static_cast<std::size_t>(name);
}

// {
//   責務: [append_escaped: 文字列をJSONの文字列リテラルとして追記する],
//   処理: [1: 引用符と円記号をエスケープする] [2: 制御文字を\u形式へ変換する],
//   引数: [out: 追記先] [text: 元の文字列],
//   戻り値: [],
//   副作用: [outへ文字を追記する]
// }
void append_escaped(std::string& out, const std::string& text) {
    out.push_back('"');
    for (const char c : text) {
        const auto byte = static_cast<unsigned char>(c);
        if (c == '"') {
            out += "\\\"";
        } else if (c == '\\') {
            out += "\\\\";
        } else if (byte < 0x20) {
            std::ostringstream escape;
            escape << "\\u" << std::hex << std::setw(4) << std::setfill('0') << static_cast<int>(byte);
            out += escape.str();
        } else {
            out.push_back(c);
        }
    }
    out.push_back('"');
}

} // namespace

SplitResult split_by_game(const std::span<const SplitRecord> records, const std::uint64_t seed,
                          const SplitRatios& ratios) {
    validate_ratios(ratios);

    // 1: レコードIDの空文字と重複を検査する
    std::set<std::string_view> record_ids;
    for (const auto& record : records) {
        if (record.record_id.empty() || record.game_id.empty())
            throw std::invalid_argument("record_id and game_id must not be empty");
        if (!record_ids.insert(record.record_id).second)
            throw std::invalid_argument("record_id must be unique: " + record.record_id);
    }

    // 2: ゲームIDをバイト順に整列し、入力順への依存を消す
    std::vector<std::string> games;
    games.reserve(records.size());
    for (const auto& record : records)
        games.push_back(record.game_id);
    std::sort(games.begin(), games.end());
    games.erase(std::unique(games.begin(), games.end()), games.end());

    // 3: seedで並べ替える（Fisher-Yates、降順）
    std::mt19937_64 engine(seed);
    for (std::size_t i = games.size(); i > 1; --i)
        std::swap(games[i - 1], games[uniform_index(engine, i)]);

    // 4: 累積比率から分割ごとのゲーム数を決める。最後の非0比率の分割は残りをすべて受け持つ
    const std::array<double, kSplitCount> shares{ratios.training, ratios.validation, ratios.test};
    std::size_t last_nonzero = 0;
    for (std::size_t k = 0; k < kSplitCount; ++k) {
        if (shares[k] > 0.0)
            last_nonzero = k;
    }

    std::array<std::size_t, kSplitCount> game_sizes{};
    double cumulative = 0.0;
    std::size_t previous_end = 0;
    for (std::size_t k = 0; k < kSplitCount; ++k) {
        cumulative += shares[k];
        std::size_t end = games.size();
        if (k != last_nonzero)
            end = static_cast<std::size_t>(std::floor(static_cast<double>(games.size()) * cumulative + 1e-9)); // 仮の値（#42）: 浮動小数の誤差を吸収する補正
        end = std::clamp(end, previous_end, games.size());
        game_sizes[k] = end - previous_end;
        previous_end = end;
    }

    // 5: 並べ替え後の位置で分割を決め、ゲームIDから分割へ対応付ける
    std::map<std::string, SplitName> game_split;
    std::size_t position = 0;
    for (std::size_t k = 0; k < kSplitCount; ++k) {
        for (std::size_t c = 0; c < game_sizes[k]; ++c)
            game_split.emplace(games[position++], static_cast<SplitName>(k));
    }

    SplitResult result;
    result.seed = seed;
    result.ratios = ratios;
    result.game_counts = game_sizes;
    result.assignments.reserve(records.size());
    for (const auto& record : records) {
        const SplitName split = game_split.at(record.game_id);
        result.record_counts[split_index(split)] += 1;
        result.assignments.push_back(SplitAssignment{record.record_id, record.game_id, split});
    }
    std::sort(result.assignments.begin(), result.assignments.end(),
              [](const SplitAssignment& a, const SplitAssignment& b) { return a.record_id < b.record_id; });
    return result;
}

void validate_split_result(const SplitResult& result) {
    // 1: record_idの重複を検査する
    std::set<std::string_view> record_ids;
    // 2: 同じゲームが複数の分割に入っていないか検査する
    std::map<std::string_view, SplitName> game_split;
    std::array<std::size_t, kSplitCount> actual_records{};
    std::array<std::size_t, kSplitCount> actual_games{};

    for (const auto& assignment : result.assignments) {
        // 範囲外の分割値は配列の添字として使えないため、先に拒否する
        if (split_index(assignment.split) >= kSplitCount)
            throw std::runtime_error("split value is out of range: " + assignment.record_id);
        if (!record_ids.insert(assignment.record_id).second)
            throw std::runtime_error("duplicate record_id in split result: " + assignment.record_id);
        const auto [it, inserted] = game_split.emplace(assignment.game_id, assignment.split);
        if (inserted)
            actual_games[split_index(assignment.split)] += 1;
        else if (it->second != assignment.split)
            throw std::runtime_error("game leaks across splits: " + assignment.game_id);
        actual_records[split_index(assignment.split)] += 1;
    }

    // 3: 件数が割り当て内容と一致するか検査する
    if (actual_records != result.record_counts || actual_games != result.game_counts)
        throw std::runtime_error("split counts do not match assignments");
}

// {
//   責務: [validate_split_coverage: 分割結果が入力レコードを過不足なく1回ずつ割り当てているか検査する（#42）],
//   処理: [1: 結果の件数と入力の件数を比べる] [2: 入力のrecord_idの重複を検査する]
//        [3: 入力の各レコードが結果に1回ずつ現れ、所属ゲームIDが一致するか検査する],
//   引数: [records: 分割前の入力レコード] [result: 検査する分割結果],
//   戻り値: [],
//   エラー: [欠落・余分・重複・ゲームIDの不一致があればruntime_error]
// }
void validate_split_coverage(const std::span<const SplitRecord> records, const SplitResult& result) {
    // 1: 結果の件数が入力の件数と一致するか検査する
    if (records.size() != result.assignments.size())
        throw std::runtime_error("split result does not match the input record count");

    // 3の準備: 結果のrecord_idから割り当てを引けるようにする
    std::map<std::string_view, const SplitAssignment*> assigned;
    for (const auto& assignment : result.assignments)
        assigned.emplace(assignment.record_id, &assignment);

    // 2: 入力のrecord_idが重複していないか検査する
    std::set<std::string_view> input_ids;
    for (const auto& record : records) {
        if (!input_ids.insert(record.record_id).second)
            throw std::runtime_error("duplicate record_id in input: " + record.record_id);
        // 3: 入力の各レコードが結果に現れ、所属ゲームIDが一致するか検査する
        const auto it = assigned.find(record.record_id);
        if (it == assigned.end())
            throw std::runtime_error("record is missing from split result: " + record.record_id);
        if (it->second->game_id != record.game_id)
            throw std::runtime_error("game_id differs from input: " + record.record_id);
    }
}

std::string split_name_to_string(const SplitName name) {
    switch (name) {
    case SplitName::training:
        return "training";
    case SplitName::validation:
        return "validation";
    case SplitName::test:
        return "test";
    }
    throw std::invalid_argument("unknown split name");
}

std::string to_manifest_json(const SplitResult& result) {
    // 比率は往復しても同じ値になるよう、17桁で書く
    const auto format_ratio = [](const double value) {
        std::ostringstream text;
        text << std::setprecision(17) << value;
        return text.str();
    };

    std::string json = "{\"seed\":" + std::to_string(result.seed);
    json += ",\"ratios\":{\"training\":" + format_ratio(result.ratios.training);
    json += ",\"validation\":" + format_ratio(result.ratios.validation);
    json += ",\"test\":" + format_ratio(result.ratios.test) + "}";

    json += ",\"game_counts\":{";
    json += "\"training\":" + std::to_string(result.game_counts[0]);
    json += ",\"validation\":" + std::to_string(result.game_counts[1]);
    json += ",\"test\":" + std::to_string(result.game_counts[2]) + "}";

    json += ",\"record_counts\":{";
    json += "\"training\":" + std::to_string(result.record_counts[0]);
    json += ",\"validation\":" + std::to_string(result.record_counts[1]);
    json += ",\"test\":" + std::to_string(result.record_counts[2]) + "}";

    // 分割ごとのゲームID一覧（整列順）
    std::array<std::set<std::string>, kSplitCount> games_by_split;
    for (const auto& assignment : result.assignments)
        games_by_split[split_index(assignment.split)].insert(assignment.game_id);

    json += ",\"games\":{";
    for (std::size_t k = 0; k < kSplitCount; ++k) {
        if (k > 0)
            json += ",";
        append_escaped(json, split_name_to_string(static_cast<SplitName>(k)));
        json += ":[";
        bool first = true;
        for (const auto& game : games_by_split[k]) {
            if (!first)
                json += ",";
            append_escaped(json, game);
            first = false;
        }
        json += "]";
    }
    json += "}}";
    return json;
}

// {
//   責務: [write_manifest: 分割結果のマニフェストを出力ストリームへ1行のJSONとして書く（#42）],
//   処理: [1: to_manifest_jsonで文字列を作る] [2: 末尾に改行を付けて出力へ書く],
//   引数: [out: 書き込み先のストリーム] [result: 分割結果],
//   戻り値: [],
//   副作用: [outへの書き込み],
//   エラー: [書き込みに失敗してもストリームの状態でのみ報告し、例外は送出しない],
//   補足: [ファイルへの保存はストリームを渡す呼び出し側が行う]
// }
void write_manifest(std::ostream& out, const SplitResult& result) {
    // 1: 整形済みのJSON文字列を作る
    const std::string json = to_manifest_json(result);
    // 2: 1行にして書く（改行はJSON文字列の外側にだけ付ける）
    out << json << '\n';
}

} // namespace kadoka::dataset
