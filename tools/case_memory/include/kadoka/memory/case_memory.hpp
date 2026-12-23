#pragma once

#include <cstddef>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace kadoka::memory {

/* {
  "責務": {"kDefaultSimilarityThreshold": "類似とみなす類似度の既定のしきい値（0以上1以下）"},
  "補足": ["0.9 は mistake_collector の high_priority_confidence と同じ桁に合わせた。Issue #269 の仕様が固まるまでの値"]
} */
inline constexpr double kDefaultSimilarityThreshold = 0.9;

/* {
  "責務": {"kDefaultMinCount": "避ける手として採用する既定の最小件数"},
  "補足": ["2 は1件だけの偶然の失敗を避けないための既定値。Issue #269 の仕様が固まるまでの値"]
} */
inline constexpr std::size_t kDefaultMinCount = 2;

/* {
  "責務": {"FailureCase": "過去に失敗した局面の特徴と、そこで避けるべき手と件数を1組で保持する"},
  "フィールド": {
    "features": "局面の特徴ベクトル（有限値。呼び出し側が抽出する。抽出自体は Core 依存で未実装）",
    "avoided_move": "避けるべき手（USI 表記などの識別子。Core 非依存のため文字列で保持する）",
    "count": "同じ特徴・同じ手で記録された失敗の件数（1以上）"
  },
  "補足": ["同じ特徴と同じ手の再記録は新しい事例を作らず、件数を増やす"]
} */
struct FailureCase {
    std::vector<double> features;
    std::string avoided_move;
    std::size_t count = 0;
};

/* {
  "責務": {"SimilarCase": "問い合わせ局面に似ていると判定した事例1件と、その類似度を表す"},
  "フィールド": {
    "index": "CaseMemory::cases() における事例の添字",
    "similarity": "問い合わせ局面との類似度（コサイン類似度、-1以上1以下）"
  }
} */
struct SimilarCase {
    std::size_t index = 0;
    double similarity = 0.0;
};

/* {
  "責務": {"AvoidedMove": "似た事例から集計した、避けるべき手1件と合計件数を表す"},
  "フィールド": {
    "avoided_move": "避けるべき手の識別子",
    "count": "似た事例で、この手について記録された失敗の合計件数"
  }
} */
struct AvoidedMove {
    std::string avoided_move;
    std::size_t count = 0;
};

/* {
  "責務": {"similarity": "2つの特徴ベクトルのコサイン類似度を返す"},
  "処理": ["長さが等しく有限であることを検査する", "内積とノルムからコサイン類似度を求める"],
  "引数": {"a": "比較する特徴ベクトル1", "b": "比較する特徴ベクトル2"},
  "戻り値": {"value": "コサイン類似度（-1以上1以下）"},
  "エラー": {"invalid_argument": "長さが違う、空、非有限値を含む、またはノルムが0の場合"},
  "補足": ["非負の特徴では結果は0以上1以下になる"]
} */
double similarity(std::span<const double> a, std::span<const double> b);

/* {
  "責務": {"CaseMemory": "過去に失敗した局面の事例を保持し、似た局面の事例と避けるべき手を検索する純粋な記憶部"},
  "フィールド": {
    "cases_": "記録された失敗事例の一覧（記録順）。全事例の特徴の長さは同じである"
  },
  "処理": ["record で事例を追加する", "find_similar で類似度がしきい値以上の事例を選ぶ", "avoided_moves で件数の多い手を集計する"],
  "副作用": ["record だけが内部の事例一覧を書き換える"],
  "補足": ["特徴抽出・探索への接続・学習は未実装（依存: Core / 学習基盤、Issue #269）"]
} */
class CaseMemory {
  public:
    /* {
      "責務": {"record": "局面の特徴と避けるべき手を1件の失敗として記録する"},
      "処理": ["入力を検査する", "同じ特徴・同じ手が既にあれば件数を増やす", "無ければ件数1の事例を追加する"],
      "引数": {"features": "局面の特徴ベクトル", "avoided_move": "避けるべき手の識別子"},
      "戻り値": {},
      "副作用": {"cases_": "事例を追加するか件数を増やす"},
      "エラー": {
        "invalid_argument": "特徴が空・非有限、手の識別子が空、または既存事例と長さが違う場合"
      }
    } */
    void record(std::span<const double> features, std::string_view avoided_move);

    /* {
      "責務": {"cases": "記録された失敗事例の一覧を返す"},
      "処理": ["内部の一覧への参照を返す"],
      "引数": {},
      "戻り値": {"cases": "記録順の失敗事例の一覧"},
      "副作用": {},
      "エラー": {}
    } */
    std::span<const FailureCase> cases() const;

    /* {
      "責務": {"find_similar": "問い合わせ局面に類似度がしきい値以上で似ている事例を選ぶ"},
      "処理": [
        "しきい値が有限かつ0以上1以下か検査する",
        "問い合わせ特徴を検査し、事例がある場合は長さを合わせる",
        "各事例とのコサイン類似度を求め、しきい値以上のものを選ぶ",
        "類似度の高い順、同点は記録順で並べる"
      ],
      "引数": {
        "query": "問い合わせ局面の特徴ベクトル",
        "threshold": "類似とみなす下限（以上で採用）"
      },
      "戻り値": {"similar": "類似度の高い順に並べた、似た事例の一覧"},
      "副作用": {},
      "エラー": {
        "invalid_argument": "しきい値が範囲外または非有限、問い合わせが不正、または長さが事例と違う場合"
      },
      "補足": ["事例が無い場合は空の一覧を返す（問い合わせの検査は行う）"]
    } */
    std::vector<SimilarCase> find_similar(std::span<const double> query,
                                          double threshold = kDefaultSimilarityThreshold) const;

    /* {
      "責務": {"avoided_moves": "似た事例で件数が最小件数以上の手を、件数の多い順に集計する"},
      "処理": [
        "find_similar で似た事例を選ぶ",
        "似た事例の件数を避ける手ごとに合計する",
        "合計が最小件数以上の手を、件数の多い順、同数は手の識別子の辞書順で並べる"
      ],
      "引数": {
        "query": "問い合わせ局面の特徴ベクトル",
        "threshold": "類似とみなす下限",
        "min_count": "避ける手として採用する最小件数（1以上）"
      },
      "戻り値": {"moves": "避けるべき手の一覧（件数の多い順）"},
      "副作用": {},
      "エラー": {
        "invalid_argument": "find_similar の条件に加え、最小件数が0の場合"
      }
    } */
    std::vector<AvoidedMove> avoided_moves(std::span<const double> query,
                                           double threshold = kDefaultSimilarityThreshold,
                                           std::size_t min_count = kDefaultMinCount) const;

  private:
    std::vector<FailureCase> cases_;
};

} // namespace kadoka::memory
