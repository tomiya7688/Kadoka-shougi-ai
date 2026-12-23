#pragma once

// {
//   責務: [Trainer I/F（Experience から次の checkpoint を作る学習の境界）と学習データの型を提供する],
//   依存: [標準ライブラリ]
// }

#include <cstdint>
#include <filesystem>
#include <map>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <utility>

namespace kadoka::ai_technique {

/*
{
  "責務": { "ExperienceSource": "経験の由来を表す。外部棋譜は学習材料であり正解にしない（D-46、D-48）" },
  "値": {
    "SelfPlay": "自己生成の対局",
    "League": "リーグ対局",
    "External": "外部棋譜"
  }
}
*/
enum class ExperienceSource : std::uint8_t {
    SelfPlay,
    League,
    External,
};

/*
{
  "責務": { "Split": "経験を学習用と検証用のどちらに使うかを表す。対局単位で決める" },
  "値": {
    "Train": "学習に使う",
    "Heldout": "検証だけに使う。学習には使わない"
  }
}
*/
enum class Split : std::uint8_t {
    Train,
    Heldout,
};

/*
{
  "責務": { "Experience": "1手ぶんの経験（対局、手数、局面、手、結果）を記録する" },
  "フィールド": {
    "game_id": "対局の識別子。train と heldout は対局単位で分ける",
    "ply": "手数",
    "state_key": "局面キー（Game Adapter の state_key）",
    "side": "手番（席）",
    "move": "指された手",
    "outcome": "その対局の結果。対局が終わってから埋める。未終局は empty",
    "source": "経験の由来",
    "source_rating": "対局の由来の rating。任意（#212 の重み付けで使う）",
    "split": "学習用か検証用か"
  },
  "補足": ["Side、Move、Outcome の具体型は Game Adapter が決める"]
}
*/
template <typename Side, typename Move, typename Outcome> struct Experience {
    std::string game_id{};
    unsigned ply{0};
    std::string state_key{};
    Side side{};
    Move move{};
    std::optional<Outcome> outcome{};
    ExperienceSource source{ExperienceSource::SelfPlay};
    std::optional<double> source_rating{};
    Split split{Split::Train};
};

/*
{
  "責務": { "TrainingBatch": "学習または検証に渡す経験の列を借用する" },
  "フィールド": { "items": "経験の列。寿命は呼び出し側が保証する" }
}
*/
template <typename Item> struct TrainingBatch {
    std::span<const Item> items{};
};

/*
{
  "責務": { "TrainingConfig": "学習の設定（乱数の種と、由来ごとの混ぜる比率）を表す" },
  "フィールド": {
    "seed": "乱数の種。同じ入力と種で同じ checkpoint を作る（#208 仮: 整数の種。型は uint64）",
    "source_ratio": "由来ごとの混ぜる比率。空なら Trainer が既定を決める（#208 仮: 空の既定。比率の規則は #211 で定める）"
  }
}
*/
struct TrainingConfig {
    std::uint64_t seed{0};
    std::map<ExperienceSource, double> source_ratio{};
};

/*
{
  "責務": { "TrainReport": "学習の結果（使った件数と作られた checkpoint の識別子）を表す" },
  "フィールド": {
    "samples": "学習に使った経験の件数",
    "checkpoint_id": "作られた checkpoint の識別子"
  }
}
*/
struct TrainReport {
    std::uint64_t samples{0};
    std::string checkpoint_id{};
};

/*
{
  "責務": { "Metrics": "検証の指標を名前つきの数値の対応として表す" },
  "補足": ["指標の名前と意味は Trainer ごとに定める"]
}
*/
using Metrics = std::map<std::string, double>;

/*
{
  "責務": { "require_game_disjoint": "学習用と検証用の経験が同じ対局を含まないことを確かめる" },
  "処理": [
    "train の各経験の game_id を集める",
    "heldout の各経験の game_id が集めたものに含まれれば例外にする"
  ],
  "引数": {
    "train": "学習用の経験の列",
    "heldout": "検証用の経験の列"
  },
  "エラー": {
    "std::invalid_argument": "同じ game_id が学習用と検証用の両方にある"
  },
  "補足": ["対局単位の分割の規則を、学習の実装より前に検査できるようにする"]
}
*/
template <typename Item>
void require_game_disjoint(const TrainingBatch<Item>& train, const TrainingBatch<Item>& heldout) {
    std::map<std::string, bool> train_games{};
    for (const Item& item : train.items) {
        train_games[item.game_id] = true;
    }
    for (const Item& item : heldout.items) {
        if (train_games.contains(item.game_id)) {
            throw std::invalid_argument("train and heldout must not share a game");
        }
    }
}

/*
{
  "責務": { "Trainer": "Experience から次の checkpoint を作る学習器の基底を表す" },
  "処理": [
    "train は学習用の経験から次の checkpoint を作る。対局中の Strategy には影響しない",
    "evaluate は検証用の経験で指標を出す。学習には使わない",
    "save_checkpoint と load_checkpoint は checkpoint を保存・復元する。版の検査は派生クラスが行う"
  ],
  "補足": [
    "既存の kadoka::training::Trainer（tools/reference_trainer）との統合または置き換えは #211 で決める",
    "学習の具体的な手法は派生クラスが実装する（#211）"
  ]
}
*/
template <typename Item> class Trainer {
  public:
    virtual ~Trainer() = default;

    /*
    {
      "責務": { "train": "学習用の経験から次の checkpoint を作る" },
      "引数": {
        "batch": "学習用の経験の列",
        "config": "学習の設定"
      },
      "戻り値": { "report": "使った件数と作られた checkpoint の識別子" }
    }
    */
    [[nodiscard]] virtual TrainReport train(const TrainingBatch<Item>& batch, const TrainingConfig& config) = 0;

    /*
    {
      "責務": { "evaluate": "検証用の経験で指標を出す。学習には使わない" },
      "引数": { "heldout": "検証用の経験の列" },
      "戻り値": { "metrics": "指標の名前と値の対応" }
    }
    */
    [[nodiscard]] virtual Metrics evaluate(const TrainingBatch<Item>& heldout) const = 0;

    /*
    {
      "責務": { "save_checkpoint": "現在の checkpoint を path へ保存する" },
      "引数": { "path": "保存先のパス" },
      "副作用": { "ファイル": "path へ書き込む" }
    }
    */
    virtual void save_checkpoint(const std::filesystem::path& path) const = 0;

    /*
    {
      "責務": { "load_checkpoint": "path から checkpoint を復元する" },
      "引数": { "path": "読み込み元のパス" },
      "副作用": { "内部状態": "復元した checkpoint で置き換える" },
      "エラー": { "派生クラス": "版（schema）や features の版が違えば例外にする" }
    }
    */
    virtual void load_checkpoint(const std::filesystem::path& path) = 0;
};

} // namespace kadoka::ai_technique
