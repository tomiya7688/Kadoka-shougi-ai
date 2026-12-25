#pragma once

/*
{
  "責務": [
    "シーソーの着手選択（1手・2手先の対称性探索、相手の対称性破壊手、Pure/Referenceの登録表）を提供する"
  ],
  "依存": [
    "kadoka_shogi_core（合法手・局面遷移）",
    "seesaw_symmetry（対称度の測定）"
  ]
}
*/

#include "kadoka/position.hpp"
#include "kadoka/specialty/seesaw_symmetry.hpp"
#include "kadoka/types.hpp"

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace kadoka::specialty::seesaw {

/*
{
  "責務": {
    "SeesawPreset": "対称性の追求の仕方（比較preset）を表す"
  },
  "処理": [
    "PureSymmetry: 対称度の最大化のみ",
    "SymmetryWithSurvival: 手後の相手の応手で自分の材料が大きく減る手を除外する",
    "SymmetryNearEqual: 最良対称度に近い手のうち自分の材料が多い手を選ぶ"
  ],
  "副作用": [
    "なし"
  ],
  "エラー": [
    "なし"
  ]
}
*/
enum class SeesawPreset : std::uint8_t {
    PureSymmetry,
    SymmetryWithSurvival,
    SymmetryNearEqual,
};

/*
{
  "責務": {
    "LookaheadMode": "2手先の応手の集約方法を表す"
  },
  "処理": [
    "Expected: 応手の平均",
    "WorstCase: 応手の最小（相手が最も対称を崩す応手）"
  ],
  "副作用": [
    "なし"
  ],
  "エラー": [
    "なし"
  ]
}
*/
enum class LookaheadMode : std::uint8_t {
    Expected,
    WorstCase,
};

/*
{
  "責務": {
    "SeesawPolicyConfig": "シーソーの着手選択の設定を表す（既定値は設定化の初期値）"
  },
  "フィールド": {
    "weights": "成分の重み",
    "preset": "比較preset",
    "depth": "探索深さ（1 または 2）",
    "mode": "2手先の応手の集約",
    "discount": "2手先の割引率 [0,1]",
    "near_equal_epsilon": "SymmetryNearEqual で最良とみなす差（0以上）",
    "survival_loss_limit": "SymmetryWithSurvival で許す材料の減少量（歩1枚=1、0以上）"
  },
  "副作用": [
    "なし"
  ],
  "エラー": [
    "不正な値は validate_seesaw_config が invalid_argument"
  ]
}
*/
struct SeesawPolicyConfig {
    SymmetryWeights weights{};
    SeesawPreset preset{SeesawPreset::PureSymmetry};
    int depth{1};
    LookaheadMode mode{LookaheadMode::Expected};
    double discount{0.9};
    double near_equal_epsilon{0.02};
    double survival_loss_limit{1.0};
};

/*
{
  "責務": {
    "SeesawChoice": "1手の選択結果と記録（RepairGain・残存非対称度など）を表す"
  },
  "フィールド": {
    "move": "選んだ手（合法手がなければ nullopt）",
    "value": "選択に使った評価値 [0,1]",
    "repair_gain": "手後と手前の合成値の差",
    "residual_asymmetry": "手後の 1 - 合成値",
    "stop_reason": "手が無い理由（手があれば空）",
    "survival_fallback": "生存条件を満たす手が無く全候補から選んだか"
  },
  "副作用": [
    "なし"
  ],
  "エラー": [
    "なし"
  ]
}
*/
struct SeesawChoice {
    std::optional<shogi::Move> move{};
    double value{0.0};
    double repair_gain{0.0};
    double residual_asymmetry{1.0};
    std::string stop_reason{};
    bool survival_fallback{false};
};

/*
{
  "責務": {
    "validate_seesaw_config": "設定の値が範囲内かを検査する"
  },
  "処理": [
    "1: 重みを validate_symmetry_weights で検査する",
    "2: depth が 1 か 2 か確かめる",
    "3: discount・near_equal_epsilon・survival_loss_limit が有限かつ範囲内か確かめる"
  ],
  "引数": {
    "config": "検査する設定"
  },
  "戻り値": [
    "なし"
  ],
  "副作用": [
    "なし"
  ],
  "エラー": [
    "範囲外なら invalid_argument"
  ]
}
*/
void validate_seesaw_config(const SeesawPolicyConfig& config);

/*
{
  "責務": {
    "material_value": "局面の手番側の材料（盤上と持駒の駒価値の合計）を返す"
  },
  "処理": [
    "1: 盤上の自分の駒の価値を足す",
    "2: 持駒の価値を枚数分足す"
  ],
  "引数": {
    "position": "局面",
    "color": "数える側"
  },
  "戻り値": [
    "材料の合計（歩=1）"
  ],
  "副作用": [
    "なし"
  ],
  "エラー": [
    "なし"
  ]
}
*/
[[nodiscard]] double material_value(const shogi::Position& position, shogi::Color color);

/*
{
  "責務": {
    "select_seesaw_move": "合法手から、手後の対称性が最も高くなる手を選ぶ（1手または2手先の探索）"
  },
  "処理": [
    "1: 合法手を列挙する",
    "2: 各手の手後の合成値（depth=2 なら相手の応手との加重平均）を求める",
    "3: preset に応じて生存条件や近似同点の扱いをする",
    "4: 最大の手を選ぶ（同点は生成順で先のもの）",
    "5: 選んだ手の RepairGain と残存非対称度を記録する"
  ],
  "引数": {
    "position": "手番側の局面",
    "config": "選択設定"
  },
  "戻り値": [
    "選択結果。合法手が無ければ move は nullopt で stop_reason を持つ"
  ],
  "副作用": [
    "なし"
  ],
  "エラー": [
    "設定が不正なら invalid_argument"
  ]
}
*/
[[nodiscard]] SeesawChoice select_seesaw_move(const shogi::Position& position, const SeesawPolicyConfig& config);

/*
{
  "責務": {
    "select_anti_symmetry_move": "相手（手番側）として、手後の対称性を最も崩す合法手を選ぶ（anti-symmetry exploiter）"
  },
  "処理": [
    "1: 合法手を列挙する",
    "2: 各手の手後の合成値を求める",
    "3: 最小の手を選ぶ（同点は生成順で先のもの）"
  ],
  "引数": {
    "position": "手番側の局面",
    "weights": "成分の重み"
  },
  "戻り値": [
    "崩す手。合法手が無ければ nullopt"
  ],
  "副作用": [
    "なし"
  ],
  "エラー": [
    "重みが不正なら invalid_argument"
  ]
}
*/
[[nodiscard]] std::optional<shogi::Move> select_anti_symmetry_move(const shogi::Position& position,
                                                                   const SymmetryWeights& weights);

/*
{
  "責務": {
    "select_anti_symmetry_lookahead_move": "相手（手番側）として、シーソーの最善の回復手後の対称性が最も低くなる合法手を選ぶ（2手読みの anti-symmetry exploiter）"
  },
  "処理": [
    "1: 合法手を列挙する",
    "2: 各手の手後について、シーソー側の応手（合法手）ごとの手後の合成値の最大を求める。応手が無ければ手後の合成値を使う",
    "3: その値が最小の手を選ぶ（同点は生成順で先のもの）"
  ],
  "引数": {
    "position": "手番側の局面",
    "weights": "成分の重み"
  },
  "戻り値": [
    "崩す手。合法手が無ければ nullopt"
  ],
  "副作用": [
    "なし"
  ],
  "エラー": [
    "重みが不正なら invalid_argument"
  ],
  "補足": [
    "select_anti_symmetry_move（1手読み）との差は、シーソーが回復できる上限を相手が見込む点です。計算量は合法手数の二乗に比例します"
  ]
}
*/
[[nodiscard]] std::optional<shogi::Move> select_anti_symmetry_lookahead_move(const shogi::Position& position,
                                                                             const SymmetryWeights& weights);

/*
{
  "責務": {
    "SeesawReference": "Pure/Reference として登録する公式シーソーの1個体を表す"
  },
  "フィールド": {
    "id": "登録名（英小文字・数字・_、版を _vN で末尾に含む）",
    "config": "選択設定",
    "description": "用途の説明"
  },
  "副作用": [
    "なし"
  ],
  "エラー": [
    "なし"
  ]
}
*/
struct SeesawReference {
    std::string_view id;
    SeesawPolicyConfig config;
    std::string_view description;
};

/*
{
  "責務": {
    "seesaw_references": "Pure/Reference の登録表（候補 pure_*_v1 の6件）を返す"
  },
  "処理": [
    "1: 静的な登録表を返す"
  ],
  "引数": [
    "なし"
  ],
  "戻り値": [
    "登録の一覧（id の重複なし）"
  ],
  "副作用": [
    "なし"
  ],
  "エラー": [
    "なし"
  ]
}
*/
[[nodiscard]] const std::vector<SeesawReference>& seesaw_references();

/*
{
  "責務": {
    "find_seesaw_reference": "登録名から Pure/Reference の個体を探す"
  },
  "処理": [
    "1: 登録表を id で線形探索する"
  ],
  "引数": {
    "id": "登録名"
  },
  "戻り値": [
    "見つかれば個体、なければ nullopt"
  ],
  "副作用": [
    "なし"
  ],
  "エラー": [
    "なし"
  ]
}
*/
[[nodiscard]] std::optional<SeesawReference> find_seesaw_reference(std::string_view id);

} // namespace kadoka::specialty::seesaw
