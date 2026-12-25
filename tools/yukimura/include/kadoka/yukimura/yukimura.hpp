#pragma once

// {
//   責務: [雪の村の死神ユキムラ（Issue #305）の評価器（疎特徴NNUE・差分更新・整数推論）、時間帯別のαβ探索、教師データによる第0世代の学習、公式AI manifest を提供する],
//   依存: [kadoka_shogi_core（局面・合法手）] [kadoka_shogi_alpha_beta（αβ探索と Evaluator の境界）]
// }

#include "kadoka/alpha_beta/alpha_beta_search.hpp"
#include "kadoka/position.hpp"
#include "kadoka/types.hpp"

#include <array>
#include <cstdint>
#include <iosfwd>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace kadoka::yukimura {

// 隠れ層の幅（視点ごと）。仮値 #305。
inline constexpr int kHidden = 32;
// 隠れ層の出力を [0, kActivationMax] に丸める（量子化の単位）。
inline constexpr int kActivationMax = 255;
// 出力層の内積を割る値。整数の固定小数点として score = 内積 / kOutputDivisor とする。
inline constexpr int kOutputDivisor = 64;
// 玉以外の駒の種類数（成駒を含む。歩〜龍、玉を除く13種）。
inline constexpr int kBoardKinds = 13;
// 玉の位置の枠数（81マス＋玉が盤上に無い場合の1枠）。
inline constexpr int kKingSlots = 82;
// 盤上の玉以外の駒の特徴数（玉位置 × 視点の駒色 × 駒種 × マス）。
inline constexpr int kBoardFeatures = kKingSlots * 2 * kBoardKinds * 81;
// 持駒の種類数（歩・香・桂・銀・金・角・飛）。
inline constexpr int kHandTypes = 7;
// 持駒の枚数の枠（1枚目から18枚目まで）。
inline constexpr int kHandCountSlots = 18;
// 持駒の特徴数（視点の駒色 × 持駒種 × 枚数番号）。
inline constexpr int kHandFeatures = 2 * kHandTypes * kHandCountSlots;
// 特徴の総数。
inline constexpr int kFeatureCount = kBoardFeatures + kHandFeatures;
// 重みファイルの版。形式を変えたら上げる。
inline constexpr std::uint32_t kNetworkVersion = 1;
// AI の識別子（manifest と連携先で使う）。
inline constexpr std::string_view kYukimuraId = "yukimura";

// {
//   責務: [KernelKind: 差分更新と推論の計算方式を選ぶ],
//   値: [kAuto: AVX2 が使える CPU では AVX2、無ければスカラー] [kScalar: 常にスカラー（AVX2 との完全一致の試験に使う）],
//   補足: [両者の結果は完全に一致する。AVX2 の実装は GCC / Clang の x86 でのみ有効（#305）]
// }
enum class KernelKind { kAuto, kScalar };

// {
//   責務: [avx2_available: この実行環境で AVX2 の計算方式が使えるかを返す],
//   引数: [],
//   戻り値: [available: 使えれば true（x86 の GCC / Clang で実行時に判定する）],
//   副作用: [なし],
//   エラー: [なし]
// }
[[nodiscard]] bool avx2_available();

// {
//   責務: [Accumulator: 黒視点と白視点それぞれの隠れ層の値（整数）を保持する],
//   フィールド: [values: [0]が黒視点、[1]が白視点の隠れ層の値]
//   補足: [整数の加減算のみなので、差分更新と全再計算は完全に一致する]
// }
struct Accumulator {
    std::array<std::array<std::int32_t, kHidden>, 2> values{};
};

// {
//   責務: [Network: 特徴変換層（疎特徴の重み）と出力層（内積）を持つ整数NNUEの重み一式],
//   フィールド: [feature_weights: 特徴数×kHidden の行優先の重み] [feature_bias: 隠れ層のバイアス]
//   [output_weights: 2×kHidden の出力重み（手番側の視点が先）] [output_bias: 出力のバイアス]
// }
struct Network {
    std::vector<std::int32_t> feature_weights;
    std::array<std::int32_t, kHidden> feature_bias{};
    std::array<std::int32_t, 2 * kHidden> output_weights{};
    std::int32_t output_bias = 0;
};

// {
//   責務: [make_random_network: seed から決まる小さな乱数の重みで第0世代の入れ物を作る],
//   処理: [1: 乱数生成器を seed で作る] [2: 特徴重みを −8〜8、出力重みを −16〜16 にする] [3: バイアスは 0 にする],
//   引数: [seed: 乱数の種],
//   戻り値: [network: 作ったネットワーク（同じ seed なら同じ値）],
//   副作用: [なし],
//   エラー: [なし]
// }
[[nodiscard]] Network make_random_network(std::uint32_t seed);

// {
//   責務: [refresh_accumulator: 局面から両視点の隠れ層を全再計算する],
//   処理: [1: バイアスで初期化する] [2: 両視点の有効な特徴の重みを足す],
//   引数: [network: 重み] [position: 局面（変更しない）] [accumulator: 結果を書く先] [kernel: 計算方式（省略時は kAuto）],
//   戻り値: [],
//   副作用: [accumulator を上書きする],
//   エラー: [持駒が19枚以上の局面は std::invalid_argument]
// }
void refresh_accumulator(const Network& network, const shogi::Position& position, Accumulator& accumulator,
                         KernelKind kernel = KernelKind::kAuto);

// {
//   責務: [apply_move: 合法手1手の差分で隠れ層を更新する（make 相当）],
//   処理: [1: 手番側の玉が動いた視点だけ、動いた後の局面から全再計算する] [2: 他の視点は移動元の特徴を外し、移動先の特徴を入れる]
//   [3: 取った駒は相手の駒を外し、手番側の持駒を1枚増やす] [4: 打った駒は持駒を1枚減らして盤上に入れる],
//   引数: [network: 重み] [before: 指す前の局面（変更しない）] [move: 合法手] [accumulator: 指す前の値。指した後の値に書き換える]
//   [kernel: 計算方式（省略時は kAuto）],
//   戻り値: [],
//   副作用: [accumulator を書き換える],
//   エラー: [move が不正なら std::invalid_argument（Position::after_move と同じ）]
// }
void apply_move(const Network& network, const shogi::Position& before, const shogi::Move& move,
                Accumulator& accumulator, KernelKind kernel = KernelKind::kAuto);

// {
//   責務: [evaluate: 隠れ層の値から、手番側の視点のスコアを整数で求める],
//   処理: [1: 手番側と相手側の隠れ層を 0〜kActivationMax に丸める] [2: 出力重みとの内積にバイアスを足す] [3: kOutputDivisor で割る],
//   引数: [network: 重み] [accumulator: 隠れ層の値] [side_to_move: 手番] [kernel: 計算方式（省略時は kAuto）],
//   戻り値: [score: 手番側の視点のスコア（大きいほど手番側に有利）],
//   副作用: [なし],
//   エラー: [なし]
// }
[[nodiscard]] int evaluate(const Network& network, const Accumulator& accumulator, shogi::Color side_to_move,
                           KernelKind kernel = KernelKind::kAuto);

// {
//   責務: [evaluate_position: 局面を全再計算してスコアを求める],
//   引数: [network: 重み] [position: 局面（変更しない）] [kernel: 計算方式（省略時は kAuto）],
//   戻り値: [score: 手番側の視点のスコア],
//   副作用: [なし],
//   エラー: [refresh_accumulator と同じ]
// }
[[nodiscard]] int evaluate_position(const Network& network, const shogi::Position& position,
                                    KernelKind kernel = KernelKind::kAuto);

// {
//   責務: [save_network: 重みを版付きの2進形式で書く],
//   処理: [1: 識別文字列・版・寸法を書く] [2: 重みを little-endian の int32 で書く],
//   引数: [out: 書き込み先] [network: 重み],
//   戻り値: [],
//   副作用: [out に書く],
//   エラー: [書けなければ std::runtime_error]
// }
void save_network(std::ostream& out, const Network& network);

// {
//   責務: [load_network: 版付きの2進形式から重みを読む],
//   処理: [1: 識別文字列・版・寸法を確かめる] [2: 重みを読む],
//   引数: [in: 読み込み元],
//   戻り値: [network: 読んだ重み],
//   副作用: [in を読む],
//   エラー: [識別文字列・版・寸法が違う、または途中で切れていれば std::runtime_error]
// }
[[nodiscard]] Network load_network(std::istream& in);

// {
//   責務: [NnueEvaluator: ユキムラの重みで局面を評価する alpha_beta::Evaluator の実装],
//   フィールド: [network_: 重みの参照（寿命は呼び出し側が保つ）]
//   補足: [探索の葉ごとに全再計算する。差分更新の探索への接続は残件（#305）]
// }
class NnueEvaluator final : public alpha_beta::Evaluator {
  public:
    // {
    //   責務: [NnueEvaluator: 重みを参照して評価器を作る],
    //   引数: [network: 重み（寿命は評価器より長いこと）],
    //   戻り値: [evaluator: 作った評価器],
    //   副作用: [なし],
    //   エラー: [なし]
    // }
    explicit NnueEvaluator(const Network& network);

    // {
    //   責務: [evaluate: 局面を手番側の視点のスコアにする],
    //   引数: [position: 評価する局面（変更しない）],
    //   戻り値: [score: 手番側の視点のスコア],
    //   副作用: [なし],
    //   エラー: [refresh_accumulator と同じ]
    // }
    [[nodiscard]] int evaluate(const shogi::Position& position) const override;

  private:
    const Network& network_;
};

// {
//   責務: [TimeProfile: 応答時間の帯ごとの探索の上限（時間・深さ）を保持する],
//   フィールド: [name: 帯の名前（short / normal / long）] [time_limit_ms: 時間の上限（ミリ秒）] [max_depth: 反復深化の最大の深さ]
//   補足: [帯の境界（1秒・10秒）と深さは仮値。#305 の実測後に定める]
// }
struct TimeProfile {
    std::string_view name{};
    std::int64_t time_limit_ms = 1;
    int max_depth = 1;
};

// {
//   責務: [profile_for_time: 応答時間から探索の帯を選ぶ],
//   処理: [1: 1秒未満は short（深さ2）] [2: 10秒未満は normal（深さ4）] [3: それ以上は long（深さ6）],
//   引数: [time_limit_ms: 応答時間（ミリ秒、1以上）],
//   戻り値: [profile: 選んだ帯],
//   副作用: [なし],
//   エラー: [time_limit_ms が 0 以下なら std::invalid_argument]
// }
[[nodiscard]] TimeProfile profile_for_time(std::int64_t time_limit_ms);

// {
//   責務: [ChoiceResult: 1手の選択結果（手・評価値・完了した深さ・ノード数・選んだ帯）を保持する],
//   フィールド: [best_move: 最善手（合法手が無ければ空）] [score: 評価値（手番側の視点）] [depth_reached: 完了した深さ]
//   [nodes: 探索ノード数] [profile: 選んだ帯の名前]
// }
struct ChoiceResult {
    std::optional<shogi::Move> best_move{};
    int score = 0;
    int depth_reached = 0;
    std::uint64_t nodes = 0;
    std::string_view profile{};
};

// 未決（#305）: 取消・hard deadline・ノード予算は未実装。扱いは設計書の「仕様不足（#305）」を参照。
// {
//   責務: [choose_move: 応答時間の帯に応じたαβ探索で、ユキムラの1手を選ぶ],
//   処理: [1: 時間から帯を選ぶ] [2: NnueEvaluator で反復深化のαβ探索を行う] [3: 完了した最大深さの結果を返す],
//   引数: [network: 重み] [position: 局面（変更しない）] [time_limit_ms: 応答時間（ミリ秒、1以上）],
//   戻り値: [result: 選択結果],
//   副作用: [なし],
//   エラー: [time_limit_ms が 0 以下なら std::invalid_argument]
// }
[[nodiscard]] ChoiceResult choose_move(const Network& network, const shogi::Position& position,
                                       std::int64_t time_limit_ms);

// {
//   責務: [TrainingSample: 教師付きの1局面（局面と目標スコア）を保持する],
//   フィールド: [position: 局面] [target: 手番側の視点の目標スコア（教師の探索値）]
// }
struct TrainingSample {
    shogi::Position position{};
    int target = 0;
};

// {
//   責務: [make_teacher_samples: 合法手のランダムな進行で局面を作り、汎用αβ（深さ2・駒の価値）の値を教師にする],
//   処理: [1: seed で乱数を作る] [2: 平手から plies 手まで合法手をランダムに指す] [3: 終局局面は捨てる] [4: 教師の値を ±3000 に丸める],
//   引数: [seed: 乱数の種] [count: 作る件数（1以上）] [plies: 進める手数（1以上）],
//   戻り値: [samples: 教師付きの局面],
//   副作用: [なし],
//   エラー: [count または plies が 0 以下なら std::invalid_argument],
//   補足: [第0世代の代替データ。軽量リーグの棋譜が使えるまでの暫定（#305 の設計書）]
// }
[[nodiscard]] std::vector<TrainingSample> make_teacher_samples(std::uint32_t seed, int count, int plies);

// {
//   責務: [TrainingOptions: 学習の回数と更新の大きさ（シフト量）を保持する],
//   フィールド: [epochs: 教師データを回す回数] [output_shift: 出力層の更新量を 2^n で割るシフト]
//   [feature_shift: 特徴層の更新量を 2^n で割るシフト],
//   補足: [シフト量は仮値 #305。学習の設定であり、対局結果から自動で変えない]
// }
struct TrainingOptions {
    int epochs = 5;
    int output_shift = 20;
    int feature_shift = 22;
};

// {
//   責務: [TrainingReport: 学習前後の平均二乗誤差を保持する],
//   フィールド: [loss_before: 学習前の平均二乗誤差] [loss_after: 学習後の平均二乗誤差]
// }
struct TrainingReport {
    double loss_before = 0.0;
    double loss_after = 0.0;
};

// {
//   責務: [mean_squared_error: 教師データに対する評価値の平均二乗誤差を求める],
//   引数: [network: 重み] [samples: 教師データ],
//   戻り値: [loss: 平均二乗誤差（空なら0）],
//   副作用: [なし],
//   エラー: [なし]
// }
[[nodiscard]] double mean_squared_error(const Network& network, const std::vector<TrainingSample>& samples);

// {
//   責務: [train_network: 教師データで整数の勾配降下により重みを更新する（第0世代の学習）],
//   処理: [1: 学習前の損失を測る] [2: 各局面で出力・特徴層の誤差を求め、整数の更新量を重みに足す] [3: epochs 回繰り返し、学習後の損失を測る],
//   引数: [network: 更新する重み] [samples: 教師データ] [options: 学習の設定],
//   戻り値: [report: 学習前後の損失],
//   副作用: [network を書き換える],
//   エラー: [epochs が 0 以下、またはシフトが 0 以下なら std::invalid_argument]
// }
[[nodiscard]] TrainingReport train_network(Network& network, const std::vector<TrainingSample>& samples,
                                           const TrainingOptions& options);

// {
//   責務: [OfficialManifest: 公式AI（ユキムラ）の識別情報を保持する],
//   フィールド: [id: 識別子] [display_name: 表示名] [network_version: 重みの版] [search: 探索の方式の説明] [learns: 学習の有無]
//   補足: [learns は true。自己対局・対局結果による採用は設計書の残件]
// }
struct OfficialManifest {
    std::string_view id{};
    std::string_view display_name{};
    std::uint32_t network_version = 0;
    std::string_view search{};
    bool learns = false;
};

// {
//   責務: [yukimura_manifest: ユキムラの公式 manifest を返す],
//   引数: [],
//   戻り値: [manifest: 識別情報],
//   副作用: [なし],
//   エラー: [なし]
// }
[[nodiscard]] OfficialManifest yukimura_manifest();

// 採否判定の最低局数（Issue #305 の統計判定の規則の実装値。差 0.05 を見分けるには約 386 局）。
inline constexpr int kMinAdoptionGames = 400;

// {
//   責務: [AdoptionVerdict: 前世代との対局結果による採否の判定結果を表す],
//   値: [kInsufficientGames: 局数が最低局数に届かず、採否の根拠にしない] [kAdopt: 勝率の95%信頼区間の下限が0.5を超える]
//   [kReject: 上限が0.5を下回る] [kUndecided: 区間が0.5をまたぎ、採否を決めない]
// }
enum class AdoptionVerdict { kInsufficientGames, kAdopt, kReject, kUndecided };

// {
//   責務: [AdoptionReport: 対局結果の集計と採否の判定結果（勝率・95%信頼区間・判定）を保持する],
//   フィールド: [verdict: 判定] [games: 対局数（勝ち・負け・引き分けの合計）] [score_rate: 得点率（引き分けは0.5点）]
//   [lower: 95%信頼区間の下限] [upper: 95%信頼区間の上限],
//   補足: [区間は得点の標本分散による正規近似（1.96 × 標準誤差）。対局数が kMinAdoptionGames 未満なら判定は kInsufficientGames]
// }
struct AdoptionReport {
    AdoptionVerdict verdict = AdoptionVerdict::kInsufficientGames;
    int games = 0;
    double score_rate = 0.0;
    double lower = 0.0;
    double upper = 0.0;
};

// {
//   責務: [judge_adoption: 新しい版の対局結果（勝ち・負け・引き分け）から、95%信頼区間で採否を判定する],
//   処理: [1: 0 以下でない件数を確かめる] [2: 得点率と標本分散から95%信頼区間を求める] [3: 対局数が kMinAdoptionGames 未満なら判定しない]
//   [4: 下限が0.5を超えれば採用、上限が0.5を下回れば不採用、それ以外は保留],
//   引数: [wins: 勝ち数（0以上）] [losses: 負け数（0以上）] [draws: 引き分け数（0以上）],
//   戻り値: [report: 集計と判定],
//   副作用: [なし],
//   エラー: [いずれかが負なら std::invalid_argument]
// }
[[nodiscard]] AdoptionReport judge_adoption(int wins, int losses, int draws);

} // namespace kadoka::yukimura
