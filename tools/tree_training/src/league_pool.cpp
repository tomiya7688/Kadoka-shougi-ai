#include "kadoka/tree_training/league_pool.hpp"

#include "kadoka/json/json_document.hpp"

#include <algorithm>
#include <cstddef>
#include <exception>
#include <fstream>
#include <optional>
#include <stdexcept>
#include <string>
#include <system_error>
#include <vector>

namespace kadoka::tree_training {

namespace {

// {
//   責務: [kLeaguePoolDatasetId: リーグの棋譜に付ける dataset_id の固定値],
//   補足: [同じ学習の中で、リーグの棋譜と自己対局の棋譜の識別子が混ざらないようにする]
// }
constexpr const char* kLeaguePoolDatasetId = "league_pool";

// {
//   責務: [sanitize_identifier_part: 文字列を識別子に使える文字だけにする],
//   処理: [1: 英数字と _ : . - はそのまま残す] [2: それ以外の文字は _ にする],
//   引数: [text: 元の文字列],
//   戻り値: [safe: 識別子に使える文字列（空なら _ にする）],
//   副作用: [なし],
//   エラー: [なし]
// }
std::string sanitize_identifier_part(const std::string& text) {
    std::string safe;
    safe.reserve(text.size());
    for (const char c : text) {
        const bool ok = (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_' ||
                        c == ':' || c == '.' || c == '-';
        safe += ok ? c : '_';
    }
    return safe.empty() ? std::string("_") : safe;
}

// {
//   責務: [read_moves: moves の配列を USI の文字列の列にする],
//   処理: [1: 配列でなければ失敗にする] [2: 各要素が文字列でなければ失敗にする],
//   引数: [node: moves の値],
//   戻り値: [moves: USI の指し手の列],
//   副作用: [なし],
//   エラー: [形式が違えば nullopt 相当として false を返す]
// }
bool read_moves(const kadoka::shogi::json::Node& node, std::vector<std::string>& moves) {
    if (node.kind != kadoka::shogi::json::Kind::Array)
        return false;
    for (const kadoka::shogi::json::Node& move : node.values) {
        if (move.kind != kadoka::shogi::json::Kind::String)
            return false;
        moves.push_back(move.text);
    }
    return true;
}

} // namespace

std::optional<GameRecord> parse_usi_match_row(const std::string& line, const std::string& dataset_id,
                                              const std::string& game_id) {
    kadoka::shogi::json::Node root{};
    try {
        root = kadoka::shogi::json::parse(line);
    } catch (const std::exception&) {
        return std::nullopt;
    }
    if (root.kind != kadoka::shogi::json::Kind::Object)
        return std::nullopt;

    const kadoka::shogi::json::Node* moves_node = root.find("moves");
    const kadoka::shogi::json::Node* result_node = root.find("result");
    const kadoka::shogi::json::Node* a_black_node = root.find("a_is_black");
    if (moves_node == nullptr || result_node == nullptr || a_black_node == nullptr)
        return std::nullopt;
    if (result_node->kind != kadoka::shogi::json::Kind::String ||
        a_black_node->kind != kadoka::shogi::json::Kind::Boolean)
        return std::nullopt;

    GameRecord game{};
    game.dataset_id = dataset_id;
    game.game_id = game_id;
    // リーグの棋譜は自己対局ではないので、データ源は League にして統計を分ける。
    game.source = DataSource::League;
    if (!read_moves(*moves_node, game.moves_usi))
        return std::nullopt;

    // usi_match の結果は、対局の a と b の勝ちで書かれている。a が先手なら a_win は先手の勝ち。
    const bool a_is_black = a_black_node->boolean;
    const std::string& result = result_node->text;
    if (result == "a_win")
        game.result = a_is_black ? GameResult::BlackWin : GameResult::WhiteWin;
    else if (result == "b_win")
        game.result = a_is_black ? GameResult::WhiteWin : GameResult::BlackWin;
    else if (result == "draw")
        game.result = GameResult::Draw;
    else
        return std::nullopt;
    return game;
}

LeaguePoolLoad load_league_pool(const std::filesystem::path& directory) {
    std::error_code error;
    if (!std::filesystem::is_directory(directory, error))
        throw std::invalid_argument("league games directory must exist: " + directory.string());

    // 読む順を決めるため、.jsonl のファイルを名前順に並べる（同じフォルダなら同じ結果になる）。
    std::vector<std::filesystem::path> files;
    for (const std::filesystem::directory_entry& entry : std::filesystem::directory_iterator(directory, error)) {
        if (entry.is_regular_file(error) && entry.path().extension() == ".jsonl")
            files.push_back(entry.path());
    }
    if (error)
        throw std::invalid_argument("league games directory cannot be read: " + directory.string());
    std::sort(files.begin(), files.end(), [](const std::filesystem::path& a, const std::filesystem::path& b) {
        return a.filename().string() < b.filename().string();
    });

    LeaguePoolLoad load{};
    for (const std::filesystem::path& file : files) {
        std::ifstream input(file);
        if (!input)
            throw std::invalid_argument("league games file cannot be opened: " + file.string());
        ++load.files;
        const std::string stem = sanitize_identifier_part(file.stem().string());
        std::string line;
        std::size_t line_index = 0;
        while (std::getline(input, line)) {
            // Windows の改行（CRLF）の CR は取り除く。
            if (!line.empty() && line.back() == '\r')
                line.pop_back();
            if (line.empty())
                continue;
            // game_id は ファイル名・行番号から作るので、読んだ棋譜は重ならない。
            const std::string game_id = stem + "-" + std::to_string(line_index);
            ++line_index;
            std::optional<GameRecord> game = parse_usi_match_row(line, kLeaguePoolDatasetId, game_id);
            if (game)
                load.games.push_back(std::move(*game));
            else
                ++load.skipped_rows;
        }
    }
    return load;
}

} // namespace kadoka::tree_training
