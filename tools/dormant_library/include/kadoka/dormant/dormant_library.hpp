#pragma once

#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <set>
#include <vector>

namespace kadoka::dormant {

/*
{
  "責務": { "Sample": "1件の学習例（特徴量・教師値・所属世代）を表す" },
  "フィールド": {
    "features": "特徴量。長さは DormantLibrary の次元と一致する",
    "target": "教師値（有限な実数）",
    "generation": "この例を集めた世代番号（1以上）"
  },
  "補足": ["値として扱い、所有権は持たない"]
}
*/
struct Sample {
    std::vector<double> features;
    double target = 0.0;
    std::uint32_t generation = 0;
};

/*
{
  "責務": { "ReplayReservoir": "1世代ぶんの再生用標本を、Algorithm R による一様抽出で容量内に保つ" },
  "処理": [
    "容量未満の間は全例を保持する",
    "容量に達した後は n 件目の例を確率 capacity/n で保持し、一様に選んだ枠と置き換える",
    "乱数は splitmix64 を使い、同じ seed と同じ入力順なら同じ標本を残す"
  ],
  "フィールド": {
    "capacity_": "保持する最大件数（1以上）",
    "seen_": "offer された件数の総数",
    "samples_": "保持中の標本",
    "state_": "splitmix64 の内部状態"
  },
  "補足": ["乱数は標準ライブラリの分布を使わず、処理系によらず同じ結果になるようにする"]
}
*/
class ReplayReservoir {
  public:
    /*
    {
      "責務": { "ReplayReservoir": "容量と乱数 seed を受けて空の標本庫を作る" },
      "引数": {
        "capacity": "保持する最大件数。0 は不可",
        "seed": "乱数の種"
      },
      "エラー": { "std::invalid_argument": "capacity が 0 の場合" }
    }
    */
    ReplayReservoir(std::size_t capacity, std::uint64_t seed);

    /*
    {
      "責務": { "offer": "1件の学習例を標本庫へ入れるかを一様抽出で決める" },
      "処理": [
        "保持件数が容量未満なら末尾へ追加する",
        "そうでなければ一様乱数 j を 0 以上 seen 未満で引き、j が容量未満なら枠 j を置き換える"
      ],
      "引数": { "sample": "入れる学習例。特徴量は有限値であること" },
      "副作用": { "状態": "seen と標本庫と乱数の内部状態を更新する" }
    }
    */
    void offer(const Sample& sample);

    /*
    {
      "責務": { "samples": "保持中の標本を読み取り専用で返す" },
      "戻り値": { "samples": "保持中の標本の参照。offer で無効になる" }
    }
    */
    [[nodiscard]] const std::vector<Sample>& samples() const noexcept;

    /*
    {
      "責務": { "seen": "offer された件数の総数を返す" },
      "戻り値": { "seen": "offer 件数。容量を超えることがある" }
    }
    */
    [[nodiscard]] std::size_t seen() const noexcept;

    /*
    {
      "責務": { "capacity": "保持できる最大件数を返す" },
      "戻り値": { "capacity": "容量" }
    }
    */
    [[nodiscard]] std::size_t capacity() const noexcept;

  private:
    std::size_t capacity_;
    std::size_t seen_ = 0;
    std::vector<Sample> samples_;
    std::uint64_t state_;
};

/*
{
  "責務": { "DormantConfig": "冬眠する図書館 v1 の学習の既定値を保持する（値の根拠は設計書 DORMANT_LIBRARY_CL_V1 の「既定値」）" },
  "フィールド": {
    "dimension": "特徴量の次元。1以上",
    "replay_capacity_per_generation": "世代ごとの再生標本の容量。既定 256",
    "replay_batch_size": "新しい1例ごとに混ぜる再生標本の件数。既定 8",
    "learning_rate": "確率的勾配降下の学習率。既定 0.01",
    "distill_weight": "蒸留項の重み λ。0 なら蒸留なし。既定 0.5",
    "epochs": "新世代データの走査回数。既定 5",
    "seed": "再生標本の乱数の種。既定 1"
  },
  "補足": ["設定と一緒に記録すれば、同じ設定と入力から同じ重みが再現する"]
}
*/
struct DormantConfig {
    std::size_t dimension = 1;
    std::size_t replay_capacity_per_generation = 256; // 既定値（#557）
    std::size_t replay_batch_size = 8;                // 既定値（#557）
    double learning_rate = 0.01;                      // 既定値（#557）
    double distill_weight = 0.5;                      // 既定値（#557）
    std::size_t epochs = 5;                           // 既定値（#557）
    std::uint64_t seed = 1;                           // 既定値（#557）
};

/*
{
  "責務": { "TrainControl": "学習の時間制限と取り消しの指定を表す（#557 の時間・取消の共通要件。Engine 側の時間制御は別の残件）" },
  "フィールド": {
    "deadline": "この時刻以降は新しい例を始めない。未指定なら時間制限なし",
    "cancel": "true になったら新しい例を始めない。null なら取り消しなし。値の所有は持たない"
  },
  "補足": ["既定値は時間制限・取り消しのどちらも無効で、学習は最後まで走る（#557）"]
}
*/
struct TrainControl {
    std::optional<std::chrono::steady_clock::time_point> deadline;
    const std::atomic<bool>* cancel = nullptr;
};

/*
{
  "責務": { "TrainResult": "train_generation の結果（完了したか、何例ぶん更新したか）を表す（#557）" },
  "フィールド": {
    "examples_processed": "更新に使った例の数。epoch ごとの例を数え、再生標本は含めない",
    "completed": "全 epoch を終えたら true。時間切れや取り消しで途中で止まったら false"
  },
  "補足": ["途中で止まった場合、標本庫へは何も入れない。同じ例で再度呼べば最初から学習し直す（#557）"]
}
*/
struct TrainResult {
    std::size_t examples_processed = 0;
    bool completed = false;
};

/*
{
  "責務": { "DormantLibrary": "世代ごとに重みの一部を所有させ、凍結した世代を再生と蒸留で守りながら新世代を学習する線形モデル" },
  "処理": [
    "begin_generation で未所有の重みを指定数だけ新世代へ割り当て、直前の重みを蒸留の教師として保存する",
    "train_generation で新例ごとに、新例の二乗誤差と再生標本への誤差・蒸留項の勾配で更新する",
    "end_generation で新世代を凍結し、以後その所有重みは更新しない",
    "凍結世代の標本庫は再生に使い続ける"
  ],
  "フィールド": {
    "config_": "学習の既定値",
    "weights_": "次元ぶんの重みと末尾の切片",
    "owner_": "各パラメータの所有世代。0 は未所有（共有）",
    "teacher_": "begin_generation 時点の重みの写し（蒸留の教師）",
    "current_": "学習中の世代。0 は学習中でない",
    "frozen_": "凍結済みの世代番号の一覧",
    "reservoirs_": "世代ごとの再生標本庫",
    "replay_cursor_": "再生標本を巡回する位置"
  },
  "補足": [
    "予測は線形（重み・特徴量の内積と切片）で、対局中は呼び出し側が重みを更新しない限り変わらない",
    "凍結した世代の重みは、以後どの世代の学習でも変化しない"
  ]
}
*/
class DormantLibrary {
  public:
    /*
    {
      "責務": { "DormantLibrary": "設定を検証して空のライブラリを作る" },
      "引数": { "config": "学習の既定値。dimension などは 1 以上であること" },
      "エラー": { "std::invalid_argument": "次元・容量・バッチ・学習率・λ・epochs が範囲外、または有限でない場合" }
    }
    */
    explicit DormantLibrary(DormantConfig config);

    /*
    {
      "責務": { "predict": "特徴量から線形予測値を返す" },
      "処理": ["重みと特徴量の内積に切片を加える"],
      "引数": { "features": "特徴量。長さは次元と一致し、有限値であること" },
      "戻り値": { "value": "予測値" },
      "エラー": { "std::invalid_argument": "長さが次元と違う、または有限でない場合" }
    }
    */
    [[nodiscard]] double predict(const std::vector<double>& features) const;

    /*
    {
      "責務": { "begin_generation": "新世代を開始し、未所有の重みを指定数だけ割り当てる" },
      "処理": [
        "世代番号が 1 以上で、直前に開始した世代より大きく、凍結済みでないことを確かめる",
        "学習中の世代が無いことを確かめる",
        "未所有の重みを添字の小さい順に claim_count 個選んで新世代の所有にする",
        "現在の重みを教師として保存し、新世代の標本庫を作る"
      ],
      "引数": {
        "generation": "新世代の番号",
        "claim_count": "割り当てる重みの数。切片を除く未所有の重みの数以下であること"
      },
      "副作用": { "状態": "所有・教師・学習中の世代・標本庫を更新する" },
      "エラー": {
        "std::invalid_argument": "番号が不正、学習中の世代がある、または割り当て数が未所有数を超える場合",
        "std::length_error / std::bad_alloc": "標本庫などの確保に失敗した場合。例外を投げても状態は変わらない（#557）"
      }
    }
    */
    void begin_generation(std::uint32_t generation, std::size_t claim_count);

    /*
    {
      "責務": { "train_generation": "学習中の世代のデータを使って重みを更新する。時間制限・取り消しに従って途中で止まれる（#557）" },
      "処理": [
        "各 epochs について、データを先頭から順に走査する",
        "例を始める前に、取り消しフラグと時間制限を確かめ、満たされていれば途中で止めて completed=false を返す（#557）",
        "各例は新例の二乗誤差の勾配で更新し、続けて再生標本 replay_batch_size 件を巡回して取り出し、教師値への誤差と教師への蒸留項の勾配で更新する",
        "全 epoch を終えたら、各例を一度だけ標本庫へ入れて completed=true を返す",
        "更新できるのは未所有の重みと学習中の世代が所有する重みだけ"
      ],
      "引数": {
        "data": "学習中の世代の学習例。generation は学習中の世代と一致すること",
        "control": "時間制限と取り消しの指定。省略時は両方無効（#557）"
      },
      "戻り値": { "result": "更新した例の数と、完了したかどうか（#557）" },
      "副作用": { "状態": "重み・標本庫・巡回位置を更新する。途中で止めた場合、止めるまでに更新した重みは残り、標本庫は変わらない（#557）" },
      "エラー": { "std::invalid_argument": "学習中の世代が無い、例の世代や次元が不正、または値が有限でない場合" },
      "補足": ["途中で止めた世代は学習中のまま残る。続けて学習するか end_generation で凍結する（#557）"]
    }
    */
    TrainResult train_generation(const std::vector<Sample>& data, const TrainControl& control = {});

    /*
    {
      "責務": { "end_generation": "学習中の世代を凍結し、以後その所有重みを更新しないようにする" },
      "処理": [
        "学習中の世代を凍結一覧へ加える",
        "学習中の世代を無しに戻し、教師の写しを捨てる"
      ],
      "副作用": { "状態": "凍結一覧・学習中の世代・教師を更新する" },
      "エラー": { "std::invalid_argument": "学習中の世代が無い場合" }
    }
    */
    void end_generation();

    /*
    {
      "責務": { "mse": "学習例に対する平均二乗誤差を返す（旧世代 holdout の忘却量の測定に使う）" },
      "処理": ["各例の予測と教師値の差の二乗を平均する"],
      "引数": { "data": "評価する学習例。空は不可" },
      "戻り値": { "mse": "平均二乗誤差（0 以上）" },
      "副作用": { "状態": "なし" },
      "エラー": { "std::invalid_argument": "データが空、または次元・値が不正な場合" }
    }
    */
    [[nodiscard]] double mse(const std::vector<Sample>& data) const;

    /*
    {
      "責務": { "owner": "パラメータの所有世代を返す" },
      "引数": { "index": "パラメータ添字。次元と同じ添字は切片" },
      "戻り値": { "generation": "所有世代。0 は未所有" },
      "エラー": { "std::out_of_range": "添字が範囲外の場合" }
    }
    */
    [[nodiscard]] std::uint32_t owner(std::size_t index) const;

    /*
    {
      "責務": { "weights": "現在の重み（末尾が切片）の写しを返す" },
      "戻り値": { "weights": "重みの写し" }
    }
    */
    [[nodiscard]] std::vector<double> weights() const;

    /*
    {
      "責務": { "replay_size": "全世代の再生標本の保持件数の合計を返す" },
      "戻り値": { "size": "保持件数の合計" }
    }
    */
    [[nodiscard]] std::size_t replay_size() const noexcept;

    /*
    {
      "責務": { "model_version": "設定と学習の状態から決定的な版番号を返す（#557 の設定とモデル版の共通要件）" },
      "処理": [
        "設定の各値、重み、所有世代、教師、学習中・凍結の世代、再生の巡回位置、各世代の標本庫の内容を FNV-1a の 64 bit ハッシュへ順に混ぜる",
        "double は IEEE 754 のビット表現で混ぜるため、同じ状態なら同じ版番号になる"
      ],
      "戻り値": { "version": "版番号。学習や世代の開始・凍結で状態が変われば変わる" },
      "副作用": { "状態": "なし" },
      "補足": [
        "乱数（splitmix64）の内部状態は公開していないため版番号に含めない。同じ設定と同じ入力順なら乱数も同じ状態になる（#557）",
        "版番号は保存や比較のための識別子で、暗号学的な安全性は持たない（#557）"
      ]
    }
    */
    [[nodiscard]] std::uint64_t model_version() const;

  private:
    DormantConfig config_;
    std::vector<double> weights_;
    std::vector<std::uint32_t> owner_;
    std::vector<double> teacher_;
    std::uint32_t current_ = 0;
    std::uint32_t last_begun_ = 0;
    std::vector<std::uint32_t> frozen_;
    std::vector<ReplayReservoir> reservoirs_;
    std::size_t replay_cursor_ = 0;
};

/*
{
  "責務": { "forgetting_amount": "学習前後の旧世代 holdout の平均二乗誤差から忘却量を求める" },
  "処理": ["学習後から学習前を引く。正なら忘却、負なら改善を表す"],
  "引数": {
    "before_mse": "学習前の旧世代 holdout の平均二乗誤差",
    "after_mse": "学習後の旧世代 holdout の平均二乗誤差"
  },
  "戻り値": { "amount": "忘却量（after - before）" },
  "エラー": { "std::invalid_argument": "どちらかが有限でない、または負の場合" }
}
*/
[[nodiscard]] double forgetting_amount(double before_mse, double after_mse);

/*
{
  "責務": { "Ablation": "固有手法を1つ外した除去実験の種類を表す（#557 の固有手法除去ablation）" },
  "値": {
    "kFull": "全部の手法を使う（既定）",
    "kNoReplay": "再生を使わない（replay_batch_size を 0 にする）",
    "kNoDistill": "蒸留を使わない（distill_weight を 0 にする）"
  },
  "補足": ["parameter isolation の除去は、凍結の扱いを決める仕様が未定のため含めない（仕様不足、#557）"]
}
*/
enum class Ablation {
    kFull,
    kNoReplay,
    kNoDistill,
};

/*
{
  "責務": { "apply_ablation": "既定の設定から、指定した除去実験の設定を作る" },
  "処理": [
    "kFull なら設定をそのまま返す",
    "kNoReplay なら再生バッチを 0 にし、他の設定は変えない",
    "kNoDistill なら蒸留の重みを 0 にし、他の設定は変えない"
  ],
  "引数": {
    "base": "除去前の設定",
    "ablation": "除去する手法の種類"
  },
  "戻り値": { "config": "除去実験に使う設定。DormantLibrary の検証を通る" },
  "副作用": { "状態": "なし" },
  "補足": ["同じ base と同じ入力順で学習すれば、除去した手法だけが異なる比較になる"]
}
*/
[[nodiscard]] DormantConfig apply_ablation(const DormantConfig& base, Ablation ablation);

/*
{
  "責務": { "OpponentRecord": "1件の学習例と、その例を生んだ相手の識別番号を表す（未見相手の holdout 分割に使う。#557）" },
  "フィールド": {
    "sample": "学習例",
    "opponent": "相手の識別番号。学習に使った相手の集合と照合する"
  },
  "補足": ["値として扱い、所有権は持たない"]
}
*/
struct OpponentRecord {
    Sample sample;
    std::uint32_t opponent = 0;
};

/*
{
  "責務": { "UnseenSplit": "未見相手の分割結果を表す（#557）" },
  "フィールド": {
    "seen": "学習に使った相手の例。入力の順序を保つ",
    "unseen": "学習に使わなかった相手の例（未見相手の holdout）。入力の順序を保つ"
  }
}
*/
struct UnseenSplit {
    std::vector<Sample> seen;
    std::vector<Sample> unseen;
};

/*
{
  "責務": { "split_unseen_opponents": "学習に使った相手の集合で学習例を分け、未見相手の holdout を作る（#557 の未見相手の評価）" },
  "処理": [
    "各例の相手が training_opponents に含まれれば seen、含まれなければ unseen へ入れる",
    "入力の順序を保つ",
    "全例の特徴量の長さが先頭の例と一致し、値が有限であることを確かめる"
  ],
  "引数": {
    "records": "相手の識別番号つきの学習例。空は可",
    "training_opponents": "学習に使った相手の識別番号の集合。空なら全例が unseen"
  },
  "戻り値": { "split": "seen と unseen に分けた学習例" },
  "副作用": { "状態": "なし" },
  "エラー": { "std::invalid_argument": "特徴量の長さが揃っていない、または値が有限でない場合" }
}
*/
[[nodiscard]] UnseenSplit split_unseen_opponents(const std::vector<OpponentRecord>& records,
                                                 const std::set<std::uint32_t>& training_opponents);

} // namespace kadoka::dormant
