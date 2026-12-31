#pragma once

#include "kadoka/ai_package/position_key.hpp"

#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace kadoka::shogi::ai_package {

/*
{
  "責務": { "ExperienceSource": "経験の出所を表し、自己生成データと外部データの重みを分けられるようにする" },
  "補足": [ "self_play: 自分達のAIが生成した自己対局", "external: 外部棋譜など自己生成以外" ]
}
*/
enum class ExperienceSource : std::uint8_t {
    self_play = 1,
    external = 2,
};

/*
{
  "責務": { "ActionStats": "同一局面で1つの合法手について集めた統計を保持する" },
  "フィールド": {
    "visit_count": "この手を選んだ回数 N(s,a)",
    "q_value": "この手の期待値 Q(s,a)。手番側の視点で -1 から 1"
  }
}
*/
struct ActionStats {
    std::uint64_t visit_count = 0;
    double q_value = 0.0;
};

/*
{
  "責務": { "PositionStats": "同一局面へ至った全経験を1つに集約して保持する" },
  "フィールド": {
    "visit_count": "この局面へ到達した回数 N(s)",
    "self_play_visits": "自己対局由来の到達回数",
    "external_visits": "外部データ由来の到達回数",
    "value": "局面の期待値 V(s)。手番側の視点で -1 から 1",
    "actions": "局面で合法だった手ごとの統計（手の文字列順）"
  },
  "補足": [ "未試行の合法手も visit_count 0 で登録する" ]
}
*/
struct PositionStats {
    std::uint64_t visit_count = 0;
    std::uint64_t self_play_visits = 0;
    std::uint64_t external_visits = 0;
    double value = 0.0;
    std::map<std::string, ActionStats, std::less<>> actions{};
};

/*
{
  "責務": { "ExperienceStore": "局面キーごとの経験を保持し、可逆なチェックポイント形式で保存・復元する" },
  "フィールド": {
    "positions_": "局面キー文字列から局面統計への写像",
    "learning_version_": "学習更新を進めた回数。チェックポイント版として記録する"
  },
  "処理": [
    "到達と選択された手を局面キー単位で集約する",
    "学習更新の版番号を進める",
    "全体をversion付きのバイト列へ変換する"
  ],
  "補足": [ "棋譜の途中経路は保持しない（局面単位の学習）" ]
}
*/
class ExperienceStore {
  public:
    /*
    {
      "責務": { "record_visit": "1回の到達と選択された手を局面統計へ記録する" },
      "処理": [
        "選択された手が合法手一覧に含まれることを確認する",
        "局面と全合法手の統計を未登録なら0で作る",
        "局面の到達数、出所別の到達数、選択された手の回数を1増やす"
      ],
      "引数": {
        "key": "到達した局面のキー",
        "legal_actions": "その局面の合法手一覧（重複不可）",
        "selected_action": "選ばれた手（legal_actionsに含まれること）",
        "source": "経験の出所"
      },
      "戻り値": {},
      "副作用": { "positions_": "局面と手の統計を追加または更新する" },
      "エラー": {
        "std::invalid_argument": "合法手が空・重複、または選択手が合法手に無い"
      }
    }
    */
    void record_visit(const PositionKey& key, const std::vector<std::string>& legal_actions,
                      std::string_view selected_action, ExperienceSource source);

    /*
    {
      "責務": { "find": "局面の統計を読み取り専用で探す" },
      "処理": [ "局面キー文字列で検索する" ],
      "引数": { "key": "探す局面のキー" },
      "戻り値": { "stats": "見つかった局面統計。未知局面ならnullptr" }
    }
    */
    [[nodiscard]] const PositionStats* find(const PositionKey& key) const noexcept;

    /*
    {
      "責務": { "find_mutable": "学習更新のために局面の統計を書き換え可能な形で探す" },
      "処理": [ "局面キー文字列で検索する" ],
      "引数": { "key": "探す局面のキー" },
      "戻り値": { "stats": "見つかった局面統計。未知局面ならnullptr" },
      "補足": [ "値を更新する学習器だけが使う" ]
    }
    */
    [[nodiscard]] PositionStats* find_mutable(const PositionKey& key) noexcept;

    /*
    {
      "責務": { "advance_learning_version": "学習更新を1回終えたことを版番号へ反映する" },
      "処理": [ "学習版番号を1増やす" ],
      "引数": {},
      "戻り値": {},
      "副作用": { "learning_version_": "1増える" }
    }
    */
    void advance_learning_version() noexcept;

    /*
    {
      "責務": { "learning_version": "現在の学習版番号を返す" },
      "処理": [ "保持している版番号を返す" ],
      "引数": {},
      "戻り値": { "version": "学習更新の回数" }
    }
    */
    [[nodiscard]] std::uint64_t learning_version() const noexcept;

    /*
    {
      "責務": { "size": "保持している局面数を返す" },
      "処理": [ "局面統計の登録数を返す" ],
      "引数": {},
      "戻り値": { "count": "局面数" }
    }
    */
    [[nodiscard]] std::size_t size() const noexcept;

    /*
    {
      "責務": { "serialize": "全経験をversion付きの可逆バイト列へ変換する" },
      "処理": [
        "magicとformat versionを書く",
        "学習版番号と局面数を書く",
        "局面キー順に統計を長さ付き・8byte固定幅で書く"
      ],
      "引数": {},
      "戻り値": { "bytes": "チェックポイント用バイト列" },
      "補足": [ "同じ内容なら同じバイト列になる（seed固定時の再現性の前提）" ]
    }
    */
    [[nodiscard]] std::string serialize() const;

    /*
    {
      "責務": { "deserialize_experience_store": "保存形式を検証しながら内部状態を復元する（この関数だけが内部へ直接書き込む）" },
      "引数": { "bytes": "serializeの出力" },
      "戻り値": { "store": "復元された経験ストア" }
    }
    */
    friend ExperienceStore deserialize_experience_store(std::string_view bytes);

  private:
    std::map<std::string, PositionStats, std::less<>> positions_{};
    std::uint64_t learning_version_ = 0;
};

/*
{
  "責務": { "validate_visit_input": "到達1回分の合法手一覧と選択手を変更前に検証する" },
  "処理": [
    "合法手一覧が空でなく、空文字や重複を含まないか確認する",
    "選択された手が合法手一覧に含まれるか確認する"
  ],
  "引数": {
    "legal_actions": "その局面の合法手一覧",
    "selected_action": "選ばれた手"
  },
  "戻り値": {},
  "補足": [ "複数局面を記録する学習器が、途中失敗で統計を半端に更新しないために使う" ],
  "エラー": { "std::invalid_argument": "合法手の不正、または選択手が合法手に無い" }
}
*/
void validate_visit_input(const std::vector<std::string>& legal_actions, std::string_view selected_action);

/*
{
  "責務": { "deserialize_experience_store": "serializeで作ったバイト列からExperienceStoreを復元する" },
  "処理": [
    "magicとformat versionを確認する",
    "切り詰め・余分なバイト・不正な局面キー・不正な数値を検出する",
    "局面と手の統計を復元する"
  ],
  "引数": { "bytes": "serializeの出力" },
  "戻り値": { "store": "復元された経験ストア" },
  "エラー": { "std::invalid_argument": "未知のversion・切り詰め・余分なbyte・不正な内容" }
}
*/
ExperienceStore deserialize_experience_store(std::string_view bytes);

} // namespace kadoka::shogi::ai_package
