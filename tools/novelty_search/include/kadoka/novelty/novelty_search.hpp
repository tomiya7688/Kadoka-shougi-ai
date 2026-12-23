#ifndef KADOKA_NOVELTY_NOVELTY_SEARCH_HPP
#define KADOKA_NOVELTY_NOVELTY_SEARCH_HPP

#include <cstddef>
#include <optional>
#include <span>
#include <vector>

namespace kadoka::novelty {

// 振る舞いの特徴ベクトル。次元は全要素で同じでなければならない。振る舞いの抽出（対局評価）は本モジュールの外で行う。
using BehaviorVector = std::vector<double>;

// 近傍数の既定値。Lehman と Stanley（2011）の Novelty Search で用いられる標準値 15 に合わせる。
inline constexpr std::size_t kDefaultNeighborCount = 15;

/*
{
  "責務": {
    "behavior_distance": "2つの振る舞いの特徴ベクトルのユークリッド距離を純粋関数として計算する"
  },
  "処理": [
    "両ベクトルが空でなく次元が一致するか検証する",
    "全要素が有限値か検証する",
    "各次元の差の二乗和の平方根を返す"
  ],
  "引数": {
    "lhs": "比較する一方の特徴ベクトル",
    "rhs": "比較するもう一方の特徴ベクトル"
  },
  "戻り値": {
    "distance": "0以上の距離"
  },
  "副作用": {
    "なし": "入力を変更せず、外部状態を使わない"
  },
  "エラー": {
    "invalid_argument": "どちらかが空、次元が一致しない、または要素が有限でない"
  },
  "補足": [
    "距離は対称で、同一ベクトルの距離は0となる"
  ]
}
*/
[[nodiscard]] double behavior_distance(const BehaviorVector& lhs, const BehaviorVector& rhs);

/*
{
  "責務": {
    "novelty_score": "候補の振る舞いと参照集合の近傍 k 個との平均距離を新規性スコアとして計算する"
  },
  "処理": [
    "近傍数が1以上で参照集合が空でないか検証する",
    "実効近傍数を min(neighbor_count, 参照数) とする",
    "候補と各参照との距離を計算する",
    "距離の小さい順に実効近傍数個を選ぶ",
    "選んだ距離の算術平均を返す"
  ],
  "引数": {
    "candidate": "新規性を測る候補の特徴ベクトル",
    "reference": "比較対象の特徴ベクトル集合。候補自身を含めないこと",
    "neighbor_count": "用いる近傍数。1以上"
  },
  "戻り値": {
    "score": "近傍との平均距離。大きいほど既存の振る舞いと違う"
  },
  "副作用": {
    "なし": "入力を変更せず、外部状態を使わない"
  },
  "エラー": {
    "invalid_argument": "neighbor_count が0、参照集合が空、または次元・有限性の検証に失敗する"
  },
  "補足": [
    "参照数が neighbor_count より少ない場合は、全参照との平均距離になる",
    "参照集合の並び順に依存しない"
  ]
}
*/
[[nodiscard]] double novelty_score(const BehaviorVector& candidate, std::span<const BehaviorVector> reference,
                                   std::size_t neighbor_count = kDefaultNeighborCount);

/*
{
  "責務": {
    "NoveltyOfferResult": "候補をアーカイブへ提示した結果を保持する"
  },
  "フィールド": {
    "added": "候補がアーカイブへ追加されたかどうか",
    "score": "提示時点の新規性スコア。アーカイブが空だった場合は省略される"
  }
}
*/
struct NoveltyOfferResult {
    bool added = false;
    std::optional<double> score;
};

/*
{
  "責務": {
    "NoveltyArchive": "既存の振る舞いを保持し、閾値を超える新規性の候補だけを追加する新規性アーカイブ"
  },
  "処理": [
    "コンストラクタで閾値と近傍数を検証して保持する",
    "候補の新規性スコアをアーカイブ内の全エントリに対して計算する",
    "アーカイブが空なら候補を必ず追加する",
    "スコアが閾値を厳密に超える候補だけを追加する"
  ],
  "フィールド": {
    "threshold": "追加に必要な新規性スコアの下限。有限かつ0以上",
    "neighbor_count": "新規性スコアの近傍数。1以上",
    "entries": "追加済みの振る舞いベクトル。追加順に並ぶ"
  },
  "補足": [
    "アーカイブは Quality-Diversity のアーカイブとは別に保持する想定であり、本クラスは両者を統合しない",
    "保持数の上限と対局による振る舞いの抽出は未実装（依存: 対局評価 / Core）"
  ]
}
*/
class NoveltyArchive {
  public:
    /*
    {
      "責務": {
        "NoveltyArchive::NoveltyArchive": "閾値と近傍数を検証して空のアーカイブを作る"
      },
      "処理": [
        "閾値が有限かつ0以上か検証する",
        "近傍数が1以上か検証する",
        "エントリを空で初期化する"
      ],
      "引数": {
        "threshold": "追加に必要な新規性スコアの下限",
        "neighbor_count": "新規性スコアの近傍数"
      },
      "副作用": {
        "なし": "外部状態を使わない"
      },
      "エラー": {
        "invalid_argument": "閾値が負、非有限、または近傍数が0"
      }
    }
    */
    explicit NoveltyArchive(double threshold, std::size_t neighbor_count = kDefaultNeighborCount);

    /*
    {
      "責務": {
        "NoveltyArchive::score": "候補の新規性スコアを現在のアーカイブに対して計算する"
      },
      "処理": [
        "アーカイブが空なら何も計算せず省略を返す",
        "空でなければ novelty_score で全エントリとの近傍平均距離を計算する"
      ],
      "引数": {
        "candidate": "新規性を測る候補の特徴ベクトル"
      },
      "戻り値": {
        "score": "アーカイブが空なら省略、そうでなければ新規性スコア"
      },
      "副作用": {
        "なし": "アーカイブを変更しない"
      },
      "エラー": {
        "invalid_argument": "候補の次元や有限性がアーカイブと合わない"
      }
    }
    */
    [[nodiscard]] std::optional<double> score(const BehaviorVector& candidate) const;

    /*
    {
      "責務": {
        "NoveltyArchive::offer": "候補をアーカイブへ提示し、閾値を超えた場合だけ追加する"
      },
      "処理": [
        "score で候補の新規性を計算する",
        "アーカイブが空なら追加する",
        "スコアが閾値を厳密に超えるなら追加する",
        "追加有無とスコアを結果として返す"
      ],
      "引数": {
        "candidate": "提示する候補の特徴ベクトル"
      },
      "戻り値": {
        "result": "追加されたかどうかと提示時点のスコア"
      },
      "副作用": {
        "変更": "追加された場合、entries の末尾に候補を追加する"
      },
      "エラー": {
        "invalid_argument": "候補の次元や有限性がアーカイブと合わない"
      },
      "補足": [
        "スコアが閾値と等しい候補は追加しない"
      ]
    }
    */
    NoveltyOfferResult offer(BehaviorVector candidate);

    /*
    {
      "責務": {
        "NoveltyArchive::entries": "追加済みの振る舞いベクトルを追加順に参照する"
      },
      "戻り値": {
        "entries": "追加済みの振る舞いベクトルの一覧"
      },
      "副作用": {
        "なし": "アーカイブを変更しない"
      }
    }
    */
    [[nodiscard]] const std::vector<BehaviorVector>& entries() const noexcept;

  private:
    // 追加に必要な新規性スコアの下限
    double threshold_;
    // 新規性スコアの近傍数
    std::size_t neighbor_count_;
    // 追加済みの振る舞いベクトル
    std::vector<BehaviorVector> entries_;
};

} // namespace kadoka::novelty

#endif // KADOKA_NOVELTY_NOVELTY_SEARCH_HPP
