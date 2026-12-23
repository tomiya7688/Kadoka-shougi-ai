#pragma once

/* {
  "責務": "Deep CFR / Neural Regret Approximation（#230）の純粋部分を提供する。regret matching、後悔の累積、重み付き平均戦略、reservoir サンプリングを式どおりに計算し、学習器とゲーム環境へ接続する口（インターフェース）を定義する",
  "依存": ["標準ライブラリのみ"],
  "補足": "Mahjong 環境と NN 学習器の実装は main に無いため、ここでは口と仕様だけを定義する。学習の実行と環境接続は未実装（#230）"
} */

#include <cstddef>
#include <cstdint>
#include <random>
#include <span>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace kadoka::deep_cfr {

/* {
  "責務": "InfoSetAccumulator: 1つの情報集合について、行動ごとの累積後悔と累積の重み付き戦略を保持する（tabular CFR と同じ量を持つ）",
  "フィールド": {
    "regret_sum": "行動ごとの累積後悔 R(a)。初期値は0",
    "strategy_sum": "行動ごとの重み付き戦略の累積 S(a)。初期値は0"
  },
  "処理": ["1: 行動数の長さで両方を0初期化する"],
  "副作用": "なし",
  "補足": "値の更新は add_regret と add_strategy の関数だけで行う"
} */
struct InfoSetAccumulator {
    std::vector<double> regret_sum;
    std::vector<double> strategy_sum;

    /* {
      "責務": "行動数を指定して累積量を0で初期化する",
      "処理": ["1: regret_sum と strategy_sum を action_count 個の0にする"],
      "引数": {"action_count": "行動数（1以上）"},
      "戻り値": "なし",
      "副作用": "なし",
      "エラー": "action_count が0なら std::invalid_argument"
    } */
    explicit InfoSetAccumulator(std::size_t action_count);
};

/* {
  "責務": "regret_matching: 累積後悔から現在の戦略を作る。正の後悔に比例し、正の後悔が無ければ一様にする",
  "処理": [
    "1: 入力が空、または有限でない値を含むなら例外",
    "2: 各行動の max(R(a), 0) を集める",
    "3: 合計が0より大きければ合計で割る。0なら一様分布 1/n にする"
  ],
  "引数": {"regrets": "行動ごとの累積後悔"},
  "戻り値": "行動ごとの確率（合計1）",
  "副作用": "なし",
  "エラー": "空、または NaN・無限大を含むなら std::invalid_argument"
} */
std::vector<double> regret_matching(std::span<const double> regrets);

/* {
  "責務": "add_regret: 1つの局面の行動価値から、行動ごとの瞬間後悔を累積する（counterfactual regret の式）",
  "処理": [
    "1: 行動数と値の数が一致しなければ例外。reach が0未満または有限でなければ例外",
    "2: 各行動 a について R(a) += reach * (v(a) - v_node) を加える"
  ],
  "引数": {
    "acc": "累積先の情報集合",
    "action_values": "行動ごとの価値 v(a)（手番側の視点）",
    "node_value": "現在の戦略で得た局面の価値 v_node = sum_a sigma(a) v(a)",
    "reach": "相手と偶然の到達確率の積（counterfactual reach）。0以上"
  },
  "戻り値": "なし",
  "副作用": "acc.regret_sum を書き換える",
  "エラー": "サイズ不一致・負の reach・非有限値なら std::invalid_argument"
} */
void add_regret(InfoSetAccumulator& acc, std::span<const double> action_values, double node_value, double reach);

/* {
  "責務": "add_strategy: 現在の戦略を重み付きで平均戦略の累積に加える（linear averaging の式 S(a) += w * sigma(a)）",
  "処理": [
    "1: 戦略の長さが一致しなければ例外。weight が0未満または有限でなければ例外",
    "2: 各行動について S(a) += weight * sigma(a) を加える"
  ],
  "引数": {
    "acc": "累積先の情報集合",
    "strategy": "現在の戦略 sigma（確率）",
    "weight": "反復の重み（linear averaging なら反復番号 t）。0以上"
  },
  "戻り値": "なし",
  "副作用": "acc.strategy_sum を書き換える",
  "エラー": "サイズ不一致・負の weight・非有限値なら std::invalid_argument"
} */
void add_strategy(InfoSetAccumulator& acc, std::span<const double> strategy, double weight);

/* {
  "責務": "average_strategy: 重み付き平均戦略を確率に正規化する（収束先は均衡戦略）",
  "処理": [
    "1: strategy_sum を合計で割る",
    "2: 合計が0なら一様分布にする"
  ],
  "引数": {"acc": "情報集合の累積量"},
  "戻り値": "行動ごとの平均戦略（合計1）",
  "副作用": "なし",
  "エラー": "なし"
} */
std::vector<double> average_strategy(const InfoSetAccumulator& acc);

/* {
  "責務": "expected_value: 戦略と行動価値から局面の価値 sum_a sigma(a) v(a) を求める",
  "処理": ["1: サイズが一致しなければ例外", "2: 積の和を返す"],
  "引数": {"strategy": "行動ごとの確率", "action_values": "行動ごとの価値"},
  "戻り値": "期待価値",
  "副作用": "なし",
  "エラー": "サイズ不一致なら std::invalid_argument"
} */
double expected_value(std::span<const double> strategy, std::span<const double> action_values);

/* {
  "責務": "linear_iteration_weight: linear averaging に使う反復の重み t を返す（Deep CFR の戦略学習で反復 t の重みを t とする）",
  "処理": ["1: iteration が1未満なら例外", "2: iteration を double にして返す"],
  "引数": {"iteration": "1から始まる反復番号"},
  "戻り値": "重み（反復番号と同じ値）",
  "副作用": "なし",
  "エラー": "iteration が1未満なら std::invalid_argument"
} */
double linear_iteration_weight(std::int64_t iteration);

/* {
  "責務": "ReservoirSampler: 無限に流れてくる学習サンプルから、固定容量の一様な無作為部分集合を保持する（Algorithm R）。Deep CFR の advantage / strategy メモリに使う",
  "フィールド": {
    "capacity_": "保持できる最大件数（1以上）",
    "seen_": "これまでに追加された件数",
    "items_": "保持中の要素",
    "rng_": "乱数生成器（seed で再現できる）"
  },
  "処理": [
    "1: 件数が容量未満なら末尾に追加する",
    "2: 満杯なら [0, seen-1] から一様に j を選び、j < 容量のとき items[j] を置き換える"
  ],
  "補足": "同じ seed と同じ入力順なら、保持内容は同じになる"
} */
template <typename T> class ReservoirSampler {
  public:
    /* {
      "責務": "容量と乱数seedを指定して空のサンプラーを作る",
      "処理": ["1: capacity が0なら例外", "2: 保持件数と seen を0にする", "3: seed で乱数生成器を初期化する"],
      "引数": {"capacity": "保持できる最大件数（1以上）", "seed": "乱数seed"},
      "戻り値": "なし",
      "副作用": "なし",
      "エラー": "capacity が0なら std::invalid_argument"
    } */
    ReservoirSampler(std::size_t capacity, std::uint64_t seed) : capacity_(capacity), rng_(seed) {
        if (capacity_ == 0)
            throw std::invalid_argument("ReservoirSampler: capacity は1以上が必要です");
        items_.reserve(capacity_);
    }

    /* {
      "責務": "add: 1件の要素を、reservoir の規則に従って保持するか捨てるかを決めて加える",
      "処理": [
        "1: seen を1増やす",
        "2: 件数が容量未満なら末尾に追加する",
        "3: 満杯なら [0, seen-1] から j を選び、j < 容量なら items[j] を置き換える"
      ],
      "引数": {"item": "追加する要素"},
      "戻り値": "なし",
      "副作用": "保持内容と乱数生成器の状態を変える",
      "エラー": "なし"
    } */
    void add(T item) {
        ++seen_;
        if (items_.size() < capacity_) {
            items_.push_back(std::move(item));
            return;
        }
        std::uniform_int_distribution<std::uint64_t> dist(0, seen_ - 1);
        const std::uint64_t j = dist(rng_);
        if (j < capacity_)
            items_[static_cast<std::size_t>(j)] = std::move(item);
    }

    /* {
      "責務": "size: 現在保持している件数を返す",
      "処理": ["1: 保持中の件数を返す"],
      "引数": {},
      "戻り値": "保持件数（容量以下）",
      "副作用": "なし",
      "エラー": "なし"
    } */
    std::size_t size() const {
        return items_.size();
    }

    /* {
      "責務": "seen: これまでに追加された総件数を返す",
      "処理": ["1: 追加された総件数を返す"],
      "引数": {},
      "戻り値": "追加された総件数",
      "副作用": "なし",
      "エラー": "なし"
    } */
    std::uint64_t seen() const {
        return seen_;
    }

    /* {
      "責務": "items: 保持中の要素の一覧を返す",
      "処理": ["1: 保持中の要素への参照を返す"],
      "引数": {},
      "戻り値": "保持中の要素（順序は保証しない）",
      "副作用": "なし",
      "エラー": "なし"
    } */
    const std::vector<T>& items() const {
        return items_;
    }

  private:
    std::size_t capacity_;
    std::uint64_t seen_ = 0;
    std::vector<T> items_;
    std::mt19937_64 rng_;
};

/* {
  "責務": "TrainingSample: 学習器へ渡す1件の教師データ（情報集合の特徴、目標値、反復の重み）を表す",
  "フィールド": {
    "features": "ゲーム接続側が作る特徴ベクトル（長さは DeepCfrGameAdapter::feature_size）",
    "target": "目標値。advantage なら行動ごとの瞬間後悔、strategy なら行動ごとの戦略",
    "weight": "反復の重み（linear averaging なら反復番号 t）。0以上"
  },
  "処理": ["1: 値を保持するだけで計算はしない"],
  "副作用": "なし",
  "補足": "目標値の長さは DeepCfrGameAdapter::action_count と一致させる"
} */
struct TrainingSample {
    std::vector<float> features;
    std::vector<double> target;
    double weight = 1.0;
};

/* {
  "責務": "AdvantageModel: 後悔（advantage）または戦略を近似するNNの口。学習器の実装（#230 の学習の実行）はここに接続する",
  "処理": ["1: 予測と学習の2つの操作を定義する（実装は派生クラスが持つ）"],
  "引数": {},
  "戻り値": {},
  "副作用": "train は派生クラスの重みを書き換える",
  "エラー": "派生クラスが定める",
  "補足": "未実装。学習器（NN バックエンド）が main に無いため、この口だけを置く"
} */
class AdvantageModel {
  public:
    virtual ~AdvantageModel() = default;

    /* {
      "責務": "predict: 特徴ベクトルから行動ごとの値を予測する",
      "処理": ["1: 派生クラスが定める"],
      "引数": {"features": "特徴ベクトル"},
      "戻り値": "行動ごとの予測値（長さは action_count）",
      "副作用": "なし（派生クラスの定義に従う）",
      "エラー": "派生クラスが定める"
    } */
    virtual std::vector<double> predict(std::span<const float> features) const = 0;

    /* {
      "責務": "train: 教師データの一括で重みを更新する",
      "処理": ["1: 派生クラスが定める"],
      "引数": {"batch": "教師データの一覧（reservoir から取り出す）"},
      "戻り値": "なし",
      "副作用": "モデルの重みを書き換える",
      "エラー": "派生クラスが定める"
    } */
    virtual void train(std::span<const TrainingSample> batch) = 0;
};

/* {
  "責務": "DeepCfrGameAdapter: ゲーム環境（Mahjong の情報集合）を Deep CFR から使える形にする口。特徴化と行動数を与える",
  "処理": ["1: 特徴の長さ、行動数、情報集合の特徴化を定義する（実装は派生クラスが持つ）"],
  "引数": {},
  "戻り値": {},
  "副作用": "なし",
  "エラー": "派生クラスが定める",
  "補足": "未実装。Mahjong 環境が main に無いため、この口だけを置く（#230）。情報集合のキーは環境側が決める不透明な文字列"
} */
class DeepCfrGameAdapter {
  public:
    virtual ~DeepCfrGameAdapter() = default;

    /* {
      "責務": "feature_size: 特徴ベクトルの長さを返す",
      "処理": ["1: 派生クラスが定める"],
      "引数": {},
      "戻り値": "特徴ベクトルの長さ（1以上）",
      "副作用": "なし",
      "エラー": "派生クラスが定める"
    } */
    virtual std::size_t feature_size() const = 0;

    /* {
      "責務": "action_count: 出力の行動数（行動ごとの後悔・戦略の長さ）を返す",
      "処理": ["1: 派生クラスが定める"],
      "引数": {},
      "戻り値": "行動数（1以上）",
      "副作用": "なし",
      "エラー": "派生クラスが定める"
    } */
    virtual std::size_t action_count() const = 0;

    /* {
      "責務": "encode_info_set: 情報集合のキーから特徴ベクトルを作る",
      "処理": ["1: 派生クラスが定める（公開情報と自分の私的情報だけから作る）"],
      "引数": {"info_set_key": "環境が定める情報集合の識別子"},
      "戻り値": "特徴ベクトル（長さは feature_size）",
      "副作用": "なし",
      "エラー": "派生クラスが定める"
    } */
    virtual std::vector<float> encode_info_set(const std::string& info_set_key) const = 0;
};

} /* namespace kadoka::deep_cfr */
