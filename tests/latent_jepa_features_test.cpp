/* {
  "責務": {"latent_jepa_features_test": "Core の局面・合法手から作る観測・行動の特徴ベクトルの次元、位置、持ち駒、打ち駒、不正な手の拒否を検証する"},
  "依存": ["kadoka_shogi_latent_jepa_features"]
} */

#include "kadoka/latent_jepa/jepa_features.hpp"
#include "kadoka/position.hpp"
#include "kadoka/types.hpp"

#include <cstddef>
#include <cstdio>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using kadoka::latent_jepa::action_features;
using kadoka::latent_jepa::kActionFeatureDim;
using kadoka::latent_jepa::kBoardFeatureDim;
using kadoka::latent_jepa::kObservationFeatureDim;
using kadoka::latent_jepa::observation_features;
using kadoka::shogi::Move;
using kadoka::shogi::PieceType;
using kadoka::shogi::Position;
using kadoka::shogi::Square;

int failures = 0;

/* 条件が偽なら失敗を数えて表示する */
void expect(bool condition, const std::string& message) {
    if (!condition) {
        ++failures;
        std::printf("FAIL: %s\n", message.c_str());
    }
}

/* ベクトルの値の合計を返す */
double total(const std::vector<double>& values) {
    double sum = 0.0;
    for (double value : values) {
        sum += value;
    }
    return sum;
}

/* 平手の局面の観測では、40 駒が盤面に 1 件ずつ立ち、持ち駒は 0 であることを検査する */
void check_startpos_observation() {
    const std::vector<double> features = observation_features(Position::startpos());
    expect(features.size() == kObservationFeatureDim, "観測の次元が一致しない");
    expect(kObservationFeatureDim == kBoardFeatureDim + 14, "観測の次元の定義が一致しない");
    expect(total(features) == 40.0, "平手の盤上の駒数が 40 ではない");
    // 先手の歩は 7 七（file 7, rank 7）。マス番号 60、先手・歩は 0
    expect(features[60 * 28 + 0] == 1.0, "7七の先手の歩の位置が立っていない");
    // 後手の玉は 5 一（file 5, rank 1）。マス番号 4、後手・玉（8）は 14 + 7
    expect(features[4 * 28 + 14 + 7] == 1.0, "5一の後手の玉の位置が立っていない");
}

/* 持ち駒の枚数が先手・後手の順に、歩から飛まで並ぶことを検査する */
void check_hand_observation() {
    const Position position = Position::from_sfen("4k4/9/9/9/9/9/9/9/4K4 b 2P 1");
    const std::vector<double> features = observation_features(position);
    expect(features[kBoardFeatureDim] == 2.0, "先手の歩の持ち駒が 2 枚ではない");
    expect(total(features) == 2.0 + 2.0, "玉 2 枚と持ち駒 2 枚の合計が一致しない");
}

/* 通常の手の行動は、移動元と移動先の 2 件だけが 1 になることを検査する */
void check_plain_move_action() {
    const Position position = Position::startpos();
    // 7七から 7六へ歩を進める（先手の合法手）
    const Move move{Square{7, 7}, Square{7, 6}, PieceType::None, false};
    const std::vector<double> features = action_features(position, move);
    expect(features.size() == kActionFeatureDim, "行動の次元が一致しない");
    expect(features[60] == 1.0, "移動元の位置が立っていない");
    expect(features[81 + 51] == 1.0, "移動先の位置が立っていない");
    expect(total(features) == 2.0, "通常の手で 1 の件数が 2 ではない");
}

/* 打ち駒の行動は、移動先と打つ駒の種類が立ち、移動元は 0 のままであることを検査する */
void check_drop_action() {
    const Position position = Position::from_sfen("4k4/9/9/9/9/9/9/9/4K4 b P 1");
    // 5五に歩を打つ（先手・歩の持ち駒が 1 枚）
    const Move move{std::nullopt, Square{5, 5}, PieceType::Pawn, false};
    const std::vector<double> features = action_features(position, move);
    expect(features[81 + 40] == 1.0, "打ち駒の移動先が立っていない");
    expect(features[162] == 1.0, "打つ駒（歩）の種類が立っていない");
    expect(total(features) == 2.0, "打ち駒で 1 の件数が 2 ではない");
}

/* 成りの有無が最後の 1 件に入ることを検査する（飛車の 2 八から 2 二への成りを、成らない手と比べる） */
void check_promote_flag() {
    // 先手の飛車を 2 八から 2 二へ（敵陣に入る手）。成りの手は合法
    const Position position = Position::from_sfen("4k4/9/9/9/9/9/9/7R1/4K4 b - 1");
    const Move promoted{Square{2, 8}, Square{2, 2}, PieceType::None, true};
    const std::vector<double> features = action_features(position, promoted);
    expect(features[169] == 1.0, "成りの件数が立っていない");
    const Move plain{Square{2, 8}, Square{2, 2}, PieceType::None, false};
    expect(action_features(position, plain)[169] == 0.0, "成らない手で成りの件数が立っている");
}

/* 合法手でない手や、移動元に駒の無い手は invalid_argument で拒否することを検査する */
void check_illegal_move_rejected() {
    const Position position = Position::startpos();
    // 5五には駒が無いので、移動元として不正
    const Move illegal{Square{5, 5}, Square{5, 4}, PieceType::None, false};
    try {
        (void)action_features(position, illegal);
        expect(false, "合法手でない手が拒否されなかった");
    } catch (const std::invalid_argument&) {
    }
}

} // namespace

int main() {
    check_startpos_observation();
    check_hand_observation();
    check_plain_move_action();
    check_drop_action();
    check_promote_flag();
    check_illegal_move_rejected();

    if (failures != 0) {
        std::printf("latent_jepa_features_test: %d 件失敗\n", failures);
        return 1;
    }
    std::printf("latent_jepa_features_test: すべて成功\n");
    return 0;
}
