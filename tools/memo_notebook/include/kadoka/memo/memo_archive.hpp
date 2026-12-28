#pragma once

#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace kadoka::memo {

/* {
  "責務": { "CellSource": "archive の記録が自己生成か外部seedかを表す。両者は別の cell に分け、結果を混ぜない" },
  "補足": ["外部seedの結果を自己生成の結果と混ぜないために、cell の同一性に含める（#441 #498）"]
} */
enum class CellSource { SelfPlay, ExternalSeed };

/* {
  "責務": { "Outcome": "経路の結果を、誰かのメモ帳の視点で表す。Pareto 保持の成果の軸に使う" },
  "補足": ["値の大小は成果の良さの順（Loss < Unknown < Draw < Win）。結果の評価方法は未確定（#428）"]
} */
enum class Outcome { Loss, Unknown, Draw, Win };

/* {
  "責務": { "CellKey": "粗い抽象化の鍵。抽象化の版と固定順の特徴列で cell を決め、衝突確認用の特徴列と検索用のハッシュを持つ" },
  "フィールド": {
    "abstraction_version": "抽象化の版。版が違う鍵は比較しない",
    "features": "固定順の粗い特徴列（駒配置・玉位置・持駒・進行度・戦型・攻守構造などの分類値）",
    "hash": "抽象化の版と特徴列から決まる FNV-1a 64bit のハッシュ。検索用で、一致の判定には使わない"
  },
  "補足": [
    "粗い鍵が一致しても、同じ局面・同じ履歴・勝敗の証明とは扱わない（#441）",
    "特徴の細かい定義は未確定のため、呼び出し側が決める（#441）",
    "作成は make_cell_key を使う。hash と特徴列の不整合は MemoArchive::insert で拒否する"
  ]
} */
struct CellKey {
    std::uint32_t abstraction_version;
    std::vector<std::uint32_t> features;
    std::uint64_t hash;
};

/* {
  "責務": { "make_cell_key": "抽象化の版と特徴列から CellKey を作り、ハッシュを計算する" },
  "処理": ["特徴列が空でないかを検証する", "版と特徴列から FNV-1a 64bit のハッシュを計算する", "CellKey を返す"],
  "引数": {
    "abstraction_version": "抽象化の版",
    "features": "固定順の粗い特徴列（空は不可）"
  },
  "戻り値": { "key": "ハッシュを含む CellKey" },
  "エラー": { "std::invalid_argument": "features が空のとき" }
} */
CellKey make_cell_key(std::uint32_t abstraction_version, std::vector<std::uint32_t> features);

/* {
  "責務": { "operator==": "2つの CellKey が同じ版と同じ特徴列かを判定する。ハッシュは比較しない" },
  "引数": { "lhs": "左辺", "rhs": "右辺" },
  "戻り値": { "equal": "版と特徴列が両方一致するなら true" },
  "補足": ["衝突を確かめるため、ハッシュの一致だけで同一とは判定しない"]
} */
bool operator==(const CellKey& lhs, const CellKey& rhs);

/* {
  "責務": { "operator<": "CellKey を版、特徴列の順に並べる。archive の写像の順序に使う" },
  "引数": { "lhs": "左辺", "rhs": "右辺" },
  "戻り値": { "less": "lhs が rhs より前に並ぶなら true" },
  "補足": ["ハッシュは比較しない。順序は版と特徴列だけで決まるため、結果は再現できる"]
} */
bool operator<(const CellKey& lhs, const CellKey& rhs);

/* {
  "責務": { "CellRecord": "archive の1件。cell に属する代表局面1つと、その到達・探索の記録を持つ" },
  "フィールド": {
    "coarse_key": "所属する cell の粗い鍵",
    "exact_history_key": "完全な局面と履歴の鍵（FullMovePathHistory の identity() などの文字列）",
    "trajectory": "初期局面からの全着手列（USI形式）。復元と照合に使う",
    "parent_key": "この代表を発見した親の exact_history_key。初期局面からの発見は未設定",
    "visits": "この代表を訪問した回数",
    "novelty": "新規性の指標（0以上の有限値）",
    "return_attempts": "この代表へ戻る試行の回数",
    "return_successes": "戻りに成功した回数",
    "cost": "到達にかかった費用（探索ノード数などの単位は provenance に記録する）。小さいほど到達しやすい",
    "source": "自己生成か外部seedか",
    "outcome": "経路の結果",
    "opponent_policy_version": "相手の方策の版",
    "frontier_count": "この代表から未探索の応答の数",
    "provenance": "生成元（世代・探索予算・seed の出典など）の記録"
  },
  "補足": ["代表は cell ごとに複数保持し、Pareto 基準で置き換える（#441）", "保存するのは所有する値だけで、SearchRequest や履歴の参照は持たない（#498）"]
} */
struct CellRecord {
    CellKey coarse_key;
    std::string exact_history_key;
    std::vector<std::string> trajectory;
    std::optional<std::string> parent_key;
    std::uint64_t visits;
    double novelty;
    std::uint64_t return_attempts;
    std::uint64_t return_successes;
    std::uint64_t cost;
    CellSource source;
    Outcome outcome;
    std::string opponent_policy_version;
    std::uint64_t frontier_count;
    std::string provenance;
};

/* {
  "責務": { "InsertStatus": "MemoArchive::insert の結果を表す" },
  "補足": [
    "AddedCell: 新しい cell を作った",
    "AddedRepresentative: 既存の cell に代表を加えた（支配される代表を取り除いた場合を含む）",
    "Merged: 同じ exact_history_key の代表へ訪問と戻りの回数を加えた",
    "Rejected: 容量上限、または Pareto 基準で既存の代表に支配された、または容量で最も不利な代表に劣る"
  ]
} */
enum class InsertStatus { AddedCell, AddedRepresentative, Merged, Rejected };

/* {
  "責務": { "ArchiveStats": "archive の状態を集計し、粗い鍵の衝突と抽象化の退化を監視するための値を返す" },
  "フィールド": {
    "cells": "cell の数（自己生成と外部seedを別に数える）",
    "representatives": "代表の総数",
    "multi_representative_cells": "代表を2つ以上持つ cell の数。粗い鍵で異なる局面がまとまった可能性を示す"
  }
} */
struct ArchiveStats {
    std::size_t cells;
    std::size_t representatives;
    std::size_t multi_representative_cells;
};

/* {
  "責務": { "MemoArchive": "粗い鍵で cell に分類した局面の archive を、容量上限つきで管理する。cell ごとに代表を Pareto 基準で保持する" },
  "フィールド": {
    "max_cells": "cell の数の上限（自己生成と外部seedの合計）",
    "max_representatives_per_cell": "cell ごとの代表の数の上限",
    "cells_": "同一性（source, 版, 特徴列）から代表の一覧への写像。順序は決まっているので結果は再現できる"
  },
  "処理": [
    "insert で記録を検証し、同じ exact_history_key なら訪問と戻りを合算する",
    "既存の代表に支配される記録は採用しない",
    "記録が支配する代表を取り除き、容量が残っていれば加える",
    "容量が一杯なら、最も不利な代表と比べて勝る場合だけ置き換える"
  ],
  "補足": [
    "Pareto 基準は、到達費用が小さい・成果が大きい・新規性が大きい、の3軸（#441）",
    "容量の既定値は持たない。呼び出し側が測って決めた値を渡す（#441）",
    "実装の replay 復元と探索 runner は #217 と #498 に依存するため、ここには含まない"
  ]
} */
class MemoArchive {
  public:
    /* {
      "責務": { "MemoArchive": "容量上限を設定して空の archive を作る" },
      "処理": ["上限が0でないか検証する", "空の cell の写像を作る"],
      "引数": {
        "max_cells": "cell の数の上限（1以上）",
        "max_representatives_per_cell": "cell ごとの代表の数の上限（1以上）"
      },
      "エラー": { "std::invalid_argument": "どちらかの上限が0のとき" }
    } */
    MemoArchive(std::size_t max_cells, std::size_t max_representatives_per_cell);

    /* {
      "責務": { "insert": "1件の記録を archive へ入れ、結果を返す" },
      "処理": [
        "記録を検証する（exact_history_key が空でない、novelty が有限かつ0以上、ハッシュが特徴列と一致する）",
        "同じ cell が無ければ、容量内なら新しい cell を作る",
        "同じ exact_history_key の代表があれば、訪問と戻りの回数を合算する",
        "既存の代表に支配されていれば拒否する",
        "支配される代表を取り除き、容量内なら加える",
        "容量が一杯なら、最も不利な代表より勝る場合だけ置き換える"
      ],
      "引数": { "record": "入れる記録" },
      "戻り値": { "status": "AddedCell, AddedRepresentative, Merged, Rejected のいずれか" },
      "副作用": { "cells_": "記録に応じて cell と代表を追加・置換・合算する" },
      "エラー": { "std::invalid_argument": "記録の検証に失敗したとき" },
      "補足": ["同じ exact_history_key は同じ粗い鍵の cell に入る前提（粗い鍵は局面から決まる）"]
    } */
    InsertStatus insert(const CellRecord& record);

    /* {
      "責務": { "find": "source と粗い鍵に対応する cell の代表の一覧を返す" },
      "処理": ["同一性を作る", "cells_ から探す"],
      "引数": {
        "source": "自己生成か外部seedか",
        "key": "粗い鍵"
      },
      "戻り値": { "representatives": "代表の一覧へのポインタ。cell が無ければ nullptr" }
    } */
    const std::vector<CellRecord>* find(CellSource source, const CellKey& key) const;

    /* {
      "責務": { "stats": "cell と代表の数、および複数代表の cell の数を集計する" },
      "処理": ["cells_ を走査して数を数える"],
      "戻り値": { "stats": "集計結果" }
    } */
    ArchiveStats stats() const;

  private:
    std::size_t max_cells_;
    std::size_t max_representatives_;
    std::map<std::pair<CellSource, CellKey>, std::vector<CellRecord>> cells_;
};

} // namespace kadoka::memo
