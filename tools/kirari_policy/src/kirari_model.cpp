#include "kadoka/kirari_policy/kirari_model.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <iomanip>
#include <sstream>
#include <stdexcept>
#include <utility>

namespace kadoka::shogi::kirari {

namespace {

// 版の名前の長さの上限。ファイルとイベント記録を読みやすく保つ安全側の値（#469）
constexpr std::size_t kMaxVersionLength = 64;

// 隠れ層の幅の上限。validate_config と同じ値（#469）
constexpr std::uint32_t kMaxHiddenDim = 256;

/*
{
  "責務": { "valid_version": "版の名前が書式に合うかを判定する" },
  "処理": ["1 文字以上 64 文字以下で、空白と制御文字を含まないかを見る"],
  "引数": { "model_version": "判定する版の名前" },
  "戻り値": { "valid": "書式に合えば true" }
}
*/
bool valid_version(const std::string& model_version) {
    if (model_version.empty() || model_version.size() > kMaxVersionLength) {
        return false;
    }
    return std::all_of(model_version.begin(), model_version.end(), [](char ch) {
        const auto value = static_cast<unsigned char>(ch);
        return value > 0x20U && value != 0x7FU;
    });
}

/*
{
  "責務": { "validate_weights": "重みの形と値が KirariPolicyNetwork の書式に合うかを確かめる" },
  "処理": [
    "H が上限内か、隠れ層の幅が 1 以上 256 以下かを見る",
    "入力幅が input_dimension(H) と一致し、各配列の件数が形から定まる件数と一致するかを見る",
    "すべての値が有限であるかを見る"
  ],
  "引数": { "weights": "確かめる重み" },
  "エラー": { "std::invalid_argument": "形または値が不正" }
}
*/
void validate_weights(const KirariWeights& weights) {
    if (weights.history_length > kMaxHistoryLength) {
        throw std::invalid_argument("kirari model history_length must be at most 64");
    }
    if (weights.hidden_dim == 0U || weights.hidden_dim > kMaxHiddenDim) {
        throw std::invalid_argument("kirari model hidden_dim must be between 1 and 256");
    }
    const std::size_t input = input_dimension(weights.history_length);
    const std::size_t hidden = weights.hidden_dim;
    if (weights.input_dim != input) {
        throw std::invalid_argument("kirari model input_dim does not match history_length");
    }
    if (weights.w_input.size() != hidden * input || weights.w_move.size() != hidden * kMoveInputDim ||
        weights.bias.size() != hidden || weights.out.size() != hidden) {
        throw std::invalid_argument("kirari model array length does not match the shape");
    }
    const auto all_finite = [](const std::vector<double>& values) {
        return std::all_of(values.begin(), values.end(), [](double value) { return std::isfinite(value); });
    };
    if (!all_finite(weights.w_input) || !all_finite(weights.w_move) || !all_finite(weights.bias) ||
        !all_finite(weights.out)) {
        throw std::invalid_argument("kirari model values must be finite");
    }
}

/*
{
  "責務": { "write_array": "名前と件数の行の後に、数値を空白で区切って 1 行に書く" },
  "引数": {
    "out": "書き出し先",
    "name": "配列の名前",
    "values": "書く数値の列"
  },
  "副作用": { "out": "行を 2 行分書き足す" }
}
*/
void write_array(std::ostringstream& out, const char* name, const std::vector<double>& values) {
    out << name << ' ' << values.size() << '\n';
    for (std::size_t i = 0; i < values.size(); ++i) {
        if (i > 0) {
            out << ' ';
        }
        out << values[i];
    }
    out << '\n';
}

/*
{
  "責務": { "expect_word": "次の語が指定のキーワードであることを確かめる" },
  "引数": {
    "in": "読み取り元",
    "keyword": "期待するキーワード"
  },
  "エラー": { "std::runtime_error": "次の語が一致しない、または読めない" }
}
*/
void expect_word(std::istream& in, const char* keyword) {
    std::string token;
    if (!(in >> token) || token != keyword) {
        throw std::runtime_error(std::string("kirari model expected keyword ") + keyword);
    }
}

/*
{
  "責務": { "read_array": "名前と件数の行を読み、件数が期待どおりで値がすべて有限の配列を読む" },
  "引数": {
    "in": "読み取り元",
    "name": "期待する配列の名前",
    "expected": "期待する件数",
    "values": "読んだ値を入れる先（上書きする）"
  },
  "副作用": { "values": "読んだ値で置き換わる" },
  "エラー": { "std::runtime_error": "名前・件数・数値のいずれかが不正" }
}
*/
void read_array(std::istream& in, const char* name, std::size_t expected, std::vector<double>& values) {
    expect_word(in, name);
    std::size_t count = 0;
    if (!(in >> count) || count != expected) {
        throw std::runtime_error(std::string("kirari model array has an unexpected length: ") + name);
    }
    values.clear();
    values.reserve(expected);
    for (std::size_t i = 0; i < expected; ++i) {
        double value = 0.0;
        if (!(in >> value) || !std::isfinite(value)) {
            throw std::runtime_error(std::string("kirari model value is not a finite number in ") + name);
        }
        values.push_back(value);
    }
}

} // namespace

/*
{
  "責務": { "serialize_model": "版の名前と重みを、テキストの書式にして返す" },
  "処理": [
    "版の名前が空白を含まず、長さが範囲内かを確かめる",
    "H・隠れ層の幅・入力幅が互いに整合し、配列の長さが一致するかを確かめる",
    "すべての値が有限であることを確かめ、17 桁の数値で 1 行ずつ書く"
  ],
  "引数": { "model": "保存する版と重み" },
  "戻り値": { "text": "ファイルの内容" },
  "エラー": { "std::invalid_argument": "版の名前、形、値のいずれかが不正" }
}
*/
std::string serialize_model(const KirariModelFile& model) {
    if (!valid_version(model.model_version)) {
        throw std::invalid_argument("kirari model_version must be 1 to 64 characters without spaces");
    }
    validate_weights(model.weights);
    const KirariWeights& weights = model.weights;
    std::ostringstream out;
    // 17 桁で書けば double は往復で同じ値に戻る
    out << std::setprecision(17);
    out << "kirari_model " << kKirariModelFormatVersion << '\n';
    out << "model_version " << model.model_version << '\n';
    out << "history_length " << weights.history_length << '\n';
    out << "hidden_dim " << weights.hidden_dim << '\n';
    out << "input_dim " << weights.input_dim << '\n';
    write_array(out, "w_input", weights.w_input);
    write_array(out, "w_move", weights.w_move);
    write_array(out, "bias", weights.bias);
    write_array(out, "out", weights.out);
    return out.str();
}

/*
{
  "責務": { "parse_model": "テキストの書式から版の名前と重みを読み取る" },
  "処理": [
    "書式の版番号、キーワードの順、件数を 1 つずつ確かめる",
    "H から定まる入力幅と、配列の件数が一致するかを確かめる",
    "数値が有限であり、余分な文字が無いことを確かめる"
  ],
  "引数": { "text": "ファイルの内容" },
  "戻り値": { "model": "読み取った版と重み" },
  "エラー": { "std::runtime_error": "書式、件数、数値、版の名前が不正" }
}
*/
KirariModelFile parse_model(const std::string& text) {
    std::istringstream in(text);
    expect_word(in, "kirari_model");
    std::uint32_t format = 0;
    if (!(in >> format) || format != kKirariModelFormatVersion) {
        throw std::runtime_error("kirari model format version is not supported");
    }
    KirariModelFile model;
    expect_word(in, "model_version");
    if (!(in >> model.model_version) || !valid_version(model.model_version)) {
        throw std::runtime_error("kirari model_version is invalid");
    }
    expect_word(in, "history_length");
    if (!(in >> model.weights.history_length) || model.weights.history_length > kMaxHistoryLength) {
        throw std::runtime_error("kirari model history_length is out of range");
    }
    expect_word(in, "hidden_dim");
    if (!(in >> model.weights.hidden_dim) || model.weights.hidden_dim == 0U ||
        model.weights.hidden_dim > kMaxHiddenDim) {
        throw std::runtime_error("kirari model hidden_dim is out of range");
    }
    expect_word(in, "input_dim");
    if (!(in >> model.weights.input_dim) || model.weights.input_dim != input_dimension(model.weights.history_length)) {
        throw std::runtime_error("kirari model input_dim does not match history_length");
    }
    const std::size_t hidden = model.weights.hidden_dim;
    const std::size_t input = model.weights.input_dim;
    read_array(in, "w_input", hidden * input, model.weights.w_input);
    read_array(in, "w_move", hidden * kMoveInputDim, model.weights.w_move);
    read_array(in, "bias", hidden, model.weights.bias);
    read_array(in, "out", hidden, model.weights.out);
    std::string extra;
    if (in >> extra) {
        throw std::runtime_error("kirari model has trailing data");
    }
    return model;
}

/*
{
  "責務": { "save_model_file": "版の名前と重みを指定のファイルへ保存する" },
  "処理": [
    "内容を serialize_model で作り、同じ場所の一時ファイルへ書く",
    "書き終えた一時ファイルを指定の名前へ置き換える（途中で壊れた中身を残さない）"
  ],
  "引数": {
    "path": "保存先のファイル名",
    "model": "保存する版と重み"
  },
  "副作用": { "ファイル": "保存先のファイルを作るか置き換える" },
  "エラー": { "std::invalid_argument": "版または重みが不正", "std::runtime_error": "書き込みや置き換えに失敗" }
}
*/
void save_model_file(const std::string& path, const KirariModelFile& model) {
    const std::string text = serialize_model(model);
    const std::string temp_path = path + ".tmp";
    {
        std::ofstream out(temp_path, std::ios::binary | std::ios::trunc);
        if (!out) {
            throw std::runtime_error("kirari model file could not be opened for writing");
        }
        out << text;
        out.flush();
        if (!out) {
            std::remove(temp_path.c_str());
            throw std::runtime_error("kirari model file write failed");
        }
    }
    if (std::rename(temp_path.c_str(), path.c_str()) != 0) {
        std::remove(temp_path.c_str());
        throw std::runtime_error("kirari model file could not be replaced");
    }
}

/*
{
  "責務": { "load_model_or_fallback": "保存済みの重みを読み込む。失敗した時は設定から作った未学習の重みへ fallback し、理由を記録する" },
  "処理": [
    "ファイルを開いて parse_model で読み、H・隠れ層の幅が設定と一致するかを確かめる",
    "一致すれば重みを取り込んで loaded = true にする",
    "どこかで失敗したら、設定から作った未学習の重みのまま、理由を reason に書く"
  ],
  "引数": {
    "path": "読込元のファイル名",
    "config": "設定。H と隠れ層の幅を読込結果と照らす"
  },
  "戻り値": { "load": "読込の結果（network は必ず使える状態）" },
  "エラー": { "std::invalid_argument": "設定が範囲外の時のみ（KirariPolicyNetwork と同じ）" },
  "補足": ["読込の失敗（ファイルが無い、書式の誤り、設定との不一致）は例外にせず fallback にする"]
}
*/
KirariModelLoad load_model_or_fallback(const std::string& path, const KirariPolicyConfig& config) {
    KirariModelLoad result{KirariPolicyNetwork(config)};
    try {
        std::ifstream in(path, std::ios::binary);
        if (!in) {
            throw std::runtime_error("kirari model file could not be opened");
        }
        std::ostringstream buffer;
        buffer << in.rdbuf();
        const KirariModelFile model = parse_model(buffer.str());
        if (model.weights.history_length != config.history_length) {
            throw std::runtime_error("kirari model history_length does not match the config");
        }
        if (model.weights.hidden_dim != config.hidden_dim) {
            throw std::runtime_error("kirari model hidden_dim does not match the config");
        }
        // import_weights は検査を通った時だけ置き換えるので、失敗しても network は設定どおりのまま
        result.network.import_weights(model.weights);
        result.loaded = true;
        result.model_version = model.model_version;
    } catch (const std::exception& error) {
        result.loaded = false;
        result.model_version.clear();
        result.reason = error.what();
    }
    return result;
}

/*
{
  "責務": { "publish": "新しい版を追加し、現在の版にする" },
  "処理": ["同じ名前の版が無いことを確かめ、重みの複製と共に追加して使用順の末尾に積む"],
  "引数": {
    "model_version": "版の名前。空白を含まず 1 文字以上 64 文字以下",
    "weights": "その版の重み"
  },
  "副作用": { "版": "追加され、現在の版になる。出来事 publish を記録する" },
  "エラー": { "std::invalid_argument": "版の名前が不正、同じ名前の版が既にある、または重みが不正" }
}
*/
void KirariModelVersions::publish(const std::string& model_version, const KirariWeights& weights) {
    if (!valid_version(model_version)) {
        throw std::invalid_argument("kirari model_version must be 1 to 64 characters without spaces");
    }
    const bool duplicate = std::any_of(entries_.begin(), entries_.end(), [&model_version](const Entry& entry) {
        return entry.model_version == model_version;
    });
    if (duplicate) {
        throw std::invalid_argument("kirari model_version already exists");
    }
    validate_weights(weights);
    entries_.push_back(Entry{model_version, weights});
    active_stack_.push_back(entries_.size() - 1);
    events_.push_back(KirariModelEvent{"publish", model_version, ""});
}

/*
{
  "責務": { "rollback": "現在の版を取り消し、直前に使っていた版へ戻す" },
  "処理": [
    "使用順に直前の版があるかを確かめる",
    "あれば現在の版を外し、直前の版を現在にする。出来事 rollback を記録する",
    "無ければ何も変えず、出来事 rollback_refused を記録する"
  ],
  "戻り値": { "rolled_back": "戻せた時 true" },
  "副作用": { "現在の版": "戻せた時だけ変わる。出来事を 1 件記録する" }
}
*/
bool KirariModelVersions::rollback() {
    if (active_stack_.size() < 2U) {
        const std::string current = active_stack_.empty() ? std::string() : active_version();
        events_.push_back(KirariModelEvent{"rollback_refused", current, "直前の版が無いため戻せない"});
        return false;
    }
    const std::string undone = entries_[active_stack_.back()].model_version;
    active_stack_.pop_back();
    const std::string& restored = entries_[active_stack_.back()].model_version;
    events_.push_back(KirariModelEvent{"rollback", restored, "取り消した版: " + undone});
    return true;
}

/*
{
  "責務": { "active_version": "現在の版の名前を返す" },
  "戻り値": { "model_version": "現在の版の名前" },
  "エラー": { "std::logic_error": "版が 1 つも無い" }
}
*/
const std::string& KirariModelVersions::active_version() const {
    if (active_stack_.empty()) {
        throw std::logic_error("kirari model has no active version");
    }
    return entries_[active_stack_.back()].model_version;
}

/*
{
  "責務": { "active_weights": "現在の版の重みを返す" },
  "戻り値": { "weights": "現在の版の重みへの参照" },
  "エラー": { "std::logic_error": "版が 1 つも無い" }
}
*/
const KirariWeights& KirariModelVersions::active_weights() const {
    if (active_stack_.empty()) {
        throw std::logic_error("kirari model has no active version");
    }
    return entries_[active_stack_.back()].weights;
}

/*
{
  "責務": { "events": "出来事の記録を追加順に返す" },
  "戻り値": { "events": "出来事の記録の一覧" }
}
*/
const std::vector<KirariModelEvent>& KirariModelVersions::events() const noexcept {
    return events_;
}

} // namespace kadoka::shogi::kirari
