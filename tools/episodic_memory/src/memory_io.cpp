#include "kadoka/episodic/memory_io.hpp"

#include <cstdio>
#include <cstdlib>
#include <sstream>
#include <stdexcept>
#include <vector>

namespace kadoka::episodic {

namespace {

constexpr const char* kFormatName = "kadoka-episodic-memory";
constexpr int kFormatVersion = 1;

// {
//   責務: [hex_double: 実数を、往復しても失われない16進浮動小数点の文字列にする],
//   処理: [1: %a で書式化する],
//   引数: [value: 実数],
//   戻り値: [文字列],
//   副作用: [なし]
// }
std::string hex_double(double value) {
    char buffer[64];
    std::snprintf(buffer, sizeof(buffer), "%a", value);
    return buffer;
}

// {
//   責務: [parse_double: 16進浮動小数点または10進の文字列を実数にする],
//   処理: [1: strtod で全体を解析する] [2: 解析できなければ例外にする],
//   引数: [token: 文字列],
//   戻り値: [実数],
//   副作用: [なし],
//   エラー: [解析できない、または末尾に余りがあれば std::invalid_argument]
// }
double parse_double(const std::string& token) {
    char* end = nullptr;
    const double value = std::strtod(token.c_str(), &end);
    if (token.empty() || end == nullptr || *end != '\0') {
        throw std::invalid_argument("数値の解析に失敗しました");
    }
    return value;
}

// {
//   責務: [next_token: 入力から次の空白区切りの語を取り出す],
//   処理: [1: 語を読む] [2: 空なら例外にする],
//   引数: [in: 入力ストリーム],
//   戻り値: [語],
//   副作用: [入力を進める],
//   エラー: [語が無い場合は std::invalid_argument]
// }
std::string next_token(std::istringstream& in) {
    std::string token;
    if (!(in >> token)) {
        throw std::invalid_argument("行の項目が足りません");
    }
    return token;
}

// {
//   責務: [next_uint: 次の語を符号なし整数として読む],
//   処理: [1: 語を読む] [2: 数字だけからなることを確かめて変換する],
//   引数: [in: 入力ストリーム],
//   戻り値: [整数],
//   副作用: [入力を進める],
//   エラー: [数字でなければ std::invalid_argument]
// }
std::uint64_t next_uint(std::istringstream& in) {
    const std::string token = next_token(in);
    if (token.empty() || token.find_first_not_of("0123456789") != std::string::npos) {
        throw std::invalid_argument("整数の解析に失敗しました");
    }
    return std::stoull(token);
}

} // namespace

// {
//   責務: [serialize_memory: 経験の記憶を、正確に読み戻せるテキスト形式へ書き出す],
//   処理: [
//     1: 見出し（形式名・版・次元・件数）を書く,
//     2: 各経験を、番号・ゲーム・局面・親・着手・結果・信頼度・重要度・版・形式版・可視性・利用実績・合法手・埋め込みの順に1行で書く
//   ],
//   引数: [store: 書き出す記憶],
//   戻り値: [テキスト形式の内容],
//   副作用: [なし],
//   エラー: [ゲーム名が空・空白入りなら std::invalid_argument]
// }
std::string serialize_memory(const EpisodicMemoryStore& store) {
    std::ostringstream out;
    out << kFormatName << ' ' << kFormatVersion << '\n';
    out << "dim " << store.dim() << '\n';
    out << "count " << store.size() << '\n';
    for (const MemoryEntry& e : store.entries()) {
        if (e.game.empty() || e.game.find_first_of(" \t\r\n") != std::string::npos) {
            throw std::invalid_argument("ゲーム名は空でなく、空白を含まないこと");
        }
        out << e.id << ' ' << e.game << ' ' << e.state_key << ' ' << e.parent_game_id << ' ' << e.played_action << ' '
            << hex_double(e.result) << ' ' << hex_double(e.confidence) << ' ' << hex_double(e.importance) << ' '
            << e.model_version << ' ' << e.schema_version << ' ' << (e.visibility == Visibility::PrivateOnly ? 1 : 0)
            << ' ' << e.uses << ' ' << e.helpful << ' ' << e.harmful << ' ' << e.legal_actions.size();
        for (const std::uint32_t action : e.legal_actions) {
            out << ' ' << action;
        }
        for (const float v : e.embedding) {
            out << ' ' << hex_double(static_cast<double>(v));
        }
        out << '\n';
    }
    return out.str();
}

// {
//   責務: [deserialize_memory: serialize_memory の出力から経験の記憶を復元する],
//   処理: [
//     1: 形式名と版を確かめ、次元と件数を読む,
//     2: 件数分の行を解析して経験にする,
//     3: replace_entries で形式を検証しながら記憶を作る
//   ],
//   引数: [text: テキスト形式の内容],
//   戻り値: [復元した記憶],
//   副作用: [なし],
//   エラー: [形式違反・件数違い・解析失敗は std::invalid_argument]
// }
EpisodicMemoryStore deserialize_memory(std::string_view text) {
    std::istringstream in{std::string(text)};
    std::string line;
    if (!std::getline(in, line) || line != std::string(kFormatName) + ' ' + std::to_string(kFormatVersion)) {
        throw std::invalid_argument("形式名または版が違います");
    }
    std::istringstream dim_line;
    if (!std::getline(in, line)) {
        throw std::invalid_argument("次元の行がありません");
    }
    dim_line.str(line);
    if (next_token(dim_line) != "dim") {
        throw std::invalid_argument("次元の見出しが違います");
    }
    const auto dim = static_cast<std::size_t>(next_uint(dim_line));

    if (!std::getline(in, line)) {
        throw std::invalid_argument("件数の行がありません");
    }
    std::istringstream count_line(line);
    if (next_token(count_line) != "count") {
        throw std::invalid_argument("件数の見出しが違います");
    }
    const auto count = static_cast<std::size_t>(next_uint(count_line));

    std::vector<MemoryEntry> entries;
    entries.reserve(count);
    for (std::size_t i = 0; i < count; ++i) {
        if (!std::getline(in, line)) {
            throw std::invalid_argument("経験の行が件数より少ないです");
        }
        std::istringstream row(line);
        MemoryEntry e;
        e.id = next_uint(row);
        e.game = next_token(row);
        e.state_key = next_uint(row);
        e.parent_game_id = next_uint(row);
        e.played_action = static_cast<std::uint32_t>(next_uint(row));
        e.result = parse_double(next_token(row));
        e.confidence = parse_double(next_token(row));
        e.importance = parse_double(next_token(row));
        e.model_version = static_cast<std::uint32_t>(next_uint(row));
        e.schema_version = static_cast<std::uint32_t>(next_uint(row));
        const auto visibility = next_uint(row);
        if (visibility > 1) {
            throw std::invalid_argument("可視性の値が範囲外です");
        }
        e.visibility = visibility == 1 ? Visibility::PrivateOnly : Visibility::DeployAccessible;
        e.uses = static_cast<std::uint32_t>(next_uint(row));
        e.helpful = static_cast<std::uint32_t>(next_uint(row));
        e.harmful = static_cast<std::uint32_t>(next_uint(row));
        const auto legal_count = static_cast<std::size_t>(next_uint(row));
        for (std::size_t k = 0; k < legal_count; ++k) {
            e.legal_actions.push_back(static_cast<std::uint32_t>(next_uint(row)));
        }
        e.embedding.reserve(dim);
        for (std::size_t d = 0; d < dim; ++d) {
            e.embedding.push_back(static_cast<float>(parse_double(next_token(row))));
        }
        std::string extra;
        if (row >> extra) {
            throw std::invalid_argument("経験の行に余分な項目があります");
        }
        entries.push_back(std::move(e));
    }
    if (std::getline(in, line) && !line.empty()) {
        throw std::invalid_argument("件数より多い行があります");
    }

    EpisodicMemoryStore store(dim);
    store.replace_entries(std::move(entries));
    return store;
}

} // namespace kadoka::episodic
