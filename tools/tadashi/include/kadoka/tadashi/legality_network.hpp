#pragma once

#include "kadoka/position.hpp"
#include "kadoka/types.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace kadoka::shogi::tadashi {

// 盤の升数と、持ち駒として打てる駒種の数（歩から飛車の7種）。
inline constexpr std::size_t kSquareCount = 81;
inline constexpr std::size_t kDropTypeCount = 7;
// 行動の始点は盤上の81升と打ちの7種。
inline constexpr std::size_t kFromCodeCount = kSquareCount + kDropTypeCount;
// 行動語彙の大きさ。始点 × 終点 × 成り有無。
inline constexpr std::size_t kActionCount = kFromCodeCount * kSquareCount * 2;
// 盤面の特徴量の数。升ごとの駒種28チャネル、持ち駒14種×5段階、手番2。
inline constexpr std::size_t kBoardFeatureCount = kSquareCount * 28 + 14 * 5 + 2;
// 行動の特徴量の数。始点、終点、成り有無の one-hot。
inline constexpr std::size_t kActionFeatureCount = kFromCodeCount + kSquareCount + 2;
// 盤面と行動の積の特徴量（Issue #318）。駒コードは色×14種の28と「駒なし」の29値。
inline constexpr std::size_t kPieceCodeCount = 29;
inline constexpr std::size_t kInteractionSlotCount = 6;
inline constexpr std::size_t kDisplacementSpan = 17;
// 動く駒×終点、動く駒×成り、動く駒×終点の駒、始点×終点の占有、動く駒×移動量、動く駒×成り×終点の段の合計。
inline constexpr std::size_t kInteractionFeatureCount =
    kPieceCodeCount * kSquareCount + kPieceCodeCount * 2 + kPieceCodeCount * kPieceCodeCount +
    kFromCodeCount * 3 + kPieceCodeCount * kDisplacementSpan * kDisplacementSpan + kPieceCodeCount * 2 * 9;
inline constexpr std::size_t kFeatureCount = kBoardFeatureCount + kActionFeatureCount + kInteractionFeatureCount;
// 盤面の駒配置の写し。先頭81が升ごとの駒コード（28 は空）、末尾が手番（0 黒、1 白）。
inline constexpr std::size_t kBoardMapSize = kSquareCount + 1;

using ActionId = std::uint32_t;

/*
{
  "責務": { "encode_action": "Move を行動語彙の番号へ写す。Core の型を教師として使わず、手の形だけを番号にする" },
  "処理": [
    "盤上の手は始点の升番号、打ちは81から始まる打ち駒番号を始点符号にする",
    "終点の升番号と成りの有無を合わせて 0 から kActionCount-1 の番号にする"
  ],
  "引数": { "move": "符号化する手。drop_piece は歩から飛車の範囲であること" },
  "戻り値": { "id": "行動語彙の番号" },
  "エラー": { "std::invalid_argument": "打ち駒種が歩から飛車の範囲外、または升が不正" }
}
*/
[[nodiscard]] ActionId encode_action(const Move& move);

/*
{
  "責務": { "decode_action": "行動語彙の番号を Move へ戻す。encode_action の逆写像" },
  "引数": { "id": "行動語彙の番号。kActionCount 未満であること" },
  "戻り値": { "move": "対応する Move。成りの有無は番号の最下位ビットに従う" },
  "エラー": { "std::out_of_range": "番号が語彙の範囲外" }
}
*/
[[nodiscard]] Move decode_action(ActionId id);

/*
{
  "責務": { "board_features": "局面を盤面・持ち駒・手番の観測特徴量の有効な番号の列へ写す（Level 1 の object 表現）" },
  "処理": [
    "升ごとに駒の色と駒種を one-hot の番号にする。空の升は特徴量を持たない",
    "持ち駒は色と駒種ごとに、枚数を 0 から 4 で頭打ちにした段階の番号にする",
    "手番を黒か白かの番号にする"
  ],
  "引数": { "position": "観測する局面" },
  "戻り値": { "features": "有効な特徴量番号の列（すべて kBoardFeatureCount 未満）" },
  "補足": [
    "駒の動き、禁則、合法手生成の規則を特徴量にしない（Issue #318 の制約）",
    "Core の合法手を一切読まない"
  ]
}
*/
[[nodiscard]] std::vector<std::uint32_t> board_features(const Position& position);

/*
{
  "責務": { "action_features": "行動語彙の番号を、ネットワークへ入る行動の one-hot 特徴量の番号へ写す" },
  "引数": { "id": "行動語彙の番号" },
  "戻り値": { "features": "始点、終点、成りの3つの特徴量番号（kBoardFeatureCount 以上 kFeatureCount 未満）" }
}
*/
[[nodiscard]] std::array<std::uint32_t, 3> action_features(ActionId id);

using BoardMap = std::array<std::uint8_t, kBoardMapSize>;

/*
{
  "責務": { "decode_board_map": "board_features の番号列から、升ごとの駒コードと手番の写しを復元する" },
  "引数": { "board_features": "board_features の結果" },
  "戻り値": { "map": "81升の駒コード（空は 28）と手番" }
}
*/
[[nodiscard]] BoardMap decode_board_map(const std::vector<std::uint32_t>& board_features);

/*
{
  "責務": { "interaction_features": "盤面の写しと行動の積の特徴量番号を求める（Issue #318）" },
  "処理": [
    "動く駒（盤上は始点の駒、打ちは手番側の打ち駒）と、終点・成り・終点の駒・移動量・終点の段の積を作る",
    "行動の one-hot だけでは表せない、盤面に依存した行動の性質を表す"
  ],
  "引数": { "map": "decode_board_map の結果", "id": "行動語彙の番号" },
  "戻り値": { "features": "kBoardFeatureCount+kActionFeatureCount 以上 kFeatureCount 未満の6個の番号" },
  "補足": "駒の動きや禁則の規則は特徴量にしない。駒と幾何量の積だけを与える"
}
*/
[[nodiscard]] std::array<std::uint32_t, kInteractionSlotCount> interaction_features(const BoardMap& map, ActionId id);

// 学習可能なパラメータの一式。行列は行優先で feature 行 × hidden 列。
struct NetworkParameters {
    std::size_t hidden{0};
    std::vector<float> feature_weights{}; // kFeatureCount × hidden
    std::vector<float> hidden_bias{};     // hidden
    std::vector<float> legal_weights{};   // hidden（合法性ヘッド）
    float legal_bias{0.0f};
    std::vector<float> proposal_weights{}; // hidden（提案ヘッド）
    float proposal_bias{0.0f};
};

/*
{
  "責務": { "NetworkConfig": "ネットワークの大きさと初期化の設定を保持する" },
  "フィールド": {
    "hidden": "隠れ層の幅。既定 64（暫定値 #318。実験ごとに設定する）",
    "seed": "初期化の乱数の種",
    "init_scale": "初期重みの一様分布の半幅"
  }
}
*/
struct NetworkConfig {
    std::size_t hidden{64};
    std::uint64_t seed{1};
    float init_scale{0.1f};
};

/*
{
  "責務": { "LegalityNetwork": "盤面と行動から、合法性ヘッドの logit と提案ヘッドの logit を同時に出す2頭の小型ネットワーク" },
  "処理": [
    "盤面特徴量の重み和と行動特徴量の重み和を足し、ReLU を掛けた隠れ表現を作る",
    "合法性ヘッドは合法の logit を、提案ヘッドは行動の選好の logit を出す"
  ],
  "フィールド": { "params_": "学習可能なパラメータ一式" },
  "補足": [
    "学習は feedback_training の合法・違法の二値だけで行う",
    "隠れ層は ReLU（pre-activation を与えると、その符号で ReLU の掛かり方が決まる）"
  ]
}
*/
class LegalityNetwork {
  public:
    /*
    {
      "責務": { "LegalityNetwork": "設定に従い乱数で初期化したネットワークを作る" },
      "引数": { "config": "隠れ層の幅と初期化の設定" },
      "エラー": { "std::invalid_argument": "隠れ層の幅が 0" }
    }
    */
    explicit LegalityNetwork(NetworkConfig config = {});

    /*
    {
      "責務": { "parameters": "学習器が直接更新するパラメータ一式を返す（読み取り用）" },
      "戻り値": { "params": "パラメータの参照" }
    }
    */
    [[nodiscard]] const NetworkParameters& parameters() const noexcept;
    [[nodiscard]] NetworkParameters& mutable_parameters() noexcept;

    /*
    {
      "責務": { "base_hidden": "盤面特徴量だけの隠れ前活性（b1 + 盤面行の和）を作る。同じ局面の行動では再利用する" },
      "引数": { "board_features": "board_features の結果" },
      "戻り値": { "base": "長さ hidden の前活性。末尾に盤面の写し（kBoardMapSize 個）を駒コードの float で持つ" }
    }
    */
    [[nodiscard]] std::vector<float> base_hidden(const std::vector<std::uint32_t>& board_features) const;

    /*
    {
      "責務": { "action_preactivation": "盤面の前活性に行動の行を足し、行動ごとの隠れ前活性を作る" },
      "引数": {
        "base": "base_hidden の結果",
        "action": "行動語彙の番号",
        "pre": "長さ hidden の出力先"
      },
      "副作用": { "pre": "上書きされる" }
    }
    */
    void action_preactivation(const std::vector<float>& base, ActionId action, float* pre) const;

    /*
    {
      "責務": { "legal_logit": "隠れ前活性から合法性ヘッドの logit を求める" },
      "引数": { "pre": "長さ hidden の前活性" },
      "戻り値": { "logit": "合法の logit。大きいほど合法と予測する" }
    }
    */
    [[nodiscard]] float legal_logit(const float* pre) const noexcept;

    /*
    {
      "責務": { "proposal_logit": "隠れ前活性から提案ヘッドの選好 logit を求める" },
      "引数": { "pre": "長さ hidden の前活性" },
      "戻り値": { "logit": "行動の選好 logit" }
    }
    */
    [[nodiscard]] float proposal_logit(const float* pre) const noexcept;

    /*
    {
      "責務": { "serialize": "パラメータを text 形式へ書き出す（浮動小数は16進表記で完全に復元する）" },
      "戻り値": { "text": "チェックポイントの本文" }
    }
    */
    [[nodiscard]] std::string serialize() const;

    /*
    {
      "責務": { "deserialize": "serialize の出力を読み戻す" },
      "引数": { "text": "チェックポイントの本文" },
      "戻り値": { "network": "復元したネットワーク" },
      "エラー": { "std::invalid_argument": "ヘッダ、次元、または数値が不正" }
    }
    */
    [[nodiscard]] static LegalityNetwork deserialize(const std::string& text);

  private:
    NetworkParameters params_{};
};

} // namespace kadoka::shogi::tadashi
