#include "kadoka/mine_fox/experience_store.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <stdexcept>
#include <system_error>
#include <utility>
#include <vector>

namespace kadoka::shogi::mine_fox {

namespace {

constexpr std::string_view kCheckpointHeader = "kadoka.mine_fox_checkpoint.v1";

/*
{
  "責務": { "validate_token": "タブ・改行を含まない非空の1行文字列かを検査する" },
  "引数": { "text": "検査対象", "what": "エラー文に使う名前" },
  "エラー": { "std::invalid_argument": "空、またはタブ・改行を含む" }
}
*/
void validate_token(const std::string& text, const char* what) {
    if (text.empty() || text.find_first_of("\t\r\n") != std::string::npos) {
        throw std::invalid_argument(std::string("invalid ") + what);
    }
}

/*
{
  "責務": { "append_double": "実数を復元で同じ値になる最短表現で追記する" },
  "引数": { "out": "追記先", "value": "書く実数" },
  "副作用": { "out": "末尾に追記される" }
}
*/
void append_double(std::string& out, double value) {
    char buffer[64];
    const auto result = std::to_chars(buffer, buffer + sizeof(buffer), value);
    out.append(buffer, result.ptr);
}

/*
{
  "責務": { "append_estimate": "Estimate を mean と visits のタブ区切りで追記する" },
  "引数": { "out": "追記先", "estimate": "書く Estimate" },
  "副作用": { "out": "末尾に追記される" }
}
*/
void append_estimate(std::string& out, const Estimate& estimate) {
    append_double(out, estimate.mean);
    out += '\t';
    out += std::to_string(estimate.visits);
}

/*
{
  "責務": { "split_tabs": "1行をタブで分割する" },
  "引数": { "line": "分割する行" },
  "戻り値": { "fields": "タブ区切りの各項目" }
}
*/
std::vector<std::string_view> split_tabs(std::string_view line) {
    std::vector<std::string_view> fields;
    std::size_t start = 0;
    while (true) {
        const std::size_t tab = line.find('\t', start);
        if (tab == std::string_view::npos) {
            fields.push_back(line.substr(start));
            return fields;
        }
        fields.push_back(line.substr(start, tab - start));
        start = tab + 1;
    }
}

/*
{
  "責務": { "parse_u64": "符号なし整数を厳密に読む" },
  "引数": { "text": "数字だけの文字列" },
  "戻り値": { "value": "読んだ値" },
  "エラー": { "std::invalid_argument": "数字以外・空・範囲外" }
}
*/
std::uint64_t parse_u64(std::string_view text) {
    std::uint64_t value = 0;
    const auto result = std::from_chars(text.data(), text.data() + text.size(), value);
    if (text.empty() || result.ec != std::errc() || result.ptr != text.data() + text.size()) {
        throw std::invalid_argument("invalid integer in checkpoint");
    }
    return value;
}

/*
{
  "責務": { "parse_double": "実数を厳密に読み、[0,1] の有限値だけを受け入れる" },
  "引数": { "text": "実数の文字列" },
  "戻り値": { "value": "読んだ値" },
  "エラー": { "std::invalid_argument": "形式不正・非有限・[0,1] の外" }
}
*/
double parse_double(std::string_view text) {
    double value = 0.0;
    const auto result = std::from_chars(text.data(), text.data() + text.size(), value);
    if (text.empty() || result.ec != std::errc() || result.ptr != text.data() + text.size() || !std::isfinite(value) ||
        value < 0.0 || value > 1.0) {
        throw std::invalid_argument("invalid estimate in checkpoint");
    }
    return value;
}

/*
{
  "責務": { "parse_estimates": "mean と visits を出自の数だけ並べた項目列から Estimate 配列を作る" },
  "引数": { "fields": "項目列", "first": "先頭の添字" },
  "戻り値": { "estimates": "出自別の Estimate" },
  "エラー": { "std::invalid_argument": "項目が足りない・値が不正" }
}
*/
std::array<Estimate, kSourceCount> parse_estimates(const std::vector<std::string_view>& fields, std::size_t first) {
    std::array<Estimate, kSourceCount> estimates{};
    for (std::size_t index = 0; index < kSourceCount; ++index) {
        estimates[index].mean = parse_double(fields[first + index * 2]);
        estimates[index].visits = parse_u64(fields[first + index * 2 + 1]);
    }
    return estimates;
}

} // namespace

/*
{
  "責務": { "make_position_key": "局面を、途中経路を含まない正準キーへ変換する" },
  "引数": { "position": "キー化する局面" },
  "戻り値": { "key": "盤面・手番・持ち駒" }
}
*/
std::string make_position_key(const Position& position) {
    std::string sfen = position.to_sfen();
    // 末尾の手数（ply）は経路に依存するため捨てる
    const std::size_t last_space = sfen.rfind(' ');
    if (last_space == std::string::npos) {
        throw std::logic_error("unexpected sfen without ply");
    }
    sfen.resize(last_space);
    return sfen;
}

/*
{
  "責務": { "blend": "出自別の Estimate を重みで合成する" },
  "引数": { "estimates": "出自別", "weights": "重み", "confidence_k": "半飽和回数" },
  "戻り値": { "blended": "合成結果" }
}
*/
Blended blend(const std::array<Estimate, kSourceCount>& estimates, const SourceWeights& weights, double confidence_k) {
    const std::array<double, kSourceCount> w{weights.self_play, weights.external};
    double effective = 0.0;
    double weighted_sum = 0.0;
    for (std::size_t index = 0; index < kSourceCount; ++index) {
        const double n = w[index] * static_cast<double>(estimates[index].visits);
        effective += n;
        weighted_sum += n * estimates[index].mean;
    }
    Blended result;
    if (effective <= 0.0) {
        return result;
    }
    result.value = weighted_sum / effective;
    result.effective_visits = effective;
    result.confidence = effective / (effective + confidence_k);
    result.uncertainty = 1.0 - result.confidence;
    return result;
}

/*
{
  "責務": { "ExperienceStore": "空の store を作る" },
  "引数": { "model_version": "モデル版名" }
}
*/
ExperienceStore::ExperienceStore(std::string model_version) : model_version_(std::move(model_version)) {
    validate_token(model_version_, "model_version");
}

/*
{
  "責務": { "find": "局面キーの記録を読む" },
  "引数": { "key": "局面キー" },
  "戻り値": { "record": "記録。無ければ nullptr" }
}
*/
const PositionRecord* ExperienceStore::find(const std::string& key) const {
    const auto it = records_.find(key);
    return it == records_.end() ? nullptr : &it->second;
}

/*
{
  "責務": { "record_experience": "1件の経験の到着を数え、局面の記録を用意する" },
  "引数": { "key": "局面キー" },
  "戻り値": { "record": "更新対象の記録" }
}
*/
PositionRecord& ExperienceStore::record_experience(const std::string& key) {
    validate_token(key, "position key");
    ++experiences_;
    const auto it = records_.find(key);
    if (it != records_.end()) {
        ++reused_;
        return it->second;
    }
    return records_[key];
}

/*
{
  "責務": { "update_estimate": "Estimate を重み付き逐次平均で更新する" },
  "引数": { "estimate": "更新対象", "target": "教師値", "weight": "回数", "confidence": "確信度", "min_learning_rate": "学習率下限" }
}
*/
void ExperienceStore::update_estimate(Estimate& estimate, double target, std::uint64_t weight, double confidence,
                                      double min_learning_rate) {
    if (weight == 0) {
        return;
    }
    const std::uint64_t total = estimate.visits + weight;
    double rate = static_cast<double>(weight) / static_cast<double>(total);
    rate = std::max(rate, min_learning_rate) * std::clamp(confidence, 0.0, 1.0);
    rate = std::min(rate, 1.0);
    estimate.mean += rate * (std::clamp(target, 0.0, 1.0) - estimate.mean);
    estimate.visits = total;
}

/*
{
  "責務": { "state_value": "局面の V(s) を重みで合成して返す" },
  "引数": { "key": "局面キー", "weights": "重み", "confidence_k": "半飽和回数" },
  "戻り値": { "blended": "合成結果" }
}
*/
Blended ExperienceStore::state_value(const std::string& key, const SourceWeights& weights, double confidence_k) const {
    const PositionRecord* record = find(key);
    return record == nullptr ? Blended{} : blend(record->value, weights, confidence_k);
}

/*
{
  "責務": { "action_value": "局面の着手 Q(s,a) を重みで合成して返す" },
  "引数": { "key": "局面キー", "move_usi": "USI 着手", "weights": "重み", "confidence_k": "半飽和回数" },
  "戻り値": { "blended": "合成結果" }
}
*/
Blended ExperienceStore::action_value(const std::string& key, const std::string& move_usi, const SourceWeights& weights,
                                      double confidence_k) const {
    const PositionRecord* record = find(key);
    if (record == nullptr) {
        return Blended{};
    }
    const auto it = record->actions.find(move_usi);
    return it == record->actions.end() ? Blended{} : blend(it->second.by_source, weights, confidence_k);
}

/*
{
  "責務": { "metrics": "再利用効率と記憶量の指標を計算する" },
  "戻り値": { "metrics": "StoreMetrics" }
}
*/
StoreMetrics ExperienceStore::metrics() const {
    StoreMetrics result;
    result.positions = records_.size();
    result.experiences = experiences_;
    result.reused_experiences = reused_;
    for (const auto& [key, record] : records_) {
        result.action_entries += record.actions.size();
        result.approx_bytes += key.size() + sizeof(PositionRecord);
        for (const auto& [usi, action] : record.actions) {
            result.approx_bytes += usi.size() + sizeof(ActionRecord);
        }
    }
    if (result.positions > 0) {
        result.aggregation_ratio = static_cast<double>(experiences_) / static_cast<double>(result.positions);
    }
    if (experiences_ > 0) {
        result.reuse_ratio = static_cast<double>(reused_) / static_cast<double>(experiences_);
    }
    return result;
}

/*
{
  "責務": { "model_version": "モデル版名を返す" },
  "戻り値": { "version": "モデル版名" }
}
*/
const std::string& ExperienceStore::model_version() const noexcept {
    return model_version_;
}

/*
{
  "責務": { "set_model_version": "モデル版名を変更する" },
  "引数": { "version": "新しい版名" }
}
*/
void ExperienceStore::set_model_version(std::string version) {
    validate_token(version, "model_version");
    model_version_ = std::move(version);
}

/*
{
  "責務": { "generation": "世代番号を返す" },
  "戻り値": { "generation": "世代番号" }
}
*/
std::uint64_t ExperienceStore::generation() const noexcept {
    return generation_;
}

/*
{
  "責務": { "advance_generation": "世代番号を 1 進める" },
  "副作用": { "generation_": "1 増える" }
}
*/
void ExperienceStore::advance_generation() noexcept {
    ++generation_;
}

/*
{
  "責務": { "records": "全記録を読み取り専用で返す" },
  "戻り値": { "records": "局面キーから記録への表" }
}
*/
const std::map<std::string, PositionRecord>& ExperienceStore::records() const noexcept {
    return records_;
}

/*
{
  "責務": { "restore": "checkpoint 復元用に内部状態を一括設定する" },
  "引数": { "records": "記録", "generation": "世代", "experiences": "経験総数", "reused": "再利用数" }
}
*/
void ExperienceStore::restore(std::map<std::string, PositionRecord> records, std::uint64_t generation,
                              std::uint64_t experiences, std::uint64_t reused) {
    records_ = std::move(records);
    generation_ = generation;
    experiences_ = experiences;
    reused_ = reused;
}

/*
{
  "責務": { "experiences": "取り込んだ経験の総数を返す" },
  "戻り値": { "count": "経験総数" }
}
*/
std::uint64_t ExperienceStore::experiences() const noexcept {
    return experiences_;
}

/*
{
  "責務": { "reused": "既知局面へ入った経験の数を返す" },
  "戻り値": { "count": "再利用数" }
}
*/
std::uint64_t ExperienceStore::reused() const noexcept {
    return reused_;
}

/*
{
  "責務": { "serialize_checkpoint": "store を version 付きテキストの checkpoint へ変換する" },
  "引数": { "store": "保存対象" },
  "戻り値": { "text": "checkpoint" }
}
*/
std::string serialize_checkpoint(const ExperienceStore& store) {
    std::string out(kCheckpointHeader);
    out += '\n';
    out += "version\t" + store.model_version() + '\n';
    out += "generation\t" + std::to_string(store.generation()) + '\n';
    out += "experiences\t" + std::to_string(store.experiences()) + '\n';
    out += "reused\t" + std::to_string(store.reused()) + '\n';
    for (const auto& [key, record] : store.records()) {
        out += "P\t" + key;
        for (const Estimate& estimate : record.value) {
            out += '\t';
            append_estimate(out, estimate);
        }
        out += '\n';
        for (const auto& [usi, action] : record.actions) {
            out += "A\t" + usi;
            for (const Estimate& estimate : action.by_source) {
                out += '\t';
                append_estimate(out, estimate);
            }
            out += '\n';
        }
    }
    return out;
}

/*
{
  "責務": { "deserialize_checkpoint": "checkpoint を検証して store へ復元する" },
  "引数": { "text": "serialize_checkpoint の出力" },
  "戻り値": { "store": "復元した store" },
  "エラー": { "std::invalid_argument": "形式不正" }
}
*/
ExperienceStore deserialize_checkpoint(std::string_view text) {
    if (text.empty() || text.back() != '\n') {
        throw std::invalid_argument("checkpoint must end with LF");
    }
    std::vector<std::string_view> lines;
    std::size_t start = 0;
    while (start < text.size()) {
        const std::size_t end = text.find('\n', start);
        lines.push_back(text.substr(start, end - start));
        start = end + 1;
    }
    if (lines.size() < 5 || lines[0] != kCheckpointHeader) {
        throw std::invalid_argument("unknown checkpoint header");
    }
    // メタ情報の4行は名前と値の2項目に固定する
    const char* const names[4] = {"version", "generation", "experiences", "reused"};
    std::string values[4];
    for (std::size_t index = 0; index < 4; ++index) {
        const std::vector<std::string_view> fields = split_tabs(lines[index + 1]);
        if (fields.size() != 2 || fields[0] != names[index]) {
            throw std::invalid_argument("invalid checkpoint metadata");
        }
        values[index] = std::string(fields[1]);
    }
    ExperienceStore store(values[0]);
    std::map<std::string, PositionRecord> records;
    PositionRecord* current = nullptr;
    for (std::size_t index = 5; index < lines.size(); ++index) {
        const std::vector<std::string_view> fields = split_tabs(lines[index]);
        if (fields.size() != 2 + kSourceCount * 2) {
            throw std::invalid_argument("invalid checkpoint column count");
        }
        if (fields[0] == "P") {
            const auto inserted = records.emplace(std::string(fields[1]), PositionRecord{});
            if (!inserted.second) {
                throw std::invalid_argument("duplicate position in checkpoint");
            }
            inserted.first->second.value = parse_estimates(fields, 2);
            current = &inserted.first->second;
        } else if (fields[0] == "A") {
            if (current == nullptr) {
                throw std::invalid_argument("action before position in checkpoint");
            }
            const auto inserted = current->actions.emplace(std::string(fields[1]), ActionRecord{});
            if (!inserted.second) {
                throw std::invalid_argument("duplicate action in checkpoint");
            }
            inserted.first->second.by_source = parse_estimates(fields, 2);
        } else {
            throw std::invalid_argument("unknown checkpoint row");
        }
    }
    store.restore(std::move(records), parse_u64(values[1]), parse_u64(values[2]), parse_u64(values[3]));
    return store;
}

/*
{
  "責務": { "save_checkpoint_file": "一時ファイル経由で checkpoint を保存する" },
  "引数": { "store": "保存対象", "path": "保存先" },
  "戻り値": "なし",
  "エラー": { "std::runtime_error": "書き込みまたは改名に失敗" }
}
*/
void save_checkpoint_file(const ExperienceStore& store, const std::string& path) {
    const std::string temporary = path + ".tmp";
    {
        std::ofstream out(temporary, std::ios::binary | std::ios::trunc);
        out << serialize_checkpoint(store);
        out.flush();
        if (!out) {
            throw std::runtime_error("cannot write checkpoint: " + temporary);
        }
    }
    std::error_code error;
    std::filesystem::rename(temporary, path, error);
    if (error) {
        throw std::runtime_error("cannot replace checkpoint: " + path);
    }
}

/*
{
  "責務": { "load_checkpoint_file": "ファイル全体を読んで復元する" },
  "引数": { "path": "checkpoint ファイル" },
  "戻り値": { "store": "復元した store" },
  "エラー": { "std::runtime_error": "開けない", "std::invalid_argument": "内容が不正" }
}
*/
ExperienceStore load_checkpoint_file(const std::string& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        throw std::runtime_error("cannot open checkpoint: " + path);
    }
    const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    return deserialize_checkpoint(text);
}

} // namespace kadoka::shogi::mine_fox
