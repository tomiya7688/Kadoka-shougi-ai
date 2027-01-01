#pragma once

// 履歴を SSM で圧縮し、Policy ロジットと WDL を推定する翡翠山の秘水のモデルを提供する。
// 依存: kadoka_shogi_mamba の ssm_cell・move_token、kadoka_shogi_core（Position・Move・合法手）

#include "kadoka/mamba/ssm_cell.hpp"
#include "kadoka/position.hpp"
#include "kadoka/types.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace kadoka::mamba {

/*
{
  "責務": { "MambaConfig": "翡翠山の秘水のモデルの大きさと、重みの乱数シードと評価値の換算を表す" },
  "フィールド": {
    "channels": "SSM のチャンネル数 D",
    "state_dim": "SSM の状態次元 N",
    "seed": "重みを作る乱数のシード（仮の値 #550）",
    "cp_scale": "WDL の差（勝ち − 負け、-1〜1）を評価値へ換算する係数（センチポーン。仮の値 #550）"
  },
  "補足": ["値の検査は MambaModel の構築時に行う"]
}
*/
struct MambaConfig {
    std::size_t channels{8};
    std::size_t state_dim{8};
    std::uint64_t seed{550};
    double cp_scale{600.0};
};

/*
{
  "責務": { "ReplayResult": "履歴を再生した結果（最後の状態と、最後の手の出力）を表す" },
  "フィールド": {
    "state": "履歴の最後までに更新された固定サイズの再帰状態",
    "output": "最後の入力に対する SSM の出力（大きさは channels）"
  },
  "補足": ["state は値として持つ。分岐はこれを複製して行う"]
}
*/
struct ReplayResult {
    SsmState state;
    std::vector<float> output;
};

/*
{
  "責務": { "WdlOutput": "勝率・引き分け率・負け率（手番側から見た確率）を表す" },
  "フィールド": {
    "win": "手番側の勝ちの確率",
    "draw": "引き分けの確率",
    "loss": "手番側の負けの確率"
  },
  "補足": ["3 つの和は 1 になる"]
}
*/
struct WdlOutput {
    float win{0.0f};
    float draw{0.0f};
    float loss{0.0f};
};

/*
{
  "責務": { "MambaModel": "履歴の再生、候補手の Policy ロジット、WDL の推定を担う" },
  "フィールド": {
    "config_": "モデルの大きさと換算係数",
    "ssm_": "選択的 SSM（入力次元は kStepTokenDim）",
    "w_policy_": "Policy の双線形の重み（channels × kMoveTokenDim）",
    "w_wdl_": "WDL ヘッドの重み（3 × channels）",
    "b_wdl_": "WDL ヘッドのバイアス（3）"
  },
  "処理": [
    "構築時に重みを固定シードから作る（学習はしない）",
    "履歴は初期局面から順に、着手を復元しながら SSM へ入力する",
    "候補手は着手の特徴を双線形形式で出力と結ぶ",
    "WDL は出力を線形変換して softmax で確率にする"
  ],
  "補足": ["v0 の重みは仮の値であり、学習を含まない（#550）"]
}
*/
class MambaModel {
  public:
    /*
    {
      "責務": { "MambaModel": "設定を受け取り、固定シードの重みを持つモデルを作る" },
      "処理": [
        "SSM の入力次元を kStepTokenDim に合わせて SelectiveSsm を作る",
        "Policy と WDL の重みを固定シードの乱数から作る"
      ],
      "引数": { "config": "モデルの大きさと換算係数（次元が 0 の値は拒否する）" },
      "戻り値": {},
      "副作用": {},
      "エラー": { "invalid_argument": "次元が 0、または cp_scale が正でない時" }
    }
    */
    explicit MambaModel(MambaConfig config);

    /*
    {
      "責務": { "config": "モデルの設定を返す" },
      "引数": {},
      "戻り値": { "config": "モデルの設定" },
      "副作用": {},
      "エラー": {}
    }
    */
    [[nodiscard]] const MambaConfig& config() const noexcept {
        return config_;
    }

    /*
    {
      "責務": { "replay": "初期局面から履歴の最後までを SSM で再生し、最後の状態と出力を返す" },
      "処理": [
        "履歴が空なら拒否する",
        "先頭の局面は、着手の特徴を 0 にした入力で SSM へ入れる",
        "以降は連続する局面の対から着手を復元し、着手の特徴と局面の要約を入力する",
        "復元できない対があれば拒否する"
      ],
      "引数": { "positions": "初期局面から現在局面までの局面列（末尾が対象局面）" },
      "戻り値": { "result": "最後の状態と出力" },
      "副作用": {},
      "エラー": { "invalid_argument": "履歴が空、または連続する局面を結ぶ合法手が無い時" },
      "補足": ["途中の入力を変えても、それより前の出力は変わらない（因果性）"]
    }
    */
    [[nodiscard]] ReplayResult replay(std::span<const shogi::Position> positions) const;

    /*
    {
      "責務": { "policy_logit": "現局面の出力と候補手から、その手の Policy ロジットを求める" },
      "処理": ["候補手の着手の特徴を作り、出力との双線形形式を計算する"],
      "引数": {
        "output": "現局面の SSM の出力（大きさは channels）",
        "position": "候補手を指す前の局面",
        "move": "候補手（合法手であること）"
      },
      "戻り値": { "logit": "Policy ロジット" },
      "副作用": {},
      "エラー": { "invalid_argument": "出力の大きさが channels と一致しない時、または着手が不正な時" }
    }
    */
    [[nodiscard]] float policy_logit(std::span<const float> output, const shogi::Position& position,
                                     const shogi::Move& move) const;

    /*
    {
      "責務": { "wdl": "出力から WDL の確率を求める" },
      "処理": ["3 つの線形値を作り、最大値を引いてから指数を取って正規化する"],
      "引数": { "output": "SSM の出力（大きさは channels）" },
      "戻り値": { "wdl": "勝ち・引き分け・負けの確率" },
      "副作用": {},
      "エラー": { "invalid_argument": "出力の大きさが channels と一致しない時" }
    }
    */
    [[nodiscard]] WdlOutput wdl(std::span<const float> output) const;

    /*
    {
      "責務": { "score_cp": "WDL を評価値（センチポーン）に換算する" },
      "処理": ["WDL の全要素が有限か検査する", "勝ちの確率から負けの確率を引き、cp_scale を掛けて丸める"],
      "引数": { "wdl": "WDL の確率" },
      "戻り値": { "score": "手番側から見た評価値（センチポーン）" },
      "副作用": {},
      "エラー": { "invalid_argument": "WDL の要素が NaN または無限大の時" }
    }
    */
    [[nodiscard]] std::int32_t score_cp(const WdlOutput& wdl) const;

  private:
    MambaConfig config_;
    SelectiveSsm ssm_;
    std::vector<float> w_policy_;
    std::vector<float> w_wdl_;
    std::array<float, 3> b_wdl_{};
};

} // namespace kadoka::mamba
