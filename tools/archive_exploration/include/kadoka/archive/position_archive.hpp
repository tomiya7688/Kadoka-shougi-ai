#pragma once

#include <cstddef>
#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace kadoka::archive {

/* {
  "責務": {"PositionSummary": "局面を要約した4つの区分値を表す。Core局面からの区分の算出は接続側の責務（#228 の依存）"},
  "フィールド": {
    "ply_bucket": "手数の区分（0以上）",
    "material_bucket": "駒得の区分（0以上）",
    "king_danger_bucket": "玉の危険度の区分（0以上）",
    "hand_bucket": "持ち駒量の区分（0以上）"
  }
} */
struct PositionSummary {
    int ply_bucket = 0;
    int material_bucket = 0;
    int king_danger_bucket = 0;
    int hand_bucket = 0;
};

/* {
  "責務": {"SampleOrigin": "アーカイブ済み局面を作った元サンプルの出所を、識別子の組で表す"},
  "フィールド": {
    "dataset_id": "データセットID（空は不可）",
    "sample_id": "サンプルID（空は不可）"
  }
} */
struct SampleOrigin {
    std::string dataset_id;
    std::string sample_id;
};

/* {
  "責務": {"PositionObservation": "1回の到達観測（要約・難しさ・出所）を表す。対局データの読み込み結果の口"},
  "フィールド": {
    "summary": "到達した局面の要約",
    "difficulty": "難しさ（0以上1以下の有限値）。例: 再評価の不一致度",
    "origin": "観測元サンプルの出所"
  }
} */
struct PositionObservation {
    PositionSummary summary;
    double difficulty = 0.0;
    SampleOrigin origin;
};

/* {
  "責務": {"ArchiveEntry": "アーカイブ上の1つの要約キーに対する集計値を保持する"},
  "フィールド": {
    "key": "要約キー",
    "reach_count": "観測された到達回数",
    "explored_count": "探索（選択）済みの回数",
    "difficulty": "観測された難しさの最大値",
    "origin": "最初に到達させたサンプルの出所"
  }
} */
struct ArchiveEntry {
    std::string key;
    std::uint64_t reach_count = 0;
    std::uint64_t explored_count = 0;
    double difficulty = 0.0;
    SampleOrigin origin;
};

/* {
  "責務": {"BranchRolloutPort": "アーカイブ局面から合法な対局・再評価を派生させる口。実装は Core 局面接続と対局実行側が持つ（#228 の依存）"},
  "補足": ["この宣言は仕様のみで、本ファイルに実装は無い", "依存: Core の合法手生成と再評価経路（Kadoka Best Active Re-evaluation）"]
} */
class BranchRolloutPort {
  public:
    /* {
      "責務": {"~BranchRolloutPort": "派生元の口を破棄する"},
      "処理": ["基底クラスとして派生先の破棄を正しく伝播する"],
      "引数": {},
      "戻り値": {}
    } */
    virtual ~BranchRolloutPort() = default;

    /* {
      "責務": {"rollout": "エントリの局面から branch_count 件の派生対局・再評価を行い、生成件数を返す"},
      "処理": ["呼び出し側が要求した派生数を実装側へ渡す", "実装側が生成した件数を返す"],
      "引数": {
        "entry": "派生元のアーカイブ項目",
        "branch_count": "派生させる件数（0は生成無し）"
      },
      "戻り値": {"produced": "実際に生成した派生件数"},
      "エラー": {"実装側の失敗": "実装側の定義に従う（本口の契約では例外を送出してよい）"}
    } */
    virtual std::size_t rollout(const ArchiveEntry& entry, std::size_t branch_count) = 0;
};

/* {
  "責務": {"PositionObservationSource": "対局データから到達観測の一覧を読み出す口。実装は学習データ読み込み側が持つ（#228 の依存）"},
  "補足": ["この宣言は仕様のみで、本ファイルに実装は無い"]
} */
class PositionObservationSource {
  public:
    /* {
      "責務": {"~PositionObservationSource": "読み出し元の口を破棄する"},
      "処理": ["基底クラスとして派生先の破棄を正しく伝播する"],
      "引数": {},
      "戻り値": {}
    } */
    virtual ~PositionObservationSource() = default;

    /* {
      "責務": {"read_observations": "到達観測の一覧を読み出す"},
      "処理": ["読み出し元から観測を順に取り出す"],
      "引数": {},
      "戻り値": {"observations": "到達観測の一覧"}
    } */
    virtual std::vector<PositionObservation> read_observations() = 0;
};

/* {
  "責務": {"make_summary_key": "局面要約を安定した要約キー文字列へ変換する"},
  "処理": ["1: 各区分が0以上か検査する", "2: 固定の書式 p{ply}-m{material}-k{king}-h{hand} で連結する"],
  "引数": {"summary": "局面の要約"},
  "戻り値": {"key": "要約キー（同じ要約からは常に同じ文字列）"},
  "エラー": {"invalid_argument": "いずれかの区分が負の値の場合"}
} */
std::string make_summary_key(const PositionSummary& summary);

/* {
  "責務": {"PositionArchive": "要約キーごとの到達回数・難しさ・探索回数を集計し、次に探索する局面を選ぶ"},
  "フィールド": {
    "entries": "要約キーから集計値への対応（キー順に並ぶ）"
  },
  "処理": ["観測を要約キー単位で集計する", "未探索・珍しさ・難しさから探索候補を順位付けする"],
  "補足": [
    "乱数を使わず、同じ観測の順序からは同じ順位が得られる",
    "珍しさは到達回数が少ないほど大きい（novelty = 1 / sqrt(reach_count)）",
    "探索優先度は difficulty * novelty / (1 + explored_count)。同点は要約キーの昇順"
  ]
} */
class PositionArchive {
  public:
    /* {
      "責務": {"observe": "1回の到達観測を要約キー単位で集計する"},
      "処理": [
        "1: 出所と難しさを検査する",
        "2: 要約キーを作る",
        "3: 到達回数を1増やし、難しさは最大値を残す",
        "4: 初めて到達したキーには観測の出所を記録する"
      ],
      "引数": {"observation": "到達観測"},
      "戻り値": {},
      "副作用": {"entries": "要約キーの集計値を追加または更新する"},
      "エラー": {
        "invalid_argument": "出所の識別子が空、難しさが非有限または0から1の範囲外、区分が負の場合"
      }
    } */
    void observe(const PositionObservation& observation);

    /* {
      "責務": {"observe_all": "観測の一覧を順に集計する"},
      "処理": ["観測の順に observe を呼ぶ"],
      "引数": {"observations": "到達観測の一覧"},
      "戻り値": {},
      "副作用": {"entries": "各観測の結果を集計へ反映する"},
      "エラー": {"invalid_argument": "いずれかの観測が observe の条件を満たさない場合（それより前の観測は反映済み）"}
    } */
    void observe_all(const std::vector<PositionObservation>& observations);

    /* {
      "責務": {"novelty": "要約キーの珍しさ（1 / sqrt(到達回数)）を返す"},
      "処理": ["1: キーを検索する", "2: 到達回数から珍しさを計算する"],
      "引数": {"key": "要約キー"},
      "戻り値": {"score": "0より大きく1以下の珍しさ"},
      "エラー": {"out_of_range": "キーが未登録の場合"}
    } */
    double novelty(const std::string& key) const;

    /* {
      "責務": {"priority": "要約キーの探索優先度（difficulty * novelty / (1 + explored_count)）を返す"},
      "処理": ["1: キーを検索する", "2: 難しさ・珍しさ・探索回数から優先度を計算する"],
      "引数": {"key": "要約キー"},
      "戻り値": {"score": "探索優先度"},
      "エラー": {"out_of_range": "キーが未登録の場合"}
    } */
    double priority(const std::string& key) const;

    /* {
      "責務": {"select_frontier": "探索優先度の高い順に要約キーを最大 limit 件選ぶ"},
      "処理": ["1: 全キーの優先度を求める", "2: 優先度の降順、同点は要約キーの昇順に整列する", "3: 先頭 limit 件を返す"],
      "引数": {"limit": "選ぶ最大件数（0は空を返す）"},
      "戻り値": {"keys": "選ばれた要約キーの一覧（優先度の高い順）"}
    } */
    std::vector<std::string> select_frontier(std::size_t limit) const;

    /* {
      "責務": {"select_unexplored": "未探索（explored_count が 0）のキーを優先度順に最大 limit 件選ぶ"},
      "処理": ["1: 未探索のキーだけを対象にする", "2: select_frontier と同じ順で整列して先頭 limit 件を返す"],
      "引数": {"limit": "選ぶ最大件数（0は空を返す）"},
      "戻り値": {"keys": "選ばれた未探索の要約キーの一覧"}
    } */
    std::vector<std::string> select_unexplored(std::size_t limit) const;

    /* {
      "責務": {"mark_explored": "要約キーを1回探索済みとして記録する"},
      "処理": ["1: キーを検索する", "2: 探索回数を1増やす"],
      "引数": {"key": "探索した要約キー"},
      "戻り値": {},
      "副作用": {"entries": "該当キーの explored_count を1増やす"},
      "エラー": {"out_of_range": "キーが未登録の場合"}
    } */
    void mark_explored(const std::string& key);

    /* {
      "責務": {"find": "要約キーの集計値を読み取り専用で返す"},
      "処理": ["1: キーを検索する", "2: 見つかった項目を返す"],
      "引数": {"key": "要約キー"},
      "戻り値": {"entry": "集計値への参照"},
      "エラー": {"out_of_range": "キーが未登録の場合"}
    } */
    const ArchiveEntry& find(const std::string& key) const;

    /* {
      "責務": {"size": "登録されている要約キーの数を返す"},
      "処理": ["登録数を返す"],
      "引数": {},
      "戻り値": {"count": "要約キーの数"}
    } */
    std::size_t size() const;

  private:
    std::map<std::string, ArchiveEntry> entries_;
};

} // namespace kadoka::archive
