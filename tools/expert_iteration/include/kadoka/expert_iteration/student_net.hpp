#pragma once

#include "kadoka/position.hpp"

#include <cstddef>
#include <string>
#include <vector>

namespace kadoka::expert_iteration {

/*
{
  "責務": "将棋の局面を、手番側から見た固定長の特徴量と方策の番号にする（Student の入力と出力の規約）",
  "フィールド": {
    "kFeatureDim": "特徴量の次元（盤上の自駒81・相手駒81・自持ち駒7・相手持ち駒7 = 176）",
    "kPolicyDim": "方策の次元（移動先の升 81。手番側から見た番号）"
  },
  "補足": "Issue #313。手番側が後手なら盤を180度回して、常に手番側の向きに揃える"
}
*/
inline constexpr std::size_t kFeatureDim = 176;
inline constexpr std::size_t kPolicyDim = 81;

/*
{
  "責務": "局面を、手番側から見た特徴量（176 次元の 0/1）にする",
  "処理": [
    "1: 手番側が後手なら盤の升を 180 度回す",
    "2: 盤上の自駒と相手駒を升ごとに 0/1 で立てる",
    "3: 持ち駒の枚数（歩から飛まで7種）を自分と相手で並べる"
  ],
  "引数": {"position": "局面（変更しない）"},
  "戻り値": "176 次元の特徴量"
}
*/
std::vector<float> position_features(const kadoka::shogi::Position& position);

/*
{
  "責務": "移動先の升を、手番側から見た方策の番号にする",
  "処理": ["1: 後手番なら升を 180 度回す", "2: 0 から 80 の番号にする"],
  "引数": {"position": "局面", "to": "移動先の升"},
  "戻り値": "0 から 80 の方策番号（範囲外は -1）"
}
*/
int policy_index_of(const kadoka::shogi::Position& position, const kadoka::shogi::Square& to);

/*
{
  "責務": "Student のモデル（残差 MLP、LayerNorm と GELU を含む）の重みを保持し、順伝播で方策と価値を出す",
  "処理": [
    "1: 入力層を通す",
    "2: 各残差ブロックで LayerNorm、Linear、GELU、Linear を通し、h に足す",
    "3: 方策は Linear、価値は Linear と tanh で出す"
  ],
  "フィールド": {
    "in_dim": "入力次元", "width": "隠れ層の幅", "policy_dim": "方策次元", "depth": "残差ブロックの数",
    "inp_w": "入力層の重み", "inp_b": "入力層のバイアス",
    "blocks": "ブロックごとの LayerNorm・Linear の重みとバイアス",
    "pol_w": "方策の重み", "pol_b": "方策のバイアス", "val_w": "価値の重み", "val_b": "価値のバイアス"
  }
}
*/
class PolicyValueNet {
  public:
    // {
    //   "責務": "テキストの重みファイルを読み込む",
    //   "引数": {"path": "重みファイル", "error": "失敗理由の出力先"},
    //   "戻り値": "成功なら真"
    // }
    bool load(const std::string& path, std::string* error);

    // {
    //   "責務": "特徴量から方策の logits と価値（-1から1）を求める",
    //   "処理": ["1: 入力層を通す", "2: 残差ブロックを順に通す", "3: 方策と価値のヘッドを通す"],
    //   "引数": {"features": "特徴量（in_dim 個）", "logits": "出力先（policy_dim 個）", "value": "出力先"},
    //   "戻り値": "なし"
    // }
    void forward(const std::vector<float>& features, std::vector<float>& logits, float& value) const;

    // {
    //   "責務": "読み込み済みかを返す",
    //   "戻り値": "重みを読めていれば真"
    // }
    bool loaded() const { return loaded_; }

    // {
    //   "責務": "入力次元を返す",
    //   "戻り値": "入力次元"
    // }
    std::size_t in_dim() const { return in_dim_; }

    // {
    //   "責務": "方策次元を返す",
    //   "戻り値": "方策次元"
    // }
    std::size_t policy_dim() const { return policy_dim_; }

  private:
    struct Block {
        std::vector<float> ln_w, ln_b, w1, b1, w2, b2;
    };
    bool loaded_ = false;
    std::size_t in_dim_ = 0, width_ = 0, policy_dim_ = 0;
    std::vector<float> inp_w_, inp_b_, pol_w_, pol_b_, val_w_;
    float val_b_ = 0.0f;
    std::vector<Block> blocks_;
};

}  // namespace kadoka::expert_iteration
