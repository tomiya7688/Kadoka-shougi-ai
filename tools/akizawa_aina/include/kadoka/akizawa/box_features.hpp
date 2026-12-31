#pragma once

// {
//   責務: [箱入り娘の玉の安全圏・逃走自由度・攻撃資源を、Coreの局面と合法手だけから抽出して評価項にする],
//   依存: [kadoka_shogi_core（局面・合法手・攻撃判定）] [kadoka_shogi_alpha_beta（駒得の評価関数）]
// }

#include "kadoka/attack.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/position.hpp"
#include "kadoka/types.hpp"

#include <cstdint>
#include <vector>

namespace kadoka::akizawa {

// {
//   責務: [BoxState: 玉と守備駒の配置から決まる箱の状態を表す],
//   補足: [1局面だけから決める状態。履歴が要る状態（脱出・再構築・子孫）は #340 の未実装項目で扱う]
// }
enum class BoxState : std::uint8_t {
    OpenRoom,  // 玉が自陣の奥2段にあり、箱の外（まだ開放的）
    Packing,   // 玉は箱の位置にあるが、守備駒（金・銀）が2枚未満
    Boxed,     // 玉が箱の位置にあり、守備駒が2枚以上、逃げ道も十分
    Sealed,    // 玉が箱にあり、安全だが逃げ道が1つ以下
    Pressured, // 玉が箱にあり、玉の周囲2升以上に相手の利きがある
    NoExit,    // 玉が箱にあり、Coreの合法手で玉が1手も動けない
    Outside,   // 玉が箱の位置の外へ出ている
};

// {
//   責務: [box_state_name: BoxStateを表示用の英語の名前にする],
//   引数: [state: 変換する状態],
//   戻り値: [状態名。既知の値以外は "unknown"],
//   副作用: [なし],
//   エラー: [なし]
// }
[[nodiscard]] const char* box_state_name(BoxState state) noexcept;

// {
//   責務: [BoxFeatures: 手番側の玉の箱・逃走・攻撃資源の特徴量を保持する],
//   フィールド: [king_found: 手番側の玉が盤上にあるか] [king_in_zone: 玉が箱の位置にあるか]
//   [defenders: 玉の8近傍にある自軍の金・銀の数] [king_legal_moves: Coreの合法手のうち玉が動く手の数（immediate escape count）]
//   [escape_volume: 玉から2手以内に届き、相手の利きがない升の数（k-step escape volume の近似）]
//   [pressure: 玉の8近傍のうち相手の利きがある升の数] [enemy_near: 玉から2升以内の相手駒の数]
//   [immobile_defenders: 合法手が1つも無い自軍の金・銀の数（守備駒の固定）] [active_attackers: 自陣の奥2段より前にある自軍の飛・角・銀の数]
//   [state: 箱の状態],
//   副作用: [なし],
//   補足: [値の意味は手番側の視点。盤上に玉が無い局面は king_found が false になり、他の値は既定値のまま]
// }
struct BoxFeatures {
    bool king_found{false};
    bool king_in_zone{false};
    int defenders{0};
    int king_legal_moves{0};
    int escape_volume{0};
    int pressure{0};
    int enemy_near{0};
    int immobile_defenders{0};
    int active_attackers{0};
    BoxState state{BoxState::OpenRoom};
};

// {
//   責務: [extract_box_features: 手番側の箱・逃走・攻撃資源の特徴量を局面から抽出する],
//   処理: [1: 手番側の玉を探す] [2: 箱の位置・守備駒・利きを数える] [3: 合法手から玉と守備駒の動ける手を数える] [4: 状態を決める],
//   引数: [position: 局面（変更しない）] [legal_moves: 手番側の合法手（Coreが生成したもの）],
//   戻り値: [BoxFeatures: 手番側の視点の特徴量],
//   副作用: [なし],
//   エラー: [なし（玉が無い局面は king_found を false にして返す）]
// }
[[nodiscard]] BoxFeatures extract_box_features(const shogi::Position& position,
                                               const std::vector<shogi::Move>& legal_moves);

// {
//   責務: [box_utility: 箱の特徴量を、安全・逃走・攻撃資源の重みつき和（手番側の視点）にする],
//   処理: [1: 局所安全性（守備駒・箱の位置）を足す] [2: 横からの圧力・逃げ道不足・守備駒の固定を引く] [3: 逃走の広さと攻撃資源を足す],
//   引数: [features: 手番側の特徴量],
//   戻り値: [箱の評価値（センチポーン相当。駒得の評価に足して使う。上限を設けて箱が駒得を上回らないようにする）],
//   副作用: [なし],
//   エラー: [なし]
// }
[[nodiscard]] int box_utility(const BoxFeatures& features) noexcept;

// {
//   責務: [akizawa_evaluate: 手番側の視点で駒得と箱の評価を合わせた静的評価を返す],
//   処理: [1: 駒得の評価関数を求める] [2: 箱の評価に攻撃資源と守備駒の固定コストを合わせ、上限つきで足す],
//   引数: [position: 評価する局面] [legal_moves: 手番側の合法手],
//   戻り値: [手番側の視点の評価値],
//   副作用: [なし],
//   エラー: [なし]
// }
[[nodiscard]] int akizawa_evaluate(const shogi::Position& position, const std::vector<shogi::Move>& legal_moves);

} // namespace kadoka::akizawa
