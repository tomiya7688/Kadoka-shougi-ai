#pragma once

#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace kadoka::memory {

/* {
  "責務": { "MemoryTier": "エピソード記憶の保持層を表す" },
  "フィールド": {
    "short_term": "同じ対局・大会の中だけ保持する",
    "long_term": "終了時に有用だと判定され、対局をまたいで保持する"
  }
} */
enum class MemoryTier : std::uint8_t { short_term, long_term };

/* {
  "責務": { "Episode": "過去の1局面での選択と結果を、検索キーと適用条件に分けて保持する" },
  "フィールド": {
    "key": "検索キー（局面の特徴量）。類似度の計算だけに使い、適用可否は見ない",
    "ruleset": "適用条件: 対象ルール。検索対象と完全一致した時だけ適用する",
    "opponent_family": "適用条件: 対象の相手系統。空なら任意の相手に適用する",
    "action": "採用された着手（呼び出し側が定める不透明な識別子）",
    "outcome": "結果。-1（負けに近い失敗）から1（勝ちに近い成功）まで"
  }
} */
struct Episode {
    std::vector<double> key;
    std::string ruleset;
    std::string opponent_family;
    std::uint32_t action = 0;
    double outcome = 0.0;
};

/* {
  "責務": { "Query": "現在局面で記憶を参照する条件を表す" },
  "フィールド": {
    "key": "現在局面の検索キー",
    "ruleset": "現在のルール。Episode.ruleset と一致しなければ適用しない",
    "opponent_family": "相手系統。空は未知相手を表し、寄与を下げる"
  }
} */
struct Query {
    std::vector<double> key;
    std::string ruleset;
    std::string opponent_family;
};

/* {
  "責務": { "MemoryEntry": "保持中の1件の記憶と、その運用状態を表す" },
  "フィールド": {
    "id": "記憶の識別子（登録順に増える）",
    "episode": "登録されたエピソード",
    "tier": "現在の保持層",
    "usefulness": "有用度（0から1）。使用結果で更新する",
    "reevaluation": "再評価の結果。あれば outcome の代わりに使う",
    "uses": "参照されて結果が報告された回数",
    "invalidated": "反例により無効化済みか"
  }
} */
struct MemoryEntry {
    std::uint64_t id = 0;
    Episode episode;
    MemoryTier tier = MemoryTier::short_term;
    double usefulness = 0.5;
    std::optional<double> reevaluation;
    std::uint64_t uses = 0;
    bool invalidated = false;
};

/* {
  "責務": { "Retrieval": "1件の検索結果と、その記憶が寄与する重みを表す" },
  "フィールド": {
    "entry_id": "検索された記憶の識別子",
    "similarity": "検索キーの類似度（0から1）",
    "gate": "信頼度ゲート通過後の寄与の重み（0から1）",
    "action": "記憶が推奨する着手",
    "outcome": "使用した結果（再評価があれば再評価値）"
  }
} */
struct Retrieval {
    std::uint64_t entry_id = 0;
    double similarity = 0.0;
    double gate = 0.0;
    std::uint32_t action = 0;
    double outcome = 0.0;
};

/* {
  "責務": { "MemoryContribution": "着手ごとの記憶からの寄与を表す" },
  "フィールド": {
    "action": "寄与の対象となる着手",
    "weight": "寄与の総重み（各検索結果の gate の和）",
    "mean_outcome": "重みつきの平均結果（-1から1）。負なら避ける根拠になる"
  }
} */
struct MemoryContribution {
    std::uint32_t action = 0;
    double weight = 0.0;
    double mean_outcome = 0.0;
};

/* {
  "責務": { "MemoryConfig": "記憶の容量・検索・信頼度ゲート・学習の既定値を保持する" },
  "フィールド": {
    "short_term_capacity": "短期記憶の上限件数",
    "long_term_capacity": "長期記憶の上限件数",
    "top_k": "検索で返す件数の上限",
    "min_similarity": "これ未満の類似度の記憶は寄与させない",
    "min_gate": "寄与の重みがこれ未満なら0として除外する",
    "unknown_opponent_factor": "未知相手のとき、相手非依存の記憶の重みに掛ける係数（0から1）",
    "usefulness_rate": "使用結果で有用度を更新する割合（0から1）",
    "promote_threshold": "終了時に短期から長期へ昇格する有用度の下限",
    "prune_threshold": "終了時にこれ未満の長期記憶を削除する有用度の上限"
  }
} */
struct MemoryConfig {
    std::size_t short_term_capacity = 64;
    std::size_t long_term_capacity = 4096;
    std::size_t top_k = 8;
    double min_similarity = 0.5;
    double min_gate = 0.05;
    double unknown_opponent_factor = 0.5;
    double usefulness_rate = 0.2;
    double promote_threshold = 0.6;
    double prune_threshold = 0.2;
};

/* {
  "責務": { "EpisodeMemory": "短期と長期のエピソード記憶を保持し、検索・結果による調整・反例による無効化を行う" },
  "処理": [
    "1: 登録時にエピソードを検証し、短期記憶へ追加する（容量超過は有用度の最も低い短期記憶を捨てる）",
    "2: 検索時に無効化済み・ルール不一致・類似度不足・寄与不足の記憶を除外する",
    "3: 検索結果を重みつきで着手ごとに集約し、寄与として返す",
    "4: 使用結果と再評価で有用度と結果を更新し、反例で記憶を無効化する",
    "5: 対局・大会の終了時に有用な短期記憶を長期へ昇格し、短期記憶を消去する"
  ],
  "フィールド": {
    "config_": "既定値と閾値",
    "entries_": "id順に保持する全記憶",
    "next_id_": "次に割り当てる識別子"
  },
  "補足": [
    "内部状態は単一スレッドから操作する前提とする",
    "局面から検索キーを作る処理と、着手の意味づけは呼び出し側の責任とする"
  ]
} */
class EpisodeMemory {
  public:
    /* {
      "責務": { "EpisodeMemory": "設定を受け取り、空の記憶を作る" },
      "処理": ["1: 閾値と容量を検証する", "2: 空の記憶を作る"],
      "引数": { "config": "記憶の既定値と閾値" },
      "エラー": { "std::invalid_argument": "閾値が0から1の範囲外、または容量が0" }
    } */
    explicit EpisodeMemory(MemoryConfig config = {});

    /* {
      "責務": { "record": "1局面の選択と結果を短期記憶へ登録する" },
      "処理": [
        "1: エピソードの値域と空欄を検証する",
        "2: 有用度を中立値で初期化して短期記憶へ追加する",
        "3: 短期記憶が容量を超えたら有用度が最も低い短期記憶を捨てる"
      ],
      "引数": { "episode": "登録するエピソード" },
      "戻り値": { "id": "登録された記憶の識別子" },
      "副作用": { "entries_": "記憶を追加し、容量超過時は1件削除する" },
      "エラー": { "std::invalid_argument": "キーが空・非有限、ルールが空、結果が[-1,1]の範囲外" }
    } */
    std::uint64_t record(const Episode& episode);

    /* {
      "責務": { "retrieve": "現在局面に適用できる記憶を、寄与の重みつきで上位k件返す" },
      "処理": [
        "1: 検索キーの有限性を検証する",
        "2: 無効化済み・ルール不一致・相手不一致・次元不一致を除外する",
        "3: 類似度を 1/(1+距離) で求め、min_similarity 未満を除外する",
        "4: 有用度・再評価・未知相手の係数を掛けて寄与の重みを求め、min_gate 未満を除外する",
        "5: 重みの大きい順（同点は識別子順）に top_k 件返す"
      ],
      "引数": { "query": "現在局面の検索条件" },
      "戻り値": { "results": "寄与の重みの大きい順の検索結果" },
      "エラー": { "std::invalid_argument": "検索キーが非有限" }
    } */
    [[nodiscard]] std::vector<Retrieval> retrieve(const Query& query) const;

    /* {
      "責務": { "contributions": "検索結果を着手ごとに集約し、記憶からの寄与を返す" },
      "処理": [
        "1: retrieve で適用可能な記憶を求める",
        "2: 着手ごとに重みの和と重みつき平均結果を求める",
        "3: 重みの大きい順（同点は着手番号順）に並べる"
      ],
      "引数": { "query": "現在局面の検索条件" },
      "戻り値": { "contributions": "着手ごとの寄与。寄与がなければ空" },
      "エラー": { "std::invalid_argument": "検索キーが非有限" }
    } */
    [[nodiscard]] std::vector<MemoryContribution> contributions(const Query& query) const;

    /* {
      "責務": { "report_outcome": "記憶を使った後の実際の結果で有用度を更新する" },
      "処理": [
        "1: 結果を[-1,1]の範囲で検証する",
        "2: 結果を0から1へ写して有用度へ指数移動平均で反映する",
        "3: 使用回数を1増やす"
      ],
      "引数": { "id": "使用した記憶の識別子", "outcome": "実際の結果" },
      "戻り値": { "updated": "記憶が見つかって更新したか" },
      "副作用": { "entries_": "有用度・使用回数を更新する" },
      "エラー": { "std::invalid_argument": "結果が[-1,1]の範囲外または非有限" }
    } */
    bool report_outcome(std::uint64_t id, double outcome);

    /* {
      "責務": { "reevaluate": "記憶の結果を再評価の値で置き換える" },
      "処理": ["1: 値を[-1,1]で検証する", "2: 再評価値を記憶へ保存する（以後の検索はこれを使う）"],
      "引数": { "id": "再評価する記憶の識別子", "value": "再評価による結果" },
      "戻り値": { "updated": "記憶が見つかって更新したか" },
      "副作用": { "entries_": "再評価値を設定する" },
      "エラー": { "std::invalid_argument": "値が[-1,1]の範囲外または非有限" }
    } */
    bool reevaluate(std::uint64_t id, double value);

    /* {
      "責務": { "invalidate_by_counterexample": "反例が見つかった記憶を無効化し、以後の検索から外す" },
      "処理": ["1: 記憶を探す", "2: 無効化フラグを立てる（削除はしない）"],
      "引数": { "id": "反例に当たった記憶の識別子" },
      "戻り値": { "invalidated": "記憶が見つかって無効化したか" },
      "副作用": { "entries_": "invalidated を true にする" },
      "補足": ["無効化済みの記憶は、終了時の整理で削除される"]
    } */
    bool invalidate_by_counterexample(std::uint64_t id);

    /* {
      "責務": { "end_session": "対局・大会の終了時に記憶を整理する" },
      "処理": [
        "1: 無効化済みと有用度が prune_threshold 未満の長期記憶を削除する",
        "2: 有用度が promote_threshold 以上の短期記憶を長期へ昇格する（長期の容量を超える分は有用度の低い順に削除する）",
        "3: 残りの短期記憶を消去する"
      ],
      "引数": {},
      "戻り値": { "promoted": "長期への昇格対象とした件数（上限超過で後に削除された分を含む）" },
      "副作用": { "entries_": "記憶の削除・昇格を行う" }
    } */
    std::size_t end_session();

    /* {
      "責務": { "find": "識別子から保持中の記憶を返す" },
      "処理": ["1: id で記憶を探す"],
      "引数": { "id": "記憶の識別子" },
      "戻り値": { "entry": "見つかった記憶。無ければ無し" }
    } */
    [[nodiscard]] std::optional<MemoryEntry> find(std::uint64_t id) const;

    /* {
      "責務": { "size": "保持中の記憶の件数を返す" },
      "処理": ["1: 全件数を返す（無効化済みを含む）"],
      "引数": {},
      "戻り値": { "count": "保持中の件数" }
    } */
    [[nodiscard]] std::size_t size() const;

  private:
    MemoryConfig config_;
    std::map<std::uint64_t, MemoryEntry> entries_;
    std::uint64_t next_id_ = 1;
};

} /* namespace kadoka::memory */
