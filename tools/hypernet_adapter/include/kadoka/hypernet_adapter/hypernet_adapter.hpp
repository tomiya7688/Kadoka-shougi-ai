#pragma once

/*
{
  "責務": {
    "hypernet_adapter": "局面・相手・定跡系統・リスク・計算予算の条件から、基盤モデルへ足す小型の調整（adapter）を線形のhypernetworkで生成し、結果から更新する"
  },
  "依存": ["標準ライブラリのみ"]
}
*/

#include <cstddef>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace kadoka::hypernet_adapter {

/*
{
  "責務": {
    "kDefaultLearningRate": "正規化LMS更新の既定の学習率。0より大きく2未満で誤差が減る範囲に入る"
  },
  "補足": [
    "0.5 を既定とする。1つの局面の更新後、その局面の誤差は (1 - 学習率) 倍になり、0.5 なら半分になる",
    "学習率が2以上だと同じ局面でも誤差が増えるため、既定の上限として使わない"
  ]
}
*/
inline constexpr double kDefaultLearningRate = 0.5;

/*
{
  "責務": {
    "AdapterConfig": "hypernetworkの次元を保持する。条件・局面の特徴量の長さと、生成する adapter の長さを決める"
  },
  "フィールド": {
    "opponent_dim": "相手埋め込みの次元（1以上）",
    "opening_family_count": "定跡系統の数（1以上。one-hot で表す）",
    "target_dim": "生成する adapter の長さ（基盤モデルの重みの長さと同じ。1以上）"
  }
}
*/
struct AdapterConfig {
    std::size_t opponent_dim = 0;
    std::size_t opening_family_count = 0;
    std::size_t target_dim = 0;
};

/*
{
  "責務": {
    "ConditionVector": "専門家を生成する条件を保持する。相手埋め込み、局面段階、定跡系統、リスク選好、計算予算の5種"
  },
  "フィールド": {
    "opponent_embedding": "相手埋め込み（有限値。長さは AdapterConfig::opponent_dim と一致する）",
    "game_phase": "局面段階（0以上1以下。0が序盤、1が終盤の目安）",
    "opening_family": "定跡系統の番号（0以上 AdapterConfig::opening_family_count 未満）",
    "risk_profile": "リスク選好（0以上1以下。0が安全側、1が攻撃的側の目安）",
    "compute_budget": "計算予算の割合（0以上1以下）"
  },
  "補足": ["数値の意味（序盤・終盤、安全・攻撃）は利用側が決める。本クラスは数値をそのまま特徴量にする"]
}
*/
struct ConditionVector {
    std::vector<double> opponent_embedding;
    double game_phase = 0.0;
    std::size_t opening_family = 0;
    double risk_profile = 0.0;
    double compute_budget = 0.0;
};

/*
{
  "責務": {
    "HypernetAdapter": "条件の特徴量を線形に写像して、基盤モデルの重みへ足す adapter を生成する。結果の誤差で行列を正規化LMSにより更新する"
  },
  "処理": [
    "条件を検証し、特徴量（相手埋め込み、局面段階、定跡系統のone-hot、リスク、計算予算、定数1）に並べる",
    "生成行列との積で adapter（重みの差分）を作る",
    "基盤の重みに adapter を足して候補手の特徴量と内積を取り、スコアにする",
    "スコアと目標値の誤差から、条件と候補手の積に比例して生成行列を更新する"
  ],
  "フィールド": {
    "config_": "次元の設定",
    "feature_dim_": "条件の特徴量の長さ（相手埋め込み + 局面段階 + 定跡系統 + リスク + 計算予算 + 定数1）",
    "parameters_": "生成行列（target_dim 行 × feature_dim 列、行優先）。初期値は0で、初期の adapter は0（基盤モデルと同じ挙動）"
  },
  "補足": [
    "生成行列は線形なので、学習の結果を保存すると adapter のサイズは target_dim × feature_dim 個の実数で決まる",
    "テキストの保存・読込は serialize_adapter と deserialize_adapter で行う。Model Registry への登録は未実装（仕様不足: artifact_format と保存先が Issue 本文にない）",
    "目標値の出どころ（対局の結果、教師の評価など）は呼び出し側が決める。本クラスは受け取った値に合わせる"
  ],
  "引数": "なし",
  "戻り値": "復元した adapter"
}
*/
class HypernetAdapter {
  public:
    /*
{
      "責務": { "HypernetAdapter": "次元の設定を検証し、生成行列を0で初期化する" },
      "引数": { "config": "次元の設定（すべて1以上）" },
      "副作用": { "parameters_": "0で初期化された生成行列を確保する" },
      "エラー": { "invalid_argument": "いずれかの次元が0の時" },
  "処理": ["設定の次元を検査して生成行列をゼロで初期化する"],
  "戻り値": "復元した adapter"
}
*/
    explicit HypernetAdapter(AdapterConfig config);

    /*
{
      "責務": { "config": "次元の設定を返す" },
      "戻り値": { "config": "コンストラクタで渡された次元の設定" },
  "処理": ["現在の次元設定を参照する"],
  "引数": "なし"
}
*/
    [[nodiscard]] const AdapterConfig& config() const noexcept;

    /*
{
      "責務": { "feature_dim": "条件の特徴量の長さを返す" },
      "戻り値": { "feature_dim": "opponent_dim + 1 + opening_family_count + 1 + 1 + 1" },
  "処理": ["条件特徴量の要素数を返す"],
  "引数": "なし"
}
*/
    [[nodiscard]] std::size_t feature_dim() const noexcept;

    /*
{
      "責務": { "parameter_count": "生成行列の要素数を返す" },
      "戻り値": { "count": "target_dim × feature_dim" },
  "処理": ["生成行列の要素数を返す"],
  "引数": "なし"
}
*/
    [[nodiscard]] std::size_t parameter_count() const noexcept;

    /*
{
      "責務": { "memory_bytes": "生成行列が使うメモリ量（バイト）を返す" },
      "戻り値": { "bytes": "parameter_count() × double のサイズ" },
  "処理": ["重みの要素数からバイト数を計算する"],
  "引数": "なし"
}
*/
    [[nodiscard]] std::size_t memory_bytes() const noexcept;

    /*
{
      "責務": { "parameters": "生成行列の全要素を行優先で返す（検査と保存用）" },
      "戻り値": { "parameters": "target_dim 行 × feature_dim 列の要素" },
  "処理": ["生成行列の読み取り専用ビューを返す"],
  "引数": "なし"
}
*/
    [[nodiscard]] std::span<const double> parameters() const noexcept;

    /*
{
      "責務": { "load_parameters": "保存済みの生成行列を読み込み、現在の生成行列を置き換える" },
      "処理": [
        "要素数が target_dim × feature_dim と一致するか確かめる",
        "全要素が有限の数か確かめる",
        "一致した時だけ生成行列を置き換える"
      ],
      "引数": { "parameters": "target_dim 行 × feature_dim 列の要素（行優先）" },
      "副作用": { "parameters_": "成功した時だけ生成行列を置き換える" },
      "エラー": { "invalid_argument": "要素数が違う、または NaN や無限大を含む時。生成行列は変わらない" },
  "戻り値": "なし"
}
*/
    void load_parameters(std::span<const double> parameters);

    /*
    {
      "責務": { "encode": "条件を特徴量の列へ変換する" },
      "処理": [
        "相手埋め込みの長さを確かめる",
        "局面段階・リスク・計算予算が0以上1以下か確かめる",
        "定跡系統の番号が範囲内か確かめる",
        "特徴量を並べ、最後に定数1を置く"
      ],
      "引数": { "condition": "変換する条件" },
      "戻り値": { "features": "feature_dim 個の特徴量" },
      "エラー": { "invalid_argument": "長さ・範囲・有限値のいずれかが不正な時" }
    }
    */
    [[nodiscard]] std::vector<double> encode(const ConditionVector& condition) const;

    /*
    {
      "責務": { "generate": "条件から adapter（基盤の重みへ足す差分）を生成する" },
      "処理": ["条件を特徴量へ変換する", "生成行列と特徴量の積を返す"],
      "引数": { "condition": "生成に使う条件" },
      "戻り値": { "adapter": "target_dim 個の差分。全部0なら基盤と同じ挙動" },
      "エラー": { "invalid_argument": "条件が不正な時（encode と同じ）" }
    }
    */
    [[nodiscard]] std::vector<double> generate(const ConditionVector& condition) const;

    /*
    {
      "責務": { "score": "条件に合わせた adapter を基盤の重みへ足し、候補手の特徴量との内積をスコアとして返す" },
      "処理": ["重みと特徴量の長さを確かめる", "条件から adapter を生成する", "(基盤 + adapter) と候補手の特徴量の内積を取る"],
      "引数": {
        "condition": "使う条件",
        "base_weights": "基盤モデルの重み（target_dim 個）",
        "move_features": "候補手の特徴量（target_dim 個）"
      },
      "戻り値": { "score": "候補手のスコア" },
      "エラー": { "invalid_argument": "長さ・有限値・条件のいずれかが不正な時" }
    }
    */
    [[nodiscard]] double score(const ConditionVector& condition, std::span<const double> base_weights,
                               std::span<const double> move_features) const;

    /*
    {
      "責務": { "update": "結果（目標値）と現在のスコアの誤差から、生成行列を正規化LMSで1歩更新する" },
      "処理": [
        "入力と学習率を検証する",
        "現在のスコアと目標値の誤差を求める",
        "特徴量のノルムの積で割った学習率を、条件と候補手の積に掛けて生成行列を減らす",
        "更新前の誤差を返す"
      ],
      "引数": {
        "condition": "結果が出た条件",
        "base_weights": "基盤モデルの重み（target_dim 個）",
        "move_features": "候補手の特徴量（target_dim 個）",
        "target": "目標値（結果から決めた有限値）",
        "learning_rate": "学習率（0より大きく2未満を推奨）"
      },
      "戻り値": { "error": "更新前の（スコア − 目標値）" },
      "副作用": { "parameters_": "生成行列を更新する。条件または候補手の特徴量のノルムが0なら更新しない" },
      "エラー": { "invalid_argument": "入力が不正、または学習率が負の時" },
      "補足": ["同じ局面の再評価では誤差が (1 - 学習率) 倍に縮む", "特徴量のノルムが0の時は更新せず、誤差だけ返す"]
    }
    */
    double update(const ConditionVector& condition, std::span<const double> base_weights,
                  std::span<const double> move_features, double target, double learning_rate = kDefaultLearningRate);

  private:
    AdapterConfig config_;
    std::size_t feature_dim_ = 0;
    std::vector<double> parameters_;
};

/*
{
  "責務": {
    "serialize_adapter": "HypernetAdapter の次元と生成行列を、決定的なテキスト形式へ変換する。浮動小数は16進表記で書くため、読込後も値が完全に一致する"
  },
  "処理": [
    "ヘッダー行 kadoka.hypernet_adapter.v1 を書く",
    "次元（opponent_dim、opening_family_count、target_dim）と要素数を1行ずつ書く",
    "生成行列の要素を1行に1個、16進表記の浮動小数で書く"
  ],
  "引数": { "adapter": "保存する adapter" },
  "戻り値": { "text": "LF区切りのテキスト" },
  "副作用": "なし",
  "補足": ["保存先（ファイル名、Model Registry への登録）は本関数の責務外。仕様不足: 保存先と artifact_format の名前が Issue 本文にない"]
}
*/
[[nodiscard]] std::string serialize_adapter(const HypernetAdapter& adapter);

/*
{
  "責務": {
    "deserialize_adapter": "serialize_adapter が作ったテキストから HypernetAdapter を復元する。形式が1字でも違えば拒否する"
  },
  "処理": [
    "ヘッダー行と各キーの行の順序・綴りを確かめる",
    "次元を読み、0 なら拒否する",
    "要素数が target_dim × feature_dim と一致するか確かめる",
    "要素を16進表記から読み、全部が有限の数で、余分な行がないことを確かめる",
    "全部確かめられた時だけ adapter を作って生成行列を入れる"
  ],
  "引数": { "text": "serialize_adapter が出力したテキスト" },
  "戻り値": { "adapter": "復元した adapter" },
  "エラー": { "invalid_argument": "形式・次元・要素数・値のいずれかが不正な時" }
}
*/
[[nodiscard]] HypernetAdapter deserialize_adapter(std::string_view text);

/*
{
  "責務": {
    "FullModelRouter": "完全な別モデルを条件ごとに1つ選ぶ比較基準（full model routing）。条件の特徴量が最も近い代表条件のモデルを使う"
  },
  "処理": [
    "代表条件ごとに完全なモデルを1つ登録する",
    "条件の特徴量と各代表条件の特徴量の距離を比べ、最も近いモデルを選ぶ"
  ],
  "フィールド": {
    "config_": "次元の設定",
    "prototype_features_": "代表条件の特徴量の列",
    "models_": "代表条件ごとの完全な重み（target_dim 個ずつ）"
  },
  "補足": ["距離が同じ時は登録順で先のモデルを選ぶ"],
  "引数": "なし",
  "戻り値": "なし"
}
*/
class FullModelRouter {
  public:
    /*
{
      "責務": { "FullModelRouter": "代表条件と完全なモデルの対応を検証して保持する" },
      "処理": [
        "代表条件とモデルの数が同じで1以上か確かめる",
        "各モデルの長さが target_dim か確かめる",
        "代表条件を特徴量へ変換して保存する"
      ],
      "引数": {
        "config": "次元の設定",
        "prototypes": "代表条件の列",
        "models": "代表条件ごとの完全な重みの列"
      },
      "エラー": { "invalid_argument": "数の不一致、長さの不一致、条件の不正のいずれか" },
  "戻り値": "なし"
}
*/
    FullModelRouter(AdapterConfig config, std::vector<ConditionVector> prototypes,
                    std::vector<std::vector<double>> models);

    /*
{
      "責務": { "route": "条件に最も近い代表条件のモデル番号を返す" },
      "引数": { "condition": "選ぶ条件" },
      "戻り値": { "index": "登録順のモデル番号（距離が同じなら小さい番号）" },
      "エラー": { "invalid_argument": "条件が不正な時" },
  "処理": ["代表条件との距離を比較して最も近いモデルを選ぶ"]
}
*/
    [[nodiscard]] std::size_t route(const ConditionVector& condition) const;

    /*
{
      "責務": { "score": "選ばれた完全なモデルで候補手の特徴量との内積を返す" },
      "引数": { "condition": "選ぶ条件", "move_features": "候補手の特徴量（target_dim 個）" },
      "戻り値": { "score": "候補手のスコア" },
      "エラー": { "invalid_argument": "条件または特徴量の長さ・有限値が不正な時" },
  "処理": ["基盤重みに生成した差分を足して候補手を評価する"]
}
*/
    [[nodiscard]] double score(const ConditionVector& condition, std::span<const double> move_features) const;

    /*
{
      "責務": { "memory_bytes": "全モデルが使うメモリ量（バイト）を返す" },
      "戻り値": { "bytes": "モデル数 × target_dim × double のサイズ" },
  "処理": ["重みの要素数からバイト数を計算する"],
  "引数": "なし"
}
*/
    [[nodiscard]] std::size_t memory_bytes() const noexcept;

    /*
{
      "責務": { "model_count": "登録したモデルの数を返す" },
      "戻り値": { "count": "登録数" },
  "処理": ["登録モデル数を返す"],
  "引数": "なし"
}
*/
    [[nodiscard]] std::size_t model_count() const noexcept;

  private:
    AdapterConfig config_;
    std::vector<std::vector<double>> prototype_features_;
    std::vector<std::vector<double>> models_;
};

/*
{
  "責務": {
    "ComparisonReport": "adapter と完全モデル routing のメモリ量と1回のスコア計算の時間を保持する。強さは含まない"
  },
  "フィールド": {
    "adapter_bytes": "adapter（生成行列）のメモリ量（バイト）",
    "routing_bytes": "完全モデル routing の全モデルのメモリ量（バイト）",
    "adapter_ns_per_score": "adapter の1回のスコア計算の平均時間（ナノ秒）",
    "routing_ns_per_score": "routing の1回のスコア計算の平均時間（ナノ秒）",
    "checksum": "計測したスコアの合計。計算を最適化で消さないための値"
  },
  "補足": [
    "強さ（対局の勝率）は本クラスでは測らない（未実装。依存: 対局結果の集計と LEAGUE_RATING_STORE_V1）"
  ]
}
*/
struct ComparisonReport {
    std::size_t adapter_bytes = 0;
    std::size_t routing_bytes = 0;
    double adapter_ns_per_score = 0.0;
    double routing_ns_per_score = 0.0;
    double checksum = 0.0;
};

/*
{
  "責務": {
    "compare_memory_and_speed": "同じ条件の列で adapter と完全モデル routing のメモリ量とスコア計算の時間を測る"
  },
  "処理": [
    "入力の長さと繰り返し回数を検証する",
    "条件ごとに adapter のスコアを繰り返し計算し、平均時間を求める",
    "同じ条件で routing のスコアを繰り返し計算し、平均時間を求める",
    "両方のメモリ量と計測結果をまとめる"
  ],
  "引数": {
    "adapter": "評価する adapter",
    "router": "比較する完全モデル routing",
    "base_weights": "adapter に足す基盤モデルの重み",
    "move_features": "候補手の特徴量",
    "conditions": "計測に使う条件の列（1以上）",
    "repeats": "条件の列の繰り返し回数（1以上）"
  },
  "戻り値": { "report": "メモリ量・時間・合計値" },
  "エラー": { "invalid_argument": "条件の列が空、繰り返しが0、または入力が不正な時" }
}
*/
ComparisonReport compare_memory_and_speed(const HypernetAdapter& adapter, const FullModelRouter& router,
                                          std::span<const double> base_weights, std::span<const double> move_features,
                                          std::span<const ConditionVector> conditions, std::size_t repeats);

/*
{
  "責務": {
    "StrengthTally": "1つの方式の対局結果の件数（勝ち・引き分け・負け）を保持する。対局の実行や集計は含まない"
  },
  "フィールド": {
    "wins": "勝ち数",
    "draws": "引き分け数",
    "losses": "負け数"
  },
  "補足": [
    "対局結果をどう集計するかは呼び出し側が決める（依存: 対局結果の集計と LEAGUE_RATING_STORE_V1。未実装）"
  ]
}
*/
struct StrengthTally {
    std::size_t wins = 0;
    std::size_t draws = 0;
    std::size_t losses = 0;
};

/*
{
  "責務": {
    "StrengthReport": "adapter と完全モデル routing の得点率と、その差を保持する。得点率は勝ち1、引き分け0.5、負け0の平均"
  },
  "フィールド": {
    "adapter_games": "adapter の対局数（1以上）",
    "routing_games": "routing の対局数（1以上）",
    "adapter_score_rate": "adapter の得点率（0以上1以下）",
    "routing_score_rate": "routing の得点率（0以上1以下）",
    "score_rate_difference": "adapter の得点率から routing の得点率を引いた差（-1以上1以下）"
  },
  "補足": [
    "統計的な有意性（信頼区間・Elo差）は本クラスでは扱わない。仕様不足: 有意水準と判定基準が Issue 本文にない",
    "対局を実際に行う部分は未実装（依存: 対局結果の集計と LEAGUE_RATING_STORE_V1）"
  ]
}
*/
struct StrengthReport {
    std::size_t adapter_games = 0;
    std::size_t routing_games = 0;
    double adapter_score_rate = 0.0;
    double routing_score_rate = 0.0;
    double score_rate_difference = 0.0;
};

/*
{
  "責務": {
    "compare_strength": "adapter と routing の対局結果の件数から、得点率とその差を求める純粋関数"
  },
  "処理": [
    "両方の対局数が1以上か確かめる",
    "各方式の得点率を (勝ち + 0.5 × 引き分け) ÷ 対局数 で求める",
    "adapter から routing を引いた差を求める"
  ],
  "引数": {
    "adapter": "adapter の対局結果の件数",
    "routing": "完全モデル routing の対局結果の件数"
  },
  "戻り値": {
    "report": "対局数・得点率・得点率の差"
  },
  "エラー": {
    "invalid_argument": "どちらかの対局数が0の時"
  },
  "副作用": "なし"
}
*/
StrengthReport compare_strength(const StrengthTally& adapter, const StrengthTally& routing);

} /* namespace kadoka::hypernet_adapter */
