#include "kadoka/mine_fox/fox_package.hpp"

#include "kadoka/runtime/player_api.hpp"

#include <fstream>
#include <istream>
#include <iterator>
#include <ostream>
#include <stdexcept>
#include <system_error>

namespace kadoka::shogi::mine_fox {

namespace {

/*
{
  "責務": { "has_move": "探索結果が着手を含むかを判定する" },
  "引数": { "result": "FoxEngine の探索結果" },
  "戻り値": { "has_move": "終局や合法手なしの停止でなければ true" }
}
*/
bool has_move(const SearchResult& result) {
    return result.info.find("stop=") == std::string::npos;
}

/*
{
  "責務": { "piece_code": "打てる駒種を行プロトコルの1文字にする" },
  "引数": { "piece": "打つ駒種" },
  "戻り値": { "code": "P L N S G B R のどれか" },
  "エラー": { "std::invalid_argument": "打てない駒種" }
}
*/
char piece_code(PieceType piece) {
    switch (piece) {
    case PieceType::Pawn:
        return 'P';
    case PieceType::Lance:
        return 'L';
    case PieceType::Knight:
        return 'N';
    case PieceType::Silver:
        return 'S';
    case PieceType::Gold:
        return 'G';
    case PieceType::Bishop:
        return 'B';
    case PieceType::Rook:
        return 'R';
    default:
        throw std::invalid_argument("piece cannot be dropped");
    }
}

/*
{
  "責務": { "write_decision": "探索結果を応答の行にする" },
  "引数": { "output": "出力先", "result": "探索結果" },
  "副作用": { "output": "move か action と、付帯の行が書かれる" }
}
*/
void write_decision(std::ostream& output, const SearchResult& result) {
    if (!has_move(result)) {
        output << "action resign\n";
    } else if (const Move& move = result.best_move; move.from) {
        output << "move normal " << static_cast<int>(move.from->file) << ' ' << static_cast<int>(move.from->rank) << ' '
               << static_cast<int>(move.to.file) << ' ' << static_cast<int>(move.to.rank) << ' '
               << (move.promote ? 1 : 0) << '\n';
    } else {
        output << "move drop " << piece_code(move.drop_piece) << ' ' << static_cast<int>(move.to.file) << ' '
               << static_cast<int>(move.to.rank) << '\n';
    }
    output << "score_cp " << result.score_cp << '\n';
    output << "nodes " << result.nodes << '\n';
    output << "depth " << static_cast<unsigned>(result.depth) << '\n';
    output << "info " << result.info << '\n';
}

} // namespace

/*
{
  "責務": { "save_checkpoint_file": "一時ファイル経由で checkpoint を保存する" },
  "引数": { "store": "経験表", "path": "保存先" },
  "エラー": { "std::runtime_error": "書き込みか改名に失敗した" }
}
*/
void save_checkpoint_file(const ExperienceStore& store, const std::filesystem::path& path) {
    const std::string text = serialize_checkpoint(store);
    std::filesystem::path temporary = path;
    temporary += ".tmp";
    {
        std::ofstream file(temporary, std::ios::binary | std::ios::trunc);
        file.write(text.data(), static_cast<std::streamsize>(text.size()));
        file.flush();
        if (!file) {
            throw std::runtime_error("cannot write checkpoint");
        }
    }
    std::error_code error;
    std::filesystem::rename(temporary, path, error);
    if (error) {
        throw std::runtime_error("cannot replace checkpoint: " + error.message());
    }
}

/*
{
  "責務": { "load_checkpoint_file": "checkpoint ファイルを読んで復元する" },
  "引数": { "path": "読み込むファイル" },
  "戻り値": { "store": "経験表" },
  "エラー": { "std::runtime_error": "ファイルを開けない", "std::invalid_argument": "内容が壊れている" }
}
*/
ExperienceStore load_checkpoint_file(const std::filesystem::path& path) {
    std::ifstream file(path, std::ios::binary);
    if (!file) {
        throw std::runtime_error("cannot open checkpoint");
    }
    const std::string text{std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
    return deserialize_checkpoint(text);
}

/*
{
  "責務": { "decide_player_action": "観測 JSON から行動 JSON を作る" },
  "引数": { "engine": "コン", "observation_json": "観測" },
  "戻り値": { "action_json": "行動" },
  "エラー": { "std::invalid_argument": "観測が不正" }
}
*/
std::string decide_player_action(FoxEngine& engine, std::string_view observation_json) {
    const runtime::PlayerObservation observation = runtime::deserialize_player_observation(observation_json);
    const Position position = Position::from_sfen(observation.sfen);
    const SearchResult result = engine.search(position, SearchLimits{});
    return runtime::serialize_player_action(has_move(result) ? runtime::PlayerAction::move_action(result.best_move)
                                                             : runtime::PlayerAction::resign_action());
}

/*
{
  "責務": { "serve_process_protocol": "依頼を読み、応答を書くことを入力の終端まで繰り返す" },
  "引数": { "input": "入力", "output": "出力", "engine": "コン", "trace": "trace の出力先か null" },
  "戻り値": { "handled": "応答数" },
  "エラー": { "std::invalid_argument": "依頼の形式が不正" }
}
*/
std::size_t serve_process_protocol(std::istream& input, std::ostream& output, FoxEngine& engine, std::ostream* trace) {
    std::size_t handled = 0;
    std::string line;
    while (std::getline(input, line)) {
        if (line.empty() || line == "\r") {
            continue;
        }
        if (line.rfind("request ", 0) != 0) {
            throw std::invalid_argument("request line expected");
        }
        const std::string id = line.substr(8, line.find_last_not_of('\r') - 7);
        if (id.empty() || id.find_first_not_of("0123456789") != std::string::npos) {
            throw std::invalid_argument("invalid request id");
        }
        std::string sfen;
        bool agreement = false;
        bool ended = false;
        while (std::getline(input, line)) {
            if (!line.empty() && line.back() == '\r') {
                line.pop_back();
            }
            if (line == "end") {
                ended = true;
                break;
            }
            if (line.rfind("sfen ", 0) == 0) {
                sfen = line.substr(5);
            } else if (line == "interaction mutual_impasse_offer") {
                agreement = true;
            }
            // time_ms・nodes・depth は探索をしないため使わない
        }
        if (!ended || sfen.empty()) {
            throw std::invalid_argument("incomplete request");
        }
        if (agreement) {
            output << "result " << id << "\nagreement decline\nend\n" << std::flush;
        } else {
            const SearchResult result = engine.search(Position::from_sfen(sfen), SearchLimits{});
            output << "result " << id << '\n';
            write_decision(output, result);
            output << "end\n" << std::flush;
            if (trace != nullptr && has_move(result)) {
                *trace << trace_to_json(engine.last_trace()) << '\n' << std::flush;
            }
        }
        ++handled;
    }
    return handled;
}

} // namespace kadoka::shogi::mine_fox
