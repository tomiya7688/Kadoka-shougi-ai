#include "kadoka/alpha_beta/evaluation_terms.hpp"

#include <iostream>
#include <stdexcept>
#include <string>

namespace {

using namespace kadoka::alpha_beta;
using kadoka::shogi::Position;

// {
//   責務: [require: 条件が偽なら失敗理由つきで例外を送出する],
//   引数: [condition: 期待条件] [message: 失敗理由],
//   戻り値: [],
//   エラー: [期待条件が偽ならruntime_error]
// }
void require(const bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

// {
//   責務: [rejects: spec が invalid_argument で拒否されるかを返す],
//   引数: [spec: 解析する文字列],
//   戻り値: [rejected: 拒否されたらtrue],
//   エラー: [なし]
// }
bool rejects(const std::string& spec) {
    try {
        (void)make_evaluator_from_spec(spec);
    } catch (const std::invalid_argument&) {
        return true;
    }
    return false;
}

// {
//   責務: [test_startpos_symmetric: 初期局面で全項目が0になることを確かめる],
//   引数: [なし], 戻り値: [], エラー: [不一致ならruntime_error]
// }
void test_startpos_symmetric() {
    const Position start = Position::startpos();
    require(MaterialTerm{}.evaluate(start) == 0, "material startpos");
    require(KingSafetyTerm{}.evaluate(start) == 0, "king_safety startpos");
    require(MobilityTerm{}.evaluate(start) == 0, "mobility startpos");
    require(PieceSquareTerm{}.evaluate(start) == 0, "piece_square startpos");
    require(PawnAdvanceTerm{}.evaluate(start) == 0, "pawn_advance startpos");
    require(HangingPieceTerm{}.evaluate(start) == 0, "hanging startpos");
}

// {
//   責務: [test_material_sign: 先手に金が多い局面で先手番は正・後手番は負になることを確かめる],
//   引数: [なし], 戻り値: [], エラー: [不一致ならruntime_error]
// }
void test_material_sign() {
    require(MaterialTerm{}.evaluate(Position::from_sfen("4k4/9/9/9/9/9/9/9/4KG3 b - 1")) == 600, "material black");
    require(MaterialTerm{}.evaluate(Position::from_sfen("4k4/9/9/9/9/9/9/9/4KG3 w - 1")) == -600, "material white");
}

// {
//   責務: [test_king_safety_sign: 玉の隣に金がある方が高く、駒の価値を含まないことを確かめる],
//   引数: [なし], 戻り値: [], エラー: [不一致ならruntime_error]
// }
void test_king_safety_sign() {
    require(KingSafetyTerm{}.evaluate(Position::from_sfen("4k4/9/9/9/9/9/9/9/4KG3 b - 1")) == 30, "king_safety near");
    require(KingSafetyTerm{}.evaluate(Position::from_sfen("4k4/9/9/9/9/9/9/9/G3K4 b - 1")) == 0, "king_safety far");
}

// {
//   責務: [test_mobility_sign: 飛車を持つ側の手番で合法手数の差が正になることを確かめる],
//   引数: [なし], 戻り値: [], エラー: [不一致ならruntime_error]
// }
void test_mobility_sign() {
    const int black = MobilityTerm{}.evaluate(Position::from_sfen("4k4/9/9/9/9/9/9/9/R3K4 b - 1"));
    const int white = MobilityTerm{}.evaluate(Position::from_sfen("4k4/9/9/9/9/9/9/9/R3K4 w - 1"));
    require(black > 0, "mobility black positive");
    require(white == -black, "mobility antisymmetric");
    // 手番側が王手されている局面でも例外を出さない。
    (void)MobilityTerm{}.evaluate(Position::from_sfen("4k4/9/9/9/9/9/9/4r4/4K4 b - 1"));
}

// {
//   責務: [test_piece_square: 中央の駒が隅の駒より高いことと、盤の反転で符号が対称になることを確かめる],
//   引数: [なし], 戻り値: [], エラー: [不一致ならruntime_error]
// }
void test_piece_square() {
    const int center = PieceSquareTerm{}.evaluate(Position::from_sfen("4k4/9/9/9/4G4/9/9/9/4K4 b - 1"));
    const int corner = PieceSquareTerm{}.evaluate(Position::from_sfen("4k4/9/9/9/9/9/9/9/G3K4 b - 1"));
    require(center > corner, "piece_square center > corner");
    const int mirrored = PieceSquareTerm{}.evaluate(Position::from_sfen("4k4/9/9/9/4g4/9/9/9/4K4 w - 1"));
    require(mirrored == center, "piece_square white is mirrored");
}

// {
//   責務: [test_pawn_advance: 進んだ歩の方が高く、後手の歩は符号が逆になることを確かめる],
//   引数: [なし], 戻り値: [], エラー: [不一致ならruntime_error]
// }
void test_pawn_advance() {
    require(PawnAdvanceTerm{}.evaluate(Position::from_sfen("4k4/9/9/4P4/9/9/9/9/4K4 b - 1")) == 15, "pawn rank4 black");
    require(PawnAdvanceTerm{}.evaluate(Position::from_sfen("4k4/9/9/4P4/9/9/9/9/4K4 w - 1")) == -15,
            "pawn rank4 white");
    require(PawnAdvanceTerm{}.evaluate(Position::from_sfen("4k4/9/9/9/9/9/4P4/9/4K4 b - 1")) == 0, "pawn initial");
    require(PawnAdvanceTerm{}.evaluate(Position::from_sfen("4k4/9/4p4/9/9/9/9/9/4K4 w - 1")) == 0,
            "white pawn initial");
}

// {
//   責務: [test_hanging_piece: 守られていない攻撃駒は数え、守られた駒は数えないことを確かめる],
//   引数: [なし], 戻り値: [], エラー: [不一致ならruntime_error]
// }
void test_hanging_piece() {
    // 先手の飛（5九）が5筋を縦に利かせる。後手の金（5四）に後手の守りは無い。
    const Position undefended = Position::from_sfen("k8/9/9/4g4/9/9/9/9/4RK3 b - 1");
    require(HangingPieceTerm{}.evaluate(undefended) == 600, "undefended gold is counted");
    // 飛が最初に当たる金（5五）を、後ろの金（5四）が守っているので数えない。
    const Position defended = Position::from_sfen("k8/9/9/4g4/4g4/9/9/9/4RK3 b - 1");
    require(HangingPieceTerm{}.evaluate(defended) == 0, "defended gold is not counted");
    // 後手番から見ると符号が逆になる。
    const Position white_view = Position::from_sfen("k8/9/9/4g4/9/9/9/9/4RK3 w - 1");
    require(HangingPieceTerm{}.evaluate(white_view) == -600, "sign flips for the other side");
}

// {
//   責務: [test_default_spec_matches_legacy: 既定のspecが KingSafetyEvaluator と同じ値を返すことを確かめる],
//   引数: [なし], 戻り値: [], エラー: [不一致ならruntime_error]
// }
void test_default_spec_matches_legacy() {
    const auto evaluator = make_evaluator_from_spec(kDefaultEvalSpec);
    const char* sfens[] = {"4k4/9/9/9/9/9/9/9/4KG3 b - 1", "4k4/9/9/9/9/9/9/9/G3K4 w - 1",
                           "lnsgkgsnl/1r5b1/ppppppppp/9/9/2P6/PP1PPPPPP/1B5R1/LNSGKGSNL w - 1"};
    for (const char* sfen : sfens) {
        const Position position = Position::from_sfen(sfen);
        require(evaluator->evaluate(position) == KingSafetyEvaluator{}.evaluate(position),
                std::string("legacy ") + sfen);
    }
    require(evaluator->evaluate(Position::startpos()) == KingSafetyEvaluator{}.evaluate(Position::startpos()),
            "legacy");
}

// {
//   責務: [test_weights: 重みが項目の値に掛かり、複数項目が足されることを確かめる],
//   引数: [なし], 戻り値: [], エラー: [不一致ならruntime_error]
// }
void test_weights() {
    const Position position = Position::from_sfen("4k4/9/9/9/9/9/9/9/4KG3 b - 1");
    require(make_evaluator_from_spec("material=3")->evaluate(position) == 1800, "weight 3");
    require(make_evaluator_from_spec("material=1,king_safety=2")->evaluate(position) == 660, "sum");
    require(make_evaluator_from_spec("material=-1")->evaluate(position) == -600, "negative weight");
    require(make_evaluator_from_spec("material=0")->evaluate(position) == 0, "zero weight");
    require(make_evaluator_from_spec("pawn_advance=1,piece_square=1,mobility=1,hanging_piece=1") != nullptr,
            "all names");
}

// {
//   責務: [test_spec_errors: 不正な spec が拒否されることを確かめる],
//   引数: [なし], 戻り値: [], エラー: [不一致ならruntime_error]
// }
void test_spec_errors() {
    require(rejects("unknown=1"), "unknown name");
    require(rejects("material=abc"), "non integer");
    require(rejects("material=1.5"), "decimal");
    require(rejects("material="), "empty weight");
    require(rejects("material"), "no equal");
    require(rejects(""), "empty spec");
    require(rejects("material=1,"), "trailing comma");
    require(rejects("material=1,,mobility=1"), "empty item");
    require(rejects("material=1,material=2"), "duplicate");
    require(rejects("material=99999999999"), "overflow");
    require(rejects("material=1 "), "trailing space");
}

} // namespace

// {
//   責務: [main: 評価項目のテストをすべて実行する],
//   戻り値: [exit_code: 成功は0、失敗は1]
// }
int main() {
    try {
        test_startpos_symmetric();
        test_material_sign();
        test_king_safety_sign();
        test_mobility_sign();
        test_piece_square();
        test_pawn_advance();
        test_hanging_piece();
        test_default_spec_matches_legacy();
        test_weights();
        test_spec_errors();
    } catch (const std::exception& error) {
        std::cerr << "evaluation_terms_test failed: " << error.what() << '\n';
        return 1;
    }
    return 0;
}
