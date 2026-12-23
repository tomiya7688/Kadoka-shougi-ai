#pragma once

// {
//   責務: [トラップネズミ（#307）段階2の General Opponent Model として、相手の応手分布を局面ごとの観測数と全体の観測数から予測し、学習結果を checkpoint 文書として保存・復元する],
//   依存: [標準ライブラリのみ]
// }

#include <cstddef>
#include <map>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace kadoka::trap_mouse {

// {
//   責務: [OpponentModelConfig: 相手応手分布の予測で局面の観測を全体の分布へ寄せる強さと、信頼度の立ち上がりを保持する],
//   フィールド: [prior_strength: 全体分布を見込みの観測として何件分足すか] [confidence_scale: 局面の観測数がこの件数の時に信頼度が 0.5 になる]
//   補足: [初期値は段階2の仮の値（#307）。リーグ対局の評価で調整する]
// }
struct OpponentModelConfig {
    double prior_strength = 2.0;    // 仮の値（#307）
    double confidence_scale = 20.0; // 仮の値（#307）
};

// {
//   責務: [OpponentPrediction: 1局面の相手応手分布の予測と、その信頼度を表す],
//   フィールド: [probabilities: 合法応手の順に並んだ予測確率（合計は1）] [confidence: 予測の信頼度（0以上1未満）] [observations: 局面で観測された合法応手の件数]
// }
struct OpponentPrediction {
    std::vector<double> probabilities;
    double confidence = 0.0;
    std::size_t observations = 0;
};

// {
//   責務: [OpponentModel: 局面ごとの応手の観測数と全体の観測数を保持し、応手分布を予測する学習基盤],
//   フィールド: [config_: 予測の設定] [position_counts_: 局面キーと応手ごとの観測数] [general_counts_: 局面に関係なく全体の応手ごとの観測数]
//   補足: [観測は学習データの1件として扱う。局面キーと応手IDは空でなく、タブと改行を含まないASCIIとする]
// }
class OpponentModel {
  public:
    // {
    //   責務: [OpponentModel: 設定を検証して空の学習状態を作る],
    //   処理: [1: 設定の値が有限で意味を持つかを検証する],
    //   引数: [config: 予測の設定],
    //   戻り値: [なし],
    //   副作用: [なし],
    //   エラー: [設定が不正ならinvalid_argument]
    // }
    explicit OpponentModel(OpponentModelConfig config = {});

    // {
    //   責務: [observe: 局面で相手が応手を指したという観測を count 件学習する],
    //   処理: [1: 局面キーと応手IDを検証する] [2: 局面の応手数と全体の応手数を count 増やす],
    //   引数: [position_key: 局面を表すキー] [reply_id: 相手が指した応手のID] [count: 同じ観測の件数（既定は1）],
    //   戻り値: [なし],
    //   副作用: [内部の観測数を更新する],
    //   エラー: [空または不正な文字を含むキーはinvalid_argument、count が0はinvalid_argument]
    // }
    void observe(std::string_view position_key, std::string_view reply_id, std::size_t count = 1);

    // {
    //   責務: [predict: 局面の合法応手ごとの相手の応手確率と信頼度を予測する],
    //   処理: [1: 合法応手の一覧を検証する] [2: 全体の観測から応手ごとの事前分布を作る] [3: 局面の観測を事前分布へ加えて正規化する] [4: 局面の観測数から信頼度を求める],
    //   引数: [position_key: 局面を表すキー] [legal_replies: 合法応手のID（重複と空は不可）],
    //   戻り値: [probabilities・confidence・observations を含む予測],
    //   副作用: [なし],
    //   エラー: [合法応手が空、重複、または不正なIDはinvalid_argument]
    // }
    [[nodiscard]] OpponentPrediction predict(std::string_view position_key,
                                             std::span<const std::string> legal_replies) const;

    // {
    //   責務: [total_observations: 学習した観測件数の総数を返す],
    //   処理: [1: 全体の応手ごとの観測数を合計する],
    //   引数: [なし],
    //   戻り値: [全観測件数],
    //   副作用: [なし],
    //   エラー: [なし]
    // }
    [[nodiscard]] std::size_t total_observations() const noexcept;

    // {
    //   責務: [config: 予測の設定を参照する],
    //   引数: [なし],
    //   戻り値: [設定への参照],
    //   副作用: [なし],
    //   エラー: [なし]
    // }
    [[nodiscard]] const OpponentModelConfig& config() const noexcept;

  private:
    // {
    //   責務: [serialize_opponent_model: 学習状態の内部表現を checkpoint 文書へ書き出すために参照する],
    //   補足: [内部の観測表へのアクセスは保存関数だけに限る]
    // }
    friend std::string serialize_opponent_model(const OpponentModel& model);

    OpponentModelConfig config_;
    std::map<std::string, std::map<std::string, std::size_t>> position_counts_;
    std::map<std::string, std::size_t> general_counts_;
};

// {
//   責務: [serialize_opponent_model: 学習状態を version 付きの checkpoint 文書へ変換する],
//   処理: [1: header と設定行を作る] [2: 局面キー・応手ID順に観測行を並べる],
//   引数: [model: 保存する学習状態],
//   戻り値: [UTF-8 の kadoka.trap_mouse.opponent_model.v1 文書（LF改行）],
//   副作用: [なし],
//   エラー: [なし]
// }
[[nodiscard]] std::string serialize_opponent_model(const OpponentModel& model);

// {
//   責務: [deserialize_opponent_model: checkpoint 文書から学習状態を復元する],
//   処理: [1: header と各行の構文を検査する] [2: 観測行を observe 相当の検証を通して加算する],
//   引数: [serialized: 読み込む文書],
//   戻り値: [復元した学習状態],
//   副作用: [なし],
//   エラー: [構文不正は runtime_error、設定や観測キーの値が不正は invalid_argument]
// }
[[nodiscard]] OpponentModel deserialize_opponent_model(std::string_view serialized);

} // namespace kadoka::trap_mouse
