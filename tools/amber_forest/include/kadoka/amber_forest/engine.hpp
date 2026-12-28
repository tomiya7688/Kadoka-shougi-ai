#pragma once

#include "kadoka/amber_forest/inference.hpp"
#include "kadoka/engine.hpp"

#include <chrono>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace kadoka::amber_forest {

/*
{
  "責務": { "AmberForestConfig": "推論と探索の設定と、固有手法を外す ablation の切り替えを保持する（#559）" },
  "フィールド": {
    "model_version": "モデル版。空白を含まない非空の文字列",
    "data_recipe": "学習データ recipe の識別子。空白を含まない非空の文字列",
    "temperature": "WDL の校正温度",
    "quantized": "量子化推論を使う",
    "use_rank": "候補順位モデルで根の手を並べる（false は ablation）",
    "use_wdl": "葉を WDL で評価する（false は駒価値評価の ablation）",
    "depth": "深さ制限が無いときの探索の深さ。1 以上（暫定値、#559）",
    "node_limit": "ノード制限が無いときの上限（暫定値、#559）"
  }
}
*/
struct AmberForestConfig {
    std::string model_version{"untrained"};
    std::string data_recipe{"unspecified"};
    double temperature{1.0};
    bool quantized{true};
    bool use_rank{true};
    bool use_wdl{true};
    unsigned depth{2};                // 暫定値（#559）
    std::uint64_t node_limit{200000}; // 暫定値（#559）
};

/*
{
  "責務": { "serialize_bundle": "設定・特徴の版・モデルを 1 つの版付きテキストにする" },
  "引数": { "config": "設定", "model": "学習済みモデル" },
  "戻り値": { "text": "bundle のテキスト" },
  "エラー": { "std::invalid_argument": "model_version か data_recipe が空か空白を含む" }
}
*/
[[nodiscard]] std::string serialize_bundle(const AmberForestConfig& config, const AmberForestModel& model);

// {"責務": {"AmberForestBundle": "復元した設定とモデル"}, "フィールド": {"config": "設定", "model": "モデル"}}
struct AmberForestBundle {
    AmberForestConfig config;
    AmberForestModel model;
};

/*
{
  "責務": { "deserialize_bundle": "serialize_bundle の出力を復元する" },
  "引数": { "text": "bundle のテキスト" },
  "戻り値": { "bundle": "設定とモデル" },
  "エラー": { "std::invalid_argument": "形式・版・特徴の版・項目・長さが不正" }
}
*/
[[nodiscard]] AmberForestBundle deserialize_bundle(const std::string& text);

/*
{
  "責務": { "AmberForestEngine": "候補順位で根の手を並べ、WDL を葉の評価にして αβ 探索へ接続する Engine（#559）" },
  "処理": [
    "合法手が無ければ投了、制限や取消で何も評価できなければ最初の合法手を返す",
    "順位モデルで根の手を並べ、深さ 1 から反復深化する。子は既存の αβ 探索で調べる",
    "完了した深さの最善手を採る。同点は順位が高い手"
  ],
  "フィールド": { "config_": "設定", "model_": "モデル", "cancelled_": "取消の問い合わせ", "quantized_": "量子化した 4 本（勝ち・引き分け・負け・順位）" },
  "補足": ["履歴（千日手）は探索に使わない"]
}
*/
class AmberForestEngine final : public shogi::Engine {
  public:
    /*
    {
      "責務": { "AmberForestEngine": "モデルと設定から Engine を作る" },
      "引数": { "model": "特徴の版に合うモデル", "config": "設定", "cancelled": "true を返すと打ち切る。空なら取消なし" },
      "エラー": { "std::invalid_argument": "特徴の次元の不一致、温度が不正、depth か node_limit が 0" }
    }
    */
    AmberForestEngine(AmberForestModel model, AmberForestConfig config, std::function<bool()> cancelled = {});

    // {"責務": {"name": "モデル版を含む名前を返す"}, "戻り値": {"name": "amber_forest:版"}}
    [[nodiscard]] std::string name() const override;

    using shogi::Engine::search;

    /*
    {
      "責務": { "search": "時間・ノード・深さの制限内で合法手を選ぶ" },
      "引数": { "position": "局面", "limits": "制限。指定が無い項目は設定値（時間は無制限）" },
      "戻り値": { "result": "手、評価値、ノード数、完了した深さ。合法手が無ければ Resign" }
    }
    */
    [[nodiscard]] shogi::SearchResult search(const shogi::Position& position,
                                             const shogi::SearchLimits& limits) override;

    /*
    {
      "責務": { "evaluate": "手番側の勝率と負率の差を 1000 倍した整数を返す" },
      "引数": { "position": "局面" },
      "戻り値": { "score": "use_wdl が false なら駒価値の差" }
    }
    */
    [[nodiscard]] int evaluate(const shogi::Position& position) const;

    /*
    {
      "責務": { "wdl": "校正した WDL を返す" },
      "引数": { "position": "局面" },
      "戻り値": { "output": "手番側の視点の確率" }
    }
    */
    [[nodiscard]] WdlOutput wdl(const shogi::Position& position) const;

  private:
    /*
    {
      "責務": { "rank_score": "候補手の順位スコアを返す" },
      "引数": { "position": "局面", "move": "合法手" },
      "戻り値": { "score": "大きいほど良い" }
    }
    */
    [[nodiscard]] double rank_score(const shogi::Position& position, const shogi::Move& move) const;

    AmberForestConfig config_;
    AmberForestModel model_;
    std::function<bool()> cancelled_;
    std::vector<QuantizedForest> quantized_;
};

} // namespace kadoka::amber_forest
