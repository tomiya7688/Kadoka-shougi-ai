#pragma once

#include "kadoka/best/participant_registry.hpp"

#include <cstddef>
#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace kadoka::league {

/*
{
  "責務": {
    "BehaviorAxis": "行動特徴の1軸を、名前と分割数で定義する"
  },
  "フィールド": {
    "name": "軸の名前。同じ構成内で一意",
    "bins": "0以上1以下の値を分ける区間数。1以上1024以下"
  },
  "補足": [
    "軸の値は呼び出し側で 0 以上 1 以下に正規化する",
    "名前は aggressive_defensive など、descriptor の意味を表す識別子を使う"
  ]
}
*/
struct BehaviorAxis {
    std::string name;
    std::uint32_t bins = 1;
};

/*
{
  "責務": {
    "MapElitesConfig": "Quality-Diversity archive の軸構成を保持し、セル数の上限を検査する"
  },
  "フィールド": {
    "axes": "行動特徴の軸の並び。descriptor の値も同じ順序で渡す"
  },
  "エラー": {
    "invalid_argument": "軸が空、名前が空または重複、分割数が範囲外、総セル数が上限を超える"
  },
  "補足": [
    "総セル数の上限は 1048576 とする",
    "セル数は各軸の分割数の積で、途中で桁あふれしない範囲で検査する"
  ]
}
*/
struct MapElitesConfig {
    std::vector<BehaviorAxis> axes;
};

/*
{
  "責務": {
    "EliteCandidate": "1個体の評価結果（強さと行動特徴）を archive への入力として保持する"
  },
  "フィールド": {
    "participant": "評価した個体のID。空は不可",
    "rating": "評価時点の rating。有限値であること",
    "descriptor": "行動特徴の値。軸と同じ順序・同じ個数で、各値は 0 以上 1 以下"
  },
  "補足": [
    "rating は RatingStore の結果から得る。結果が更新されたら同じ個体で再投入する"
  ]
}
*/
struct EliteCandidate {
    best::ParticipantId participant;
    double rating = 0.0;
    std::vector<double> descriptor;
};

/*
{
  "責務": {
    "CellIndex": "各軸の区間番号を軸の順に並べたセル番号を表す"
  },
  "補足": [
    "std::map のキーとして使うため、順序は辞書順で決まり、結果の並びは決定的になる"
  ]
}
*/
using CellIndex = std::vector<std::uint32_t>;

/*
{
  "責務": {
    "EliteEntry": "セルに保持される elite（そのセルで最も強い個体）を表す"
  },
  "フィールド": {
    "participant": "elite の個体ID",
    "rating": "elite の評価時 rating",
    "descriptor": "elite の行動特徴の値",
    "cell": "elite が属するセル番号"
  }
}
*/
struct EliteEntry {
    best::ParticipantId participant;
    double rating = 0.0;
    std::vector<double> descriptor;
    CellIndex cell;
};

/*
{
  "責務": {
    "InsertOutcome": "archive への投入結果を表す"
  },
  "補足": [
    "added: 空のセルへ入った",
    "replaced: 既存の elite より強い個体、または同じ個体の新しい評価で置き換えた",
    "rejected: 既存の elite を超えられず、archive に入らなかった"
  ]
}
*/
enum class InsertOutcome { added, replaced, rejected };

/*
{
  "責務": {
    "MapElitesArchive": "行動特徴のセルごとに強い個体を1つ保持し、強さと多様性を両立させる archive を提供する"
  },
  "フィールド": {
    "config_": "軸の構成",
    "total_cells_": "全軸の分割数の積",
    "elites_": "セル番号から elite への対応。順序は決定的",
    "cell_of_participant_": "個体IDから、その個体が elite のセル番号への対応"
  },
  "処理": [
    "入力の検査を行い、セル番号を descriptor の区間から求める",
    "同じ個体が既に archive にあれば、そのセルから外す（最新の評価を正とする）",
    "空のセル、または rating が厳密に高い場合だけ elite を置き換える",
    "同じ rating では既存の elite を残す"
  ],
  "補足": [
    "rating を比較するのは同じセル内だけ。別のセルの個体同士は競合しない",
    "同じ個体が同じセルで再投入された場合は、rating が下がっても最新の評価で置き換える",
    "同じ個体が別のセルへ移った場合は、旧セルの elite を外してから新セルで競合させる。移動先で負けた個体は archive に残らない"
  ]
}
*/
class MapElitesArchive {
  public:
    /*
    {
      "責務": { "MapElitesArchive": "MapElitesArchive の軸構成を検査して空の archive を作る" },
      "引数": { "config": "軸の構成" },
      "処理": [
        "軸が空でないことを確認する",
        "各軸の名前が空でなく、重複しないことを確認する",
        "各軸の分割数が 1 以上 1024 以下であることを確認する",
        "総セル数が上限以内であることを確認する"
      ],
      "エラー": { "invalid_argument": "上記のいずれかに違反する" }
    }
    */
    explicit MapElitesArchive(MapElitesConfig config);

    /*
    {
      "責務": { "cell_of": "行動特徴の値から、所属するセル番号を求める" },
      "引数": { "descriptor": "軸と同じ順序・同じ個数の行動特徴の値" },
      "戻り値": { "cell": "各軸の区間番号を並べたセル番号" },
      "処理": [
        "個数が軸の数と一致することを確認する",
        "各値が有限で 0 以上 1 以下であることを確認する",
        "値 1 は最後の区間へ入れ、それ以外は floor(value * bins) で区間番号を求める"
      ],
      "エラー": { "invalid_argument": "個数が違う、値が NaN・無限大・範囲外" }
    }
    */
    [[nodiscard]] CellIndex cell_of(const std::vector<double>& descriptor) const;

    /*
    {
      "責務": { "insert": "個体の評価結果を archive へ投入し、セルの elite を更新する" },
      "引数": { "candidate": "投入する評価結果" },
      "戻り値": { "outcome": "added・replaced・rejected のいずれか" },
      "処理": [
        "candidate の ID・rating・descriptor を検査する",
        "descriptor からセル番号を求める",
        "同じ個体が別のセルにいれば、旧セルの elite を外す",
        "セルが空なら追加する",
        "セルの elite より rating が厳密に高ければ置き換える",
        "それ以外は何もしない"
      ],
      "副作用": { "elites_・cell_of_participant_": "elite の追加・置換・削除を行う" },
      "エラー": { "invalid_argument": "ID が空、rating が非有限、descriptor が不正" }
    }
    */
    InsertOutcome insert(EliteCandidate candidate);

    /*
    {
      "責務": { "find_elite": "セル番号から、そのセルの elite を探す" },
      "引数": { "cell": "探すセル番号" },
      "戻り値": { "elite": "elite への参照。空なら nullptr" }
    }
    */
    [[nodiscard]] const EliteEntry* find_elite(const CellIndex& cell) const noexcept;

    /*
    {
      "責務": { "find_participant": "個体IDから、その個体が elite になっているエントリを探す" },
      "引数": { "participant": "探す個体ID" },
      "戻り値": { "elite": "elite への参照。archive に無ければ nullptr" }
    }
    */
    [[nodiscard]] const EliteEntry* find_participant(const best::ParticipantId& participant) const noexcept;

    /*
    {
      "責務": { "elites": "全 elite を、セル番号の順で参照する" },
      "戻り値": { "elites": "セル番号から elite への対応。順序は辞書順" }
    }
    */
    [[nodiscard]] const std::map<CellIndex, EliteEntry>& elites() const noexcept;

    /*
    {
      "責務": { "occupied_cells": "elite で埋まっているセル数を返す" },
      "戻り値": { "count": "elite を保持しているセル数" }
    }
    */
    [[nodiscard]] std::size_t occupied_cells() const noexcept;

    /*
    {
      "責務": { "total_cells": "archive の総セル数を返す" },
      "戻り値": { "count": "全軸の分割数の積" }
    }
    */
    [[nodiscard]] std::size_t total_cells() const noexcept;

    /*
    {
      "責務": { "config": "archive の軸構成を参照する" },
      "戻り値": { "config": "投入時に検査済みの軸構成" }
    }
    */
    [[nodiscard]] const MapElitesConfig& config() const noexcept;

  private:
    MapElitesConfig config_;
    std::size_t total_cells_ = 0;
    std::map<CellIndex, EliteEntry> elites_;
    std::map<std::string, CellIndex> cell_of_participant_;
};

} /* namespace kadoka::league */
