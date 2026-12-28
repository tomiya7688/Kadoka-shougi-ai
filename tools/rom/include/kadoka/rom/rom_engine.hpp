#pragma once

// メタルスライムのロムの指し手を選ぶ RomEngine を提供する（基準 Engine の評価を下限に、接触回避の ROM スコアで選ぶ）。
// 依存: kadoka_shogi_core（Engine・合法手・終局判定）、kadoka_shogi_rom（ROM 特徴量・選択規則）

#include "kadoka/engine.hpp"
#include "kadoka/rom/rom_features.hpp"

#include <memory>
#include <string>

namespace kadoka::rom {

/*
{
  "責務": { "RomConfig": "RomEngine の設定（Progress Floor の許容差・ROM スコアの重み・詰みの評価値）を表す" },
  "フィールド": {
    "epsilon_cp": "基準評価の下限の許容差（センチポーン。0 以上）",
    "weights": "ROM スコア式の重み",
    "mate_cp": "詰みの評価値（センチポーン。正）"
  },
  "補足": ["値の検査は RomEngine の構築時に行う"]
}
*/
struct RomConfig {
    int epsilon_cp{100};
    RomWeights weights{};
    int mate_cp{30000};
};

/*
{
  "責務": {
    "pure_escape_config": "Progress Floor を実質無効にした PURE_ESCAPE の設定を返す"
  },
  "処理": [
    "epsilon_cp を詰みの評価値の2倍にして、全候補を下限内にする"
  ],
  "引数": {},
  "戻り値": {
    "config": "PURE_ESCAPE の設定"
  },
  "副作用": {},
  "エラー": {},
  "補足": [
    "基準評価が詰みの評価値の範囲に収まる前提。詰まされる手も候補に残るため公式設定には使わない"
  ]
}
*/
[[nodiscard]] inline RomConfig pure_escape_config() noexcept {
    RomConfig config;
    config.epsilon_cp = 2 * config.mate_cp;
    return config;
}

/*
{
  "責務": { "RomEngine": "基準 Engine を使って各合法手の基準評価を求め、Progress Floor の内で ROM スコアが最大の手を選ぶ" },
  "フィールド": {
    "base_": "基準 Engine（所有する）",
    "config_": "設定"
  },
  "処理": [
    "局面から同一手番の共有文脈（合法手・指す前の接触）を1回作る",
    "合法手ごとに指した後の局面を作り、終局なら詰みの評価値、そうでなければ基準 Engine の評価の符号を反転して基準評価にする",
    "共有文脈を使って ROM 特徴量と ROM スコアを計算する",
    "select_rom_index で選ぶ"
  ],
  "副作用": { "基準 Engine": "search を合法手の数だけ呼ぶ（探索器の内部状態は基準 Engine に従う）" },
  "補足": ["v0 の基準評価は子局面の1手先の探索による近似。探索の時間・ノード制限は子局面ごとに適用する"]
}
*/
class RomEngine final : public shogi::Engine {
  public:
    /*
    {
      "責務": { "RomEngine": "基準 Engine と設定を受け取って ROM 指し手選択器を作る" },
      "処理": ["設定を検査する", "基準 Engine と設定を保持する"],
      "引数": {
        "base": "基準 Engine（null は拒否する）",
        "config": "設定（epsilon_cp・mate_cp・重みを検査する）"
      },
      "戻り値": {},
      "副作用": { "base": "基準 Engine の所有権を受け取る" },
      "エラー": { "invalid_argument": "base が null、epsilon_cp が負、mate_cp が正でない、または重みが不正" }
    }
    */
    RomEngine(std::unique_ptr<shogi::Engine> base, RomConfig config);

    /*
    {
      "責務": { "name": "選択器の名前を返す" },
      "引数": {},
      "戻り値": { "name": "rom_escape_v0 と基準 Engine の名前を並べた英字の文字列" },
      "副作用": {},
      "エラー": {}
    }
    */
    [[nodiscard]] std::string name() const override;

    /*
    {
      "責務": { "search": "合法手の中から ROM の選択規則で指し手を選ぶ" },
      "処理": [
        "合法手が無ければ基準 Engine へ委譲する",
        "局面から共有文脈を1回作る",
        "各合法手の基準評価と ROM 特徴量を求める",
        "select_rom_index で選ぶ",
        "選んだ手・基準評価・ノード数・深さ・脅威への応じ方を返す"
      ],
      "引数": {
        "position": "探索する局面",
        "limits": "基準 Engine へ渡す制限"
      },
      "戻り値": { "result": "選んだ指し手と基準評価・ノード数・深さ・info（選んだ手の脅威への応じ方）" },
      "副作用": { "基準 Engine": "search を呼ぶ" },
      "エラー": {
        "基準 Engine の例外": "そのまま送出する",
        "invalid_argument": "ROM の入力が不正"
      }
    }
    */
    [[nodiscard]] shogi::SearchResult search(const shogi::Position& position,
                                             const shogi::SearchLimits& limits) override;

  private:
    std::unique_ptr<shogi::Engine> base_;
    RomConfig config_;
};

} // namespace kadoka::rom
