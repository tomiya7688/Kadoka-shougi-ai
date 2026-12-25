#pragma once

// 翡翠山の秘水（Mamba/SSM 型 AI）の指し手を選ぶ MambaEngine を提供する。
// 依存: kadoka_shogi_mamba（MambaModel）、kadoka_shogi_core（Engine・合法手・終局判定）

#include "kadoka/engine.hpp"
#include "kadoka/mamba/mamba_model.hpp"

#include <span>
#include <string>

namespace kadoka::mamba {

/*
{
  "責務": { "MambaEngine": "履歴を SSM で圧縮し、合法手の中で Policy ロジットが最大の手を選ぶ Engine を実装する" },
  "フィールド": {
    "model_": "翡翠山の秘水のモデル（固定シードの重み。学習はしない）"
  },
  "処理": [
    "履歴つき探索では、履歴を再生して最後の出力を求める",
    "履歴なし探索では、現局面だけを履歴として扱う",
    "合法手ごとに Policy ロジットを求め、最大の手を選ぶ",
    "評価値は現局面の WDL から求める"
  ],
  "補足": [
    "探索は1回の順伝播で済み、探索ノードを持たない（時間とノードの制限はノード数の記録に使う）",
    "v0 の重みは仮の値であり、学習を含まない（#550）"
  ]
}
*/
class MambaEngine final : public shogi::Engine {
  public:
    /*
    {
      "責務": { "MambaEngine": "モデルの設定を受け取り、Engine を作る" },
      "処理": ["設定から MambaModel を作る"],
      "引数": { "config": "モデルの設定（次元と乱数シードと換算係数）" },
      "戻り値": {},
      "副作用": {},
      "エラー": { "invalid_argument": "モデルの設定が不正な時" }
    }
    */
    explicit MambaEngine(MambaConfig config = {});

    /*
    {
      "責務": { "name": "Engine の名前を返す" },
      "引数": {},
      "戻り値": { "name": "英字の機械名 mamba_ssm_v0" },
      "副作用": {},
      "エラー": {}
    }
    */
    [[nodiscard]] std::string name() const override;

    /*
    {
      "責務": { "search": "現局面だけを履歴として、合法手から指し手を選ぶ（履歴なしの基準）" },
      "処理": [
        "現局面だけを履歴として SSM へ入れ、出力を求める",
        "合法手が無ければ投了を返す",
        "合法手ごとに Policy ロジットを求め、最大の手を選ぶ",
        "WDL から評価値を求めて返す"
      ],
      "引数": {
        "position": "探索する局面",
        "limits": "制限（ノード数の記録に使い、この探索は制限に依らず 1 回で終わる）"
      },
      "戻り値": { "result": "選んだ指し手、評価値、ノード数（評価した合法手の数）、深さ 1、情報文字列" },
      "副作用": {},
      "エラー": { "invalid_argument": "局面に対応する入力が作れない時" }
    }
    */
    [[nodiscard]] shogi::SearchResult search(const shogi::Position& position,
                                             const shogi::SearchLimits& limits) override;

    /*
    {
      "責務": { "history_aware": "履歴つき探索を実装するため true を返す" },
      "引数": {},
      "戻り値": { "aware": "常に true" },
      "副作用": {},
      "エラー": {}
    }
    */
    [[nodiscard]] bool history_aware() const override {
        return true;
    }

    /*
    {
      "責務": { "search": "履歴を SSM で再生し、現局面の合法手から指し手を選ぶ（履歴つき探索）" },
      "処理": [
        "履歴の末尾と探索対象の局面が一致するかを基底と同じ規則で検査する",
        "履歴を再生して最後の出力を求める",
        "合法手の中で Policy ロジットが最大の手を選ぶ",
        "選んだ手と評価値を返す"
      ],
      "引数": { "request": "探索対象の局面、制限、履歴" },
      "戻り値": { "result": "選んだ指し手、評価値、ノード数、深さ 1、情報文字列" },
      "副作用": {},
      "エラー": {
        "invalid_argument": "履歴が空、履歴の末尾が局面と一致しない、または連続する局面を結ぶ合法手が無い時"
      },
      "補足": ["履歴の再生は因果的に1手ずつ行い、状態は探索の間に共有しない"]
    }
    */
    [[nodiscard]] shogi::SearchResult search(const shogi::SearchRequest& request) override;

  private:
    /*
    {
      "責務": { "choose": "出力と局面から、合法手の中で Policy ロジットが最大の手を選んだ結果を作る" },
      "処理": [
        "合法手が無ければ投了を返す",
        "合法手ごとに Policy ロジットを求め、最大の手を選ぶ（同点は生成順で先の手）",
        "現局面の WDL から評価値を求める"
      ],
      "引数": {
        "position": "指し手を選ぶ局面",
        "output": "現局面の SSM の出力",
        "info": "結果の情報文字列に入れる履歴の種類"
      },
      "戻り値": { "result": "選んだ手、評価値、ノード数、深さ、情報文字列" },
      "副作用": {},
      "エラー": { "invalid_argument": "出力の大きさが不正な時、または Policy ロジットが有限でない（NaN・無限大）時" }
    }
    */
    [[nodiscard]] shogi::SearchResult choose(const shogi::Position& position, std::span<const float> output,
                                             const std::string& info) const;

    MambaModel model_;
};

} // namespace kadoka::mamba
