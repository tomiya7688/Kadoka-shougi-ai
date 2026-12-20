#include "kadoka/evaluation_program/official_manifest.hpp"

#include "kadoka/movegen.hpp"

#include <algorithm>
#include <iomanip>
#include <sstream>

namespace kadoka::evaluation_program {
namespace {

/*
{
  "責務": {
    "json_string": "文字列を JSON の文字列リテラルにする"
  },
  "処理": [
    "1: 引用符と円記号を逃がす",
    "2: 制御文字を逃がす",
    "3: 両端を引用符で囲む"
  ],
  "引数": {
    "text": "文字列"
  },
  "戻り値": {
    "literal": "JSON の文字列リテラル"
  },
  "副作用": {},
  "エラー": {}
}
*/
std::string json_string(const std::string_view text) {
    std::string literal = "\"";
    for (const char c : text) {
        if (c == '"' || c == '\\') {
            literal += '\\';
            literal += c;
        } else if (static_cast<unsigned char>(c) < 0x20) {
            std::ostringstream escaped;
            escaped << "\\u" << std::hex << std::setw(4) << std::setfill('0') << static_cast<int>(c);
            literal += escaped.str();
        } else {
            literal += c;
        }
    }
    literal += '"';
    return literal;
}

/*
{
  "責務": {
    "piece_letter": "駒種の USI の字を返す（打つ手に使う）"
  },
  "処理": [
    "1: 持ち駒にできる駒種の字を返す"
  ],
  "引数": {
    "type": "駒種"
  },
  "戻り値": {
    "letter": "大文字の字（対象外は空）"
  },
  "副作用": {},
  "エラー": {}
}
*/
char piece_letter(const shogi::PieceType type) {
    switch (type) {
    case shogi::PieceType::Pawn:
        return 'P';
    case shogi::PieceType::Lance:
        return 'L';
    case shogi::PieceType::Knight:
        return 'N';
    case shogi::PieceType::Silver:
        return 'S';
    case shogi::PieceType::Gold:
        return 'G';
    case shogi::PieceType::Bishop:
        return 'B';
    case shogi::PieceType::Rook:
        return 'R';
    default:
        return '?';
    }
}

/*
{
  "責務": {
    "square_text": "升目を USI の文字列（筋の数字と段の英字）にする"
  },
  "処理": [
    "1: 筋の数字を付ける",
    "2: 段を a から i の字にする"
  ],
  "引数": {
    "square": "升目"
  },
  "戻り値": {
    "text": "2文字の文字列"
  },
  "副作用": {},
  "エラー": {}
}
*/
std::string square_text(const shogi::Square square) {
    std::string text;
    text += static_cast<char>('0' + square.file);
    text += static_cast<char>('a' + square.rank - 1);
    return text;
}

} // namespace

/*
{
  "責務": {
    "build_official_manifest": "公式の個体の識別情報を JSON テキストにする（登録はしない）"
  },
  "処理": [
    "1: 式の hash・正準形・世代・系譜を書く",
    "2: 版と探索条件を書く",
    "3: 検査用の成績を書く",
    "4: 登録の未達を明示する"
  ],
  "引数": {
    "champion": "公式の個体",
    "optimizer": "進化の条件",
    "match": "対局の条件",
    "held_out": "検査用の勝率",
    "held_out_seed": "検査用の種"
  },
  "戻り値": {
    "json": "manifest の JSON テキスト"
  },
  "副作用": {},
  "エラー": {}
}
*/
std::string build_official_manifest(const Individual& champion, const OptimizerConfig& optimizer,
                                    const MatchConfig& match, const double held_out,
                                    const std::uint64_t held_out_seed) {
    std::ostringstream out;
    out << "{\n";
    out << "  \"schema\": " << json_string(kManifestVersion) << ",\n";
    out << "  \"name\": " << json_string("不気味な種") << ",\n";
    out << "  \"program\": {\n";
    out << "    \"hash\": " << json_string(champion.hash) << ",\n";
    out << "    \"canonical\": " << json_string(to_canonical_text(champion.program)) << ",\n";
    out << "    \"generation\": " << champion.generation << ",\n";
    out << "    \"fitness\": " << champion.fitness << ",\n";
    out << "    \"provenance\": {\"kind\": " << json_string(kind_name(champion.provenance.kind))
        << ", \"parent_hash\": " << json_string(champion.provenance.parent_hash)
        << ", \"second_parent_hash\": " << json_string(champion.provenance.second_parent_hash) << "}\n";
    out << "  },\n";
    out << "  \"versions\": {\"dsl\": " << json_string(kDslVersion)
        << ", \"feature_library\": " << json_string(kFeatureLibraryVersion) << "},\n";
    out << "  \"optimizer\": {\"name\": " << json_string("genetic_programming_baseline_v1")
        << ", \"population_size\": " << optimizer.population_size << ", \"generations\": " << optimizer.generations
        << ", \"elite_count\": " << optimizer.elite_count << ", \"tournament_size\": " << optimizer.tournament_size
        << ", \"seed\": " << optimizer.seed << "},\n";
    out << "  \"search_config\": {\"time_control\": " << json_string("fixed_depth_node_limit")
        << ", \"search_depth\": " << match.search_depth << ", \"node_limit\": " << match.node_limit
        << ", \"opening_count\": " << match.opening_count << ", \"opening_plies\": " << match.opening_plies
        << ", \"max_plies\": " << match.max_plies << ", \"match_seed\": " << match.seed << "},\n";
    out << "  \"held_out\": {\"rate\": " << held_out << ", \"seed\": " << held_out_seed << "},\n";
    out << "  \"registration\": {\"status\": " << json_string("not_registered") << ", \"pending\": ["
        << json_string("AI Pool / League 登録と持ち時間の対応は未達（Issue #302 に依存）") << ", "
        << json_string("Pure/Reference の登録は未達（Issue #317 に依存）") << "]}\n";
    out << "}\n";
    return out.str();
}

/*
{
  "責務": {
    "move_to_usi": "指し手を USI 形式の文字列にする"
  },
  "処理": [
    "1: 打つ手は駒種の字と * と升目にする",
    "2: 通常の手は升目の並びに成りの + を付ける"
  ],
  "引数": {
    "move": "指し手"
  },
  "戻り値": {
    "text": "USI 形式の文字列"
  },
  "副作用": {},
  "エラー": {}
}
*/
std::string move_to_usi(const shogi::Move& move) {
    if (move.is_drop()) {
        return std::string(1, piece_letter(move.drop_piece)) + "*" + square_text(move.to);
    }
    return square_text(*move.from) + square_text(move.to) + (move.promote ? "+" : "");
}

/*
{
  "責務": {
    "answer_symbolic_expert": "局面と候補手を評価し、記号 Expert の応答を作る（手番側の視点）"
  },
  "処理": [
    "1: 局面の評価と内訳を求める",
    "2: 合法手ごとに指した後の評価を求め、手番側の視点に直す",
    "3: 評価値の大きい順に並べる"
  ],
  "引数": {
    "evaluator": "検査済みの評価式",
    "position": "局面"
  },
  "戻り値": {
    "response": "応答"
  },
  "副作用": {},
  "エラー": [
    "なし（合法手が無い局面では順位は空）"
  ],
  "補足": [
    "確信度（安定性）は未達（Issue #16 の賢者メリースライム接続の定義に依存）"
  ]
}
*/
SymbolicExpertResponse answer_symbolic_expert(const ProgramEvaluator& evaluator, const shogi::Position& position) {
    SymbolicExpertResponse response;
    const auto trace = trace_program(evaluator.program(), position);
    response.score = evaluator.evaluate(position);
    response.contributions = trace.terms;
    response.program_hash = evaluator.hash();
    response.dsl_version = std::string(kDslVersion);

    for (const auto& move : shogi::generate_legal_moves(position)) {
        // 指した後は相手の手番なので、符号を反転して手番側の視点にする。
        const int after = evaluator.evaluate(position.after_move(move));
        response.ranking.push_back(ExpertCandidate{move_to_usi(move), -after});
    }
    std::stable_sort(response.ranking.begin(), response.ranking.end(),
                     [](const ExpertCandidate& a, const ExpertCandidate& b) {
                         if (a.score != b.score)
                             return a.score > b.score;
                         return a.move < b.move;
                     });
    return response;
}

} // namespace kadoka::evaluation_program
