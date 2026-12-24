#pragma once

#include <cstddef>
#include <cstdint>
#include <map>
#include <random>
#include <string>
#include <vector>

namespace kadoka::nfsp {

/*
{
  "責務": { "Policy": "NFSPの1エピソードで使う行動方策の種類を表す" },
  "補足": ["best_response は強化学習で学んだ応答方策", "average は教師あり学習で得た平均戦略"]
}
*/
enum class Policy {
    best_response,
    average,
};

/*
{
  "責務": { "NfspConfig": "NFSP agent の設定と再現用の乱数の種を保持する" },
  "フィールド": {
    "action_count": "行動の総数（1以上）",
    "reservoir_capacity": "平均戦略の教師データを保持する容量（1以上）",
    "anticipatory_eta": "best_response を選ぶ確率 eta（0以上1以下）",
    "learning_rate": "Q学習の学習率（0より大きく1以下）",
    "discount": "割引率（0以上1以下）",
    "epsilon": "best_response の探索率（0以上1以下）",
    "seed": "乱数の種"
  },
  "補足": ["eta=0.1 は NFSP の論文での既定値に合わせた値", "eta は best_response の確率であり、平均戦略の確率ではない"]
}
*/
struct NfspConfig {
    std::size_t action_count = 0;
    std::size_t reservoir_capacity = 0;
    double anticipatory_eta = 0.1;
    double learning_rate = 0.1;
    double discount = 1.0;
    double epsilon = 0.1;
    std::uint64_t seed = 0;
};

/*
{
  "責務": { "Transition": "強化学習の1遷移（状態・行動・報酬・次状態）を保持する" },
  "フィールド": {
    "state_key": "手番から見た局面の識別子（情報集合の識別子）",
    "legal_actions": "状態で合法な行動の一覧（空不可）",
    "action": "選んだ行動（legal_actions に含まれること）",
    "reward": "得た報酬（有限値）",
    "terminal": "次状態が終端なら true",
    "next_state_key": "次状態の識別子（終端では空でよい）",
    "next_legal_actions": "次状態の合法行動（終端では空でよい、非終端では空不可）"
  }
}
*/
struct Transition {
    std::string state_key;
    std::vector<std::size_t> legal_actions;
    std::size_t action = 0;
    double reward = 0.0;
    bool terminal = false;
    std::string next_state_key;
    std::vector<std::size_t> next_legal_actions;
};

/*
{
  "責務": { "SupervisedSample": "平均戦略の教師データ1件（局面・合法行動・実際に選んだ行動）を保持する" },
  "フィールド": {
    "state_key": "局面の識別子",
    "legal_actions": "その局面の合法行動",
    "action": "best_response 側で実際に選んだ行動"
  }
}
*/
struct SupervisedSample {
    std::string state_key;
    std::vector<std::size_t> legal_actions;
    std::size_t action = 0;
};

/*
{
  "責務": { "ReservoirBuffer": "教師データを固定容量で一様に保持する reservoir sampling のバッファ" },
  "フィールド": {
    "capacity_": "保持できる最大件数",
    "seen_": "これまでに押し込んだ件数の総数",
    "samples_": "保持している教師データ"
  },
  "処理": ["容量未満なら追加する", "容量以上なら確率 capacity/seen で既存の1件と入れ替える"],
  "補足": ["全件を同じ確率で保持するため、古い件数に偏らない"]
}
*/
class ReservoirBuffer {
  public:
    /*
    {
      "責務": { "ReservoirBuffer": "容量を指定して空のバッファを作る" },
      "引数": { "capacity": "保持できる最大件数（1以上）" },
      "エラー": { "invalid_argument": "容量が0の場合" }
    }
    */
    explicit ReservoirBuffer(std::size_t capacity);

    /*
    {
      "責務": { "push": "教師データ1件を reservoir sampling の規則で押し込む" },
      "処理": ["seen を1増やす", "容量未満なら末尾に追加する", "容量以上なら一様な j を引き、j が容量未満のときだけ置き換える"],
      "引数": { "sample": "押し込む教師データ", "rng": "乱数生成器" },
      "戻り値": { "stored": "保持されたら true" },
      "副作用": { "samples_": "保持内容が変わることがある", "seen_": "1増える" }
    }
    */
    bool push(const SupervisedSample& sample, std::mt19937_64& rng);

    /*
    {
      "責務": { "samples": "保持している教師データを返す" },
      "戻り値": { "samples": "保持中の教師データ（追加順ではなく保持位置の順）" }
    }
    */
    const std::vector<SupervisedSample>& samples() const;

    /*
    {
      "責務": { "seen": "これまでに押し込んだ件数の総数を返す" },
      "戻り値": { "seen": "押し込んだ総数" }
    }
    */
    std::uint64_t seen() const;

  private:
    std::size_t capacity_;
    std::uint64_t seen_ = 0;
    std::vector<SupervisedSample> samples_;
};

/*
{
  "責務": { "BestResponseLearner": "Q学習による応答方策（強化学習側）を表形式で持つ" },
  "フィールド": {
    "action_count_": "行動の総数",
    "learning_rate_": "学習率",
    "discount_": "割引率",
    "epsilon_": "探索率",
    "q_": "局面ごとの行動価値（未学習の値は 0）"
  },
  "処理": ["epsilon-greedy で合法行動から選ぶ", "遷移ごとに Q(s,a) を TD 目標へ近づける"]
}
*/
class BestResponseLearner {
  public:
    /*
    {
      "責務": { "BestResponseLearner": "設定から応答方策の学習器を作る" },
      "引数": { "config": "NFSP の設定（検証済みであること）" },
      "エラー": { "invalid_argument": "設定が範囲外の場合" }
    }
    */
    explicit BestResponseLearner(const NfspConfig& config);

    /*
    {
      "責務": { "select_action": "合法行動から epsilon-greedy で1つ選ぶ" },
      "処理": ["合法行動が空なら例外", "確率 epsilon で合法行動を一様に選ぶ", "それ以外は Q が最大の合法行動を選ぶ（同点は先に現れた行動）"],
      "引数": { "state_key": "局面の識別子", "legal_actions": "合法行動の一覧", "rng": "乱数生成器" },
      "戻り値": { "action": "選んだ行動" },
      "エラー": { "invalid_argument": "合法行動が空、または範囲外の行動がある場合" }
    }
    */
    std::size_t select_action(const std::string& state_key, const std::vector<std::size_t>& legal_actions,
                              std::mt19937_64& rng) const;

    /*
    {
      "責務": { "learn": "1遷移で Q(s,a) を TD 目標へ近づける" },
      "処理": ["終端なら目標は報酬のみ", "非終端なら次状態の合法行動の Q の最大値を割引して加える", "学習率で更新する"],
      "引数": { "transition": "学習する遷移" },
      "副作用": { "q_": "Q(s,a) を更新する" },
      "エラー": { "invalid_argument": "遷移の値が不正な場合（行動が合法でない、報酬が有限でない、非終端で次の合法行動が空など）" }
    }
    */
    void learn(const Transition& transition);

    /*
    {
      "責務": { "q_value": "局面と行動の Q 値を返す（未学習は 0）" },
      "引数": { "state_key": "局面の識別子", "action": "行動" },
      "戻り値": { "value": "Q 値" }
    }
    */
    double q_value(const std::string& state_key, std::size_t action) const;

  private:
    std::size_t action_count_;
    double learning_rate_;
    double discount_;
    double epsilon_;
    std::map<std::string, std::vector<double>> q_;
};

/*
{
  "責務": { "AveragePolicy": "教師データの頻度から平均戦略（教師あり学習側）を表形式で持つ" },
  "フィールド": { "action_count_": "行動の総数", "counts_": "局面ごとの行動の出現数（教師データの件数）" },
  "処理": ["教師データの件数から各局面の行動確率を求める", "合法行動に限って正規化する", "件数が無い局面は合法行動の一様分布にする"]
}
*/
class AveragePolicy {
  public:
    /*
    {
      "責務": { "AveragePolicy": "行動総数を指定して空の平均戦略を作る" },
      "引数": { "action_count": "行動の総数（1以上）" },
      "エラー": { "invalid_argument": "行動の総数が0の場合" }
    }
    */
    explicit AveragePolicy(std::size_t action_count);

    /*
    {
      "責務": { "train": "教師データを交差エントロピーの意味で当てはめ、学習前の平均損失を返す" },
      "処理": ["出現数を教師データから作り直す", "作り直した確率で各サンプルの負の対数尤度を平均する"],
      "引数": { "samples": "教師データ（空でもよい）" },
      "戻り値": { "mean_nll": "作り直した平均戦略での教師データの平均負の対数尤度（教師データが空なら 0）" },
      "副作用": { "counts_": "教師データから作り直す" },
      "エラー": { "invalid_argument": "教師データの行動が合法でない、または範囲外の場合" }
    }
    */
    double train(const std::vector<SupervisedSample>& samples);

    /*
    {
      "責務": { "probabilities": "局面の合法行動に対する平均戦略の確率を返す" },
      "引数": { "state_key": "局面の識別子", "legal_actions": "合法行動の一覧（空不可）" },
      "戻り値": { "probabilities": "legal_actions と同じ順の確率（合計1）" },
      "エラー": { "invalid_argument": "合法行動が空、または範囲外の行動がある場合" }
    }
    */
    std::vector<double> probabilities(const std::string& state_key,
                                      const std::vector<std::size_t>& legal_actions) const;

    /*
    {
      "責務": { "sample": "平均戦略の確率に従って合法行動を1つ選ぶ" },
      "引数": { "state_key": "局面の識別子", "legal_actions": "合法行動の一覧", "rng": "乱数生成器" },
      "戻り値": { "action": "選んだ行動" },
      "エラー": { "invalid_argument": "合法行動が空、または範囲外の行動がある場合" }
    }
    */
    std::size_t sample(const std::string& state_key, const std::vector<std::size_t>& legal_actions,
                       std::mt19937_64& rng) const;

  private:
    std::size_t action_count_;
    std::map<std::string, std::vector<std::uint64_t>> counts_;
};

/*
{
  "責務": { "NfspAgent": "anticipatory mixing により、応答方策と平均戦略を1つの agent として運用する" },
  "フィールド": {
    "config_": "NFSP の設定",
    "rng_": "agent が使う乱数生成器",
    "best_response_": "強化学習側の応答方策",
    "average_": "教師あり学習側の平均戦略",
    "reservoir_": "平均戦略の教師データ",
    "current_": "現在のエピソードで使う方策"
  },
  "処理": [
    "エピソードの開始で、確率 eta で best_response、残りで average を選ぶ",
    "best_response の時だけ、行動を教師データに入れる",
    "全遷移を強化学習側で学習する",
    "教師データから平均戦略を当てはめる"
  ],
  "補足": ["平均戦略側の行動は教師データに入れない（NFSP の規則）"]
}
*/
class NfspAgent {
  public:
    /*
    {
      "責務": { "NfspAgent": "設定を検証し、学習器とバッファを作る" },
      "引数": { "config": "NFSP の設定" },
      "エラー": { "invalid_argument": "設定が範囲外の場合" }
    }
    */
    explicit NfspAgent(const NfspConfig& config);

    /*
    {
      "責務": { "begin_episode": "anticipatory mixing で、このエピソードの方策を決める" },
      "処理": ["乱数を引き、確率 eta 未満なら best_response、それ以外は average を選ぶ"],
      "戻り値": { "policy": "選んだ方策" }
    }
    */
    Policy begin_episode();

    /*
    {
      "責務": { "act": "現在の方策で合法行動を1つ選ぶ" },
      "処理": ["best_response なら epsilon-greedy で選び、その (局面, 行動) を教師データに押し込む", "average なら平均戦略から選び、教師データには入れない"],
      "引数": { "state_key": "局面の識別子", "legal_actions": "合法行動の一覧" },
      "戻り値": { "action": "選んだ行動" },
      "副作用": { "reservoir_": "best_response の時だけ教師データを押し込む", "rng_": "乱数を消費する" },
      "エラー": { "invalid_argument": "合法行動が空、または範囲外の行動がある場合" }
    }
    */
    std::size_t act(const std::string& state_key, const std::vector<std::size_t>& legal_actions);

    /*
    {
      "責務": { "observe": "遷移を強化学習側へ渡して学習させる" },
      "引数": { "transition": "観測した遷移" },
      "副作用": { "best_response_": "Q 値を更新する" },
      "エラー": { "invalid_argument": "遷移の値が不正な場合" }
    }
    */
    void observe(const Transition& transition);

    /*
    {
      "責務": { "train_average_policy": "教師データから平均戦略を当てはめ、平均損失を返す" },
      "戻り値": { "mean_nll": "当てはめ後の教師データの平均負の対数尤度" },
      "副作用": { "average_": "教師データから作り直す" }
    }
    */
    double train_average_policy();

    /*
    {
      "責務": { "current_policy": "このエピソードで使っている方策を返す" },
      "戻り値": { "policy": "現在の方策" }
    }
    */
    Policy current_policy() const;

    /*
    {
      "責務": { "reservoir": "平均戦略の教師データのバッファを参照で返す" },
      "戻り値": { "reservoir": "教師データのバッファ" }
    }
    */
    const ReservoirBuffer& reservoir() const;

    /*
    {
      "責務": { "average_policy": "平均戦略の学習器を参照で返す" },
      "戻り値": { "average_policy": "平均戦略" }
    }
    */
    const AveragePolicy& average_policy() const;

  private:
    NfspConfig config_;
    std::mt19937_64 rng_;
    BestResponseLearner best_response_;
    AveragePolicy average_;
    ReservoirBuffer reservoir_;
    Policy current_ = Policy::best_response;
};

/*
{
  "責務": { "mixed_policy": "応答方策と平均戦略の確率を eta で混ぜた確率分布を返す（判定の純粋関数）" },
  "引数": {
    "best_response": "応答方策の確率分布（合計1）",
    "average": "平均戦略の確率分布（best_response と同じ長さ、合計1）",
    "eta": "best_response の混合率（0以上1以下）"
  },
  "戻り値": { "mixed": "eta * best_response + (1 - eta) * average の確率分布（合計1）" },
  "エラー": { "invalid_argument": "長さが違う、空、確率が負や有限でない、合計が1でない、eta が範囲外の場合" },
  "補足": ["混合率 eta は応答方策の確率であり、平均戦略の確率ではない", "実装ではなく期待値の計算に使う（行動の抽選は NfspAgent が行う）"]
}
*/
std::vector<double> mixed_policy(const std::vector<double>& best_response, const std::vector<double>& average,
                                 double eta);

/*
{
  "責務": { "policy_entropy": "確率分布のShannonエントロピー（自然対数）を返す。多様性の指標に使う（判定の純粋関数）" },
  "引数": { "probabilities": "確率分布（空不可、各要素は0以上1以下、合計1）" },
  "戻り値": { "entropy": "エントロピー（nats）。一点集中で0、一様分布で log(要素数)" },
  "エラー": { "invalid_argument": "空、確率が負や有限でない、または合計が1でない場合" }
}
*/
double policy_entropy(const std::vector<double>& probabilities);

/*
{
  "責務": { "total_variation_distance": "2つの確率分布の全変動距離を返す。平均戦略と応答方策の違いの指標に使う（判定の純粋関数）" },
  "引数": {
    "lhs": "確率分布（合計1）",
    "rhs": "確率分布（lhs と同じ長さ、合計1）"
  },
  "戻り値": { "distance": "0.5 * sum |lhs_i - rhs_i|。同じ分布で0、素な台の分布で1" },
  "エラー": { "invalid_argument": "長さが違う、空、確率が負や有限でない、または合計が1でない場合" }
}
*/
double total_variation_distance(const std::vector<double>& lhs, const std::vector<double>& rhs);

} /* namespace kadoka::nfsp */
