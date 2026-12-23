#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace kadoka::retrieval {

/* {
  "責務": "MemoryKind: 外部Memoryに置く記憶の種類を表す",
  "フィールド": {
    "exact_transposition": "同一局面（転置を含む）を state_key の一致で引く記憶",
    "approximate_state": "状態の埋め込みベクトルの類似度で引く記憶",
    "tactical_motif": "戦術パターンの名前（tag）で引く記憶",
    "historical_failure": "過去に失敗した局面の記録（tag で引く）",
    "opponent_observation": "対戦相手ごとの観測（相手の識別子を tag に入れて引く）"
  }
} */
enum class MemoryKind : std::uint8_t {
    exact_transposition,
    approximate_state,
    tactical_motif,
    historical_failure,
    opponent_observation
};

/* {
  "責務": "MemorySource: 記憶の由来を表す",
  "フィールド": {
    "search_result": "探索結果から作った記憶",
    "game_record": "対局記録から作った記憶",
    "training_sample": "学習サンプルから作った記憶"
  }
} */
enum class MemorySource : std::uint8_t { search_result, game_record, training_sample };

/* {
  "責務": "VerificationState: 検索結果が search や value の検証を通ったかを表す",
  "フィールド": {
    "unverified": "検証していない（新規の記憶の既定値）",
    "verified": "検証で一致した。正解とは限らず、補助情報として扱う根拠になる",
    "rejected": "検証で一致しなかった。補助情報として使わない"
  },
  "補足": "この値は正解の証明ではない。検索・評価側の検証結果を記録するだけである"
} */
enum class VerificationState : std::uint8_t { unverified, verified, rejected };

/* {
  "責務": "kConfidencePriorWeight: 信頼度を経験で更新するときの初期値の重み（件数相当）を定める",
  "補足": "2.0 は、初期値が2件分の経験と同じ重みを持つことを表す。少ない結果では初期値が残り、結果が積み重なると結果の割合へ近づく。Laplace 平滑化（重み2）と同じ形"
} */
inline constexpr double kConfidencePriorWeight = 2.0;

/* {
  "責務": "MemoryEntry: 外部Memoryの1件を表し、由来・年齢・評価・信頼度と検証状態を保持する",
  "フィールド": {
    "id": "記憶の識別子。MemoryStore::add が1から順に振る",
    "kind": "記憶の種類",
    "source": "由来",
    "created_at": "作成時点の世代番号（年齢は現在の世代から引く）",
    "state_key": "exact_transposition の局面キー。それ以外は空でもよい",
    "embedding": "approximate_state の状態埋め込み。空でもよい",
    "tag": "戦術名・失敗の分類・相手の識別子。tag で引く種類では空にできない",
    "rating": "由来の評価値（任意、有限かつ0以上）。無ければ空",
    "prior_confidence": "作成時の信頼度（0以上1以下）。経験の更新の基点として保持する",
    "confidence": "現在の信頼度（0以上1以下）。作成時は prior_confidence と同じ",
    "successes": "結果が役に立った回数",
    "trials": "結果を記録した回数（successes 以上）",
    "verification": "検証状態。作成時は unverified"
  }
} */
struct MemoryEntry {
    std::uint64_t id = 0;
    MemoryKind kind = MemoryKind::exact_transposition;
    MemorySource source = MemorySource::search_result;
    std::uint64_t created_at = 0;
    std::optional<std::uint64_t> state_key;
    std::vector<double> embedding;
    std::string tag;
    std::optional<double> rating;
    double prior_confidence = 0.0;
    double confidence = 0.0;
    std::uint64_t successes = 0;
    std::uint64_t trials = 0;
    VerificationState verification = VerificationState::unverified;
};

/* {
  "責務": "RetrievalQuery: 現在の局面や状況から記憶を引く条件を表す",
  "フィールド": {
    "now": "現在の世代番号。年齢は now から created_at を引いて求める",
    "state_key": "局面キー。exact_transposition の一致に使う",
    "embedding": "状態埋め込み。approximate_state の類似度に使う（空なら類似検索をしない）",
    "tag": "戦術名・相手の識別子。tag で引く種類の一致に使う（空なら tag 検索をしない）",
    "kind": "種類の絞り込み（空なら全種類）",
    "max_age": "許容する最大の年齢（空なら制限なし）",
    "min_confidence": "許容する信頼度の下限（0以上1以下）",
    "min_similarity": "許容する類似度の下限（0以上1以下）",
    "max_results": "返す件数の上限（1以上）。補助情報として多すぎないように絞る"
  }
} */
struct RetrievalQuery {
    std::uint64_t now = 0;
    std::optional<std::uint64_t> state_key;
    std::vector<double> embedding;
    std::string tag;
    std::optional<MemoryKind> kind;
    std::optional<std::uint64_t> max_age;
    double min_confidence = 0.0;
    double min_similarity = 0.0;
    std::size_t max_results = 8;
};

/* {
  "責務": "RetrievedMemory: 検索で返す1件の補助情報を表す。正解の判定は含まない",
  "フィールド": {
    "id": "記憶の識別子",
    "kind": "記憶の種類",
    "source": "由来",
    "similarity": "一致の強さ（0以上1以下）。exact と tag の一致は 1",
    "age": "現在から作成までの世代数",
    "rating": "由来の評価値（無ければ空）",
    "confidence": "信頼度",
    "verification": "検証状態。検索では変えない。呼び出し側が検証してから扱いを決める"
  },
  "補足": "この構造体には正解・最善手を示す項目が無い。返された記憶は検証されるまで unverified のまま扱う"
} */
struct RetrievedMemory {
    std::uint64_t id = 0;
    MemoryKind kind = MemoryKind::exact_transposition;
    MemorySource source = MemorySource::search_result;
    double similarity = 0.0;
    std::uint64_t age = 0;
    std::optional<double> rating;
    double confidence = 0.0;
    VerificationState verification = VerificationState::unverified;
};

/* {
  "責務": "MemoryStore: 外部Memoryを保持し、由来と経験に基づく信頼度を更新する",
  "処理": {
    "1": "add で入力を検査し、id を1から順に振って保存する",
    "2": "record_outcome で結果を経験に加え、信頼度を再計算する",
    "3": "set_verification で検証状態を記録する"
  },
  "補足": "記憶は削除しない。id は添字（id - 1）で引ける。永続化と索引は未実装（依存: 保存形式の決定）"
} */
class MemoryStore {
  public:
    /* {
      "責務": "add: 記憶1件を検査して保存し、振られた id を返す",
      "処理": {
        "1": "種類ごとに必要な項目（state_key・embedding・tag）を検査する",
        "2": "信頼度・評価値・埋め込みの値域を検査する",
        "3": "経験の件数（successes・trials）と検証状態が作成時の値（0・unverified）であることを確認する",
        "4": "id を振り、confidence を prior_confidence にも写して保存する"
      },
      "引数": {
        "entry": "保存する記憶（id は無視する）"
      },
      "戻り値": "振られた id",
      "エラー": "入力が不正、または経験の件数・検証状態が作成時の値でなければ std::invalid_argument を送出する"
    } */
    std::uint64_t add(MemoryEntry entry);

    /* {
      "責務": "record_outcome: 記憶を使った結果を経験に加え、信頼度を更新する",
      "処理": {
        "1": "id が存在することを確認する",
        "2": "trials を1増やし、helpful なら successes を1増やす",
        "3": "信頼度を (初期値 * 重み + successes) / (重み + trials) で再計算する"
      },
      "引数": {
        "id": "結果を記録する記憶の id",
        "helpful": "結果が役に立ったか"
      },
      "戻り値": "なし",
      "エラー": "id が存在しなければ std::invalid_argument を送出する",
      "補足": "初期値は作成時の信頼度。件数が増えるほど結果の割合が効く"
    } */
    void record_outcome(std::uint64_t id, bool helpful);

    /* {
      "責務": "set_verification: 検索結果の検証状態を記録する",
      "処理": {
        "1": "id が存在することを確認する",
        "2": "検証状態を書き換える"
      },
      "引数": {
        "id": "検証した記憶の id",
        "state": "検証の結果"
      },
      "戻り値": "なし",
      "エラー": "id が存在しなければ std::invalid_argument を送出する"
    } */
    void set_verification(std::uint64_t id, VerificationState state);

    /* {
      "責務": "entries: 保存しているすべての記憶を id の順に返す",
      "戻り値": "記憶の一覧（読み取りのみ）"
    } */
    std::span<const MemoryEntry> entries() const;

  private:
    std::vector<MemoryEntry> entries_;
};

/* {
  "責務": "retrieve: 条件に合う記憶を類似度の高い順に最大件数まで返す",
  "処理": {
    "1": "条件（信頼度の下限・種類・類似度の下限・最大年齢）の値域と now を検査する",
    "2": "種類ごとに一致を求める（exact は局面キー、approximate は余弦類似度、その他は tag の一致）",
    "3": "年齢・信頼度・類似度で絞り、類似度・信頼度の降順、id の昇順で整列して上限件数まで返す"
  },
  "引数": {
    "store": "検索する記憶の一覧",
    "query": "検索条件"
  },
  "戻り値": "一致した記憶の補助情報の一覧。検証状態は変えない",
  "エラー": "条件が不正、または created_at が now より後の記憶がある場合は std::invalid_argument を送出する",
  "補足": "埋め込みの次元が異なる記憶は類似度を求めず一致させない。ゼロベクトルの類似度は0とする"
} */
std::vector<RetrievedMemory> retrieve(const MemoryStore& store, const RetrievalQuery& query);

} /* namespace kadoka::retrieval */
