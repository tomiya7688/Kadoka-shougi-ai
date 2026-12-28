#pragma once

// {
//   責務: [雪の村の死神ユキムラ（Issue #305）の評価器（疎特徴NNUE・差分更新・整数推論）、時間帯別のαβ探索、教師データによる第0世代の学習、公式AI manifest を提供する],
//   依存: [kadoka_shogi_core（局面・合法手）] [kadoka_shogi_alpha_beta（αβ探索と Evaluator の境界）]
// }

#include "kadoka/alpha_beta/alpha_beta_search.hpp"
#include "kadoka/position.hpp"
#include "kadoka/types.hpp"

#include <array>
#include <atomic>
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
// 学習する重みと読み込む重みの絶対値の上限。隠れ層の int32 の加算があふれない範囲。
inline constexpr std::int64_t kWeightLimit = std::int64_t{1} << 20;
// 評価値の絶対値の上限。探索の詰みの点（alpha_beta::kMateScore）と混ざらない範囲にする。
inline constexpr int kEvalLimit = alpha_beta::kMateScore - 100000;
// AI の識別子（manifest と連携先で使う）。
inline constexpr std::string_view kYukimuraId = "yukimura";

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
//   引数: [network: 重み] [position: 局面（変更しない）] [accumulator: 結果を書く先],
//   戻り値: [],
//   副作用: [accumulator を上書きする],
//   エラー: [持駒が19枚以上の局面は std::invalid_argument]
// }
void refresh_accumulator(const Network& network, const shogi::Position& position, Accumulator& accumulator);

// {
//   責務: [apply_move: 合法手1手の差分で隠れ層を更新する（make 相当）],
//   処理: [1: 手番側の玉が動いた視点だけ、動いた後の局面から全再計算する] [2: 他の視点は移動元の特徴を外し、移動先の特徴を入れる]
//   [3: 取った駒は相手の駒を外し、手番側の持駒を1枚増やす] [4: 打った駒は持駒を1枚減らして盤上に入れる],
//   引数: [network: 重み] [before: 指す前の局面（変更しない）] [move: 合法手] [accumulator: 指す前の値。指した後の値に書き換える],
//   戻り値: [],
//   副作用: [accumulator を書き換える],
//   エラー: [move が不正なら std::invalid_argument（Position::after_move と同じ）]
// }
void apply_move(const Network& network, const shogi::Position& before, const shogi::Move& move,
                Accumulator& accumulator);

// {
//   責務: [evaluate: 隠れ層の値から、手番側の視点のスコアを整数で求める],
//   処理: [1: 手番側と相手側の隠れ層を 0〜kActivationMax に丸める] [2: 出力重みとの内積にバイアスを足す] [3: kOutputDivisor で割り、±kEvalLimit に収める],
//   引数: [network: 重み] [accumulator: 隠れ層の値] [side_to_move: 手番],
//   戻り値: [score: 手番側の視点のスコア（大きいほど手番側に有利。絶対値は kEvalLimit 以下）],
//   副作用: [なし],
//   エラー: [なし]
// }
[[nodiscard]] int evaluate(const Network& network, const Accumulator& accumulator, shogi::Color side_to_move);

// {
//   責務: [evaluate_scalar: evaluate と同じ値を、AVX2 を使わないスカラーの経路で求める（基準値）],
//   処理: [1: 手番側と相手側の隠れ層を 0〜kActivationMax に丸める] [2: 出力重みとの内積を int64 で足す] [3: kOutputDivisor で割り、±kEvalLimit に収める],
//   引数: [network: 重み] [accumulator: 隠れ層の値] [side_to_move: 手番],
//   戻り値: [score: evaluate と同じ値（完全に一致する）],
//   副作用: [なし],
//   エラー: [なし]
// }
[[nodiscard]] int evaluate_scalar(const Network& network, const Accumulator& accumulator, shogi::Color side_to_move);

// {
//   責務: [simd_available: 実行中の CPU が AVX2 の出力経路を使えるかを返す],
//   処理: [1: コンパイラの組み込み判定で AVX2 の対応を調べる] [2: 対応していない・非 x86 のビルドは false],
//   引数: [なし],
//   戻り値: [available: AVX2 の経路を使えるなら true。false の時は evaluate もスカラーで動く],
//   副作用: [なし],
//   エラー: [なし]
// }
[[nodiscard]] bool simd_available();

// {
//   責務: [evaluate_position: 局面を全再計算してスコアを求める],
//   引数: [network: 重み] [position: 局面（変更しない）],
//   戻り値: [score: 手番側の視点のスコア],
//   副作用: [なし],
//   エラー: [refresh_accumulator と同じ]
// }
[[nodiscard]] int evaluate_position(const Network& network, const shogi::Position& position);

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
//   処理: [1: 識別文字列・版・寸法を確かめる] [2: 重みを読み、絶対値が kWeightLimit 以下か確かめる],
//   引数: [in: 読み込み元],
//   戻り値: [network: 読んだ重み],
//   副作用: [in を読む],
//   エラー: [識別文字列・版・寸法が違う、または途中で切れている、重みが範囲外なら std::runtime_error]
// }
[[nodiscard]] Network load_network(std::istream& in);

// {
//   責務: [NnueEvaluator: ユキムラの重みで局面を評価する alpha_beta::Evaluator の実装],
//   フィールド: [network_: 重みの参照（寿命は呼び出し側が保つ）]
//   補足: [汎用αβへ繋ぐ口で、葉ごとに全再計算する。実戦の手は差分更新の search_move（search.hpp）で選ぶ（#305）]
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
//   責務: [StopReason: 探索が終わった理由（深さ完了・ノード上限・締切・次の深さの見送り・取消・合法手なし）]
// }
enum class StopReason : std::uint8_t { depth, node_limit, hard_deadline, soft_budget, cancelled, no_legal_move };

// {
//   責務: [SearchFeatures: 個別に A/B する探索要素の有効・無効を保持する],
//   フィールド: [transposition_table: 置換表] [quiescence: 静止探索] [pvs: PVS] [aspiration: 狭い窓]
//   [late_move_reduction: 後ろの静かな手を浅く読む] [check_extension: 王手を1手延ばす],
//   補足: [LMR と王手延長は、同一計算量の A/B で勝ち越すまで既定で無効にする（#305）]
// }
struct SearchFeatures {
    bool transposition_table = true;
    bool quiescence = true;
    bool pvs = true;
    bool aspiration = true;
    bool late_move_reduction = false;
    bool check_extension = false;
};

// {
//   責務: [ChoiceResult: 1手の選択結果（手・評価値・完了した深さ・ノード数・選んだ帯）を保持する],
//   フィールド: [best_move: 最善手（合法手が無ければ空）] [score: 評価値（手番側の視点）] [depth_reached: 完了した深さ]
//   [nodes: 探索ノード数] [profile: 選んだ帯の名前] [stop_reason: 探索が終わった理由]
// }
struct ChoiceResult {
    std::optional<shogi::Move> best_move{};
    int score = 0;
    int depth_reached = 0;
    std::uint64_t nodes = 0;
    std::string_view profile{};
    StopReason stop_reason = StopReason::depth;
};

// {
//   責務: [choose_move: 応答時間の帯に応じたαβ探索で、ユキムラの1手を選ぶ],
//   処理: [1: 時間から帯を選ぶ] [2: search_move（差分更新の PVS）を帯の深さと締切で行う] [3: 完了した最大深さの結果を返す],
//   引数: [network: 重み] [position: 局面（変更しない）] [time_limit_ms: 応答時間（ミリ秒、1以上）]
//   [node_limit: 探索ノード数の上限（1以上。空なら SearchConfig の既定の上限）。同一計算量の比較で指定する]
//   [cancel: 取消の旗（nullptr 可）],
//   戻り値: [result: 選択結果],
//   副作用: [なし],
//   エラー: [time_limit_ms または指定した node_limit が 0 以下なら std::invalid_argument]
// }
[[nodiscard]] ChoiceResult choose_move(const Network& network, const shogi::Position& position,
                                       std::int64_t time_limit_ms,
                                       std::optional<std::int64_t> node_limit = std::nullopt,
                                       const std::atomic<bool>* cancel = nullptr);

// {
//   責務: [BenchmarkEntry: 固定局面1件の探索結果（完了した深さ・ノード数・経過時間）を保持する],
//   フィールド: [depth_reached: 完了した深さ] [nodes: 探索ノード数] [elapsed_us: 経過時間（マイクロ秒）]
// }
struct BenchmarkEntry {
    int depth_reached = 0;
    std::uint64_t nodes = 0;
    std::int64_t elapsed_us = 0;
};

// {
//   責務: [BenchmarkReport: 固定局面ベンチマークの集計（局面ごとの結果・平均の完了深さ・総ノード数・NPS）を保持する],
//   フィールド: [entries: 局面ごとの結果] [mean_depth: 完了した深さの平均] [total_nodes: 総ノード数]
//   [total_elapsed_us: 総経過時間（マイクロ秒）] [nodes_per_second: 総ノード数を総経過時間で割った毎秒の値（総経過時間が 0 なら 0）],
//   補足: [経過時間は実機に依存する。局面と完了深さは seed と件数と時間上限で決まる]
// }
struct BenchmarkReport {
    std::vector<BenchmarkEntry> entries{};
    double mean_depth = 0.0;
    std::uint64_t total_nodes = 0;
    std::int64_t total_elapsed_us = 0;
    double nodes_per_second = 0.0;
};

// {
//   責務: [make_fixed_positions: seed から合法手のランダムな進行で固定局面を作る（同じ seed と件数なら同じ局面）],
//   処理: [1: seed で乱数を作る] [2: 平手から plies 手まで合法手をランダムに指す] [3: 途中で合法手が尽きた局面は捨てる] [4: count 件そろえる],
//   引数: [seed: 乱数の種] [count: 件数（1以上）] [plies: 進める手数（1以上）],
//   戻り値: [positions: 固定局面],
//   副作用: [なし],
//   エラー: [count または plies が 0 以下なら std::invalid_argument],
//   補足: [教師データと同じ生成法。手製の局面を持たないため、局面の正しさを手で確かめる必要が無い（#305 の設計書「固定局面ベンチマーク」）]
// }
[[nodiscard]] std::vector<shogi::Position> make_fixed_positions(std::uint32_t seed, int count, int plies);

// {
//   責務: [run_fixed_position_benchmark: 固定局面を choose_move で探索し、完了した深さ・ノード数・NPS を集計する],
//   処理: [1: time_limit_ms を検査する] [2: make_fixed_positions で局面を作る] [3: 各局面を時間上限 time_limit_ms で choose_move する] [4: 結果と経過時間を集計する],
//   引数: [network: 重み] [seed: 局面の乱数の種] [count: 局面の件数（1以上）] [plies: 進める手数（1以上）]
//   [time_limit_ms: 1局面あたりの時間上限（ミリ秒、1以上）] [node_limit: 1局面あたりのノード数の上限（空なら汎用αβの既定）],
//   戻り値: [report: 集計結果],
//   副作用: [なし],
//   エラー: [count・plies・time_limit_ms・指定した node_limit が 0 以下なら std::invalid_argument],
//   補足: [A/B は同じ seed・件数・時間上限で比べる。時間上限で打ち切られた深さは完了していないので、完了深さで比べる（#305）]
// }
[[nodiscard]] BenchmarkReport run_fixed_position_benchmark(const Network& network, std::uint32_t seed, int count,
                                                           int plies, std::int64_t time_limit_ms,
                                                           std::optional<std::int64_t> node_limit = std::nullopt);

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

// 比較の最低局数（Issue #305 の統計判定の規則。差 0.05 を見分ける目安は約 386 局で、実装は 400 局。仮値 #305）。
inline constexpr int kMinComparisonGames = 400;

// {
//   責務: [ComparisonVerdict: 新版と旧版の比較の判定を表す。局数不足・新版が良い・新版が悪い・決められない の4通り],
//   補足: [局数不足の結果は採否の根拠にしない（Issue #305）]
// }
enum class ComparisonVerdict : std::uint8_t { insufficient_games, new_better, new_worse, undecided };

// {
//   責務: [ComparisonJudgement: 勝敗の集計から求めた勝率・95%信頼区間・判定を保持する],
//   フィールド: [games: 対局数（勝ち＋引き分け＋負け）] [win_rate: 勝率（勝ち1・引き分け0.5・負け0）]
//   [ci_low・ci_high: 勝率の95%信頼区間（Wilson のスコア区間。0以上1以下）] [verdict: 判定],
//   補足: [区間は勝率を二項分布の割合として求める。引き分けは0.5勝として数える（提案 #305）]
// }
struct ComparisonJudgement {
    int games = 0;
    double win_rate = 0.0;
    double ci_low = 0.0;
    double ci_high = 0.0;
    ComparisonVerdict verdict = ComparisonVerdict::insufficient_games;
};

// {
//   責務: [judge_comparison: 新版の対局結果を勝率の95%信頼区間で判定する（Issue #305 の統計判定の規則）],
//   処理: [1: 件数が負なら拒否する] [2: 対局数が 0 なら局数不足として返す] [3: 勝率と Wilson の95%信頼区間を求める]
//   [4: 対局数が kMinComparisonGames 未満なら局数不足] [5: 区間の下限が0.5を超えれば新版が良い、上限が0.5未満なら新版が悪い、それ以外は決められない],
//   引数: [wins: 新版の勝ち数] [draws: 引き分け数] [losses: 新版の負け数],
//   戻り値: [judgement: 集計・区間・判定],
//   副作用: [なし],
//   エラー: [いずれかの件数が負なら std::invalid_argument]
// }
[[nodiscard]] ComparisonJudgement judge_comparison(int wins, int draws, int losses);

// {
//   責務: [MatchOptions: 同一計算量の A/B 対局の条件を保持する],
//   フィールド: [games: 対局数（2以上の偶数。同じ開始局面を先後入れ替えて2局指す）] [seed: 開始局面の乱数の種]
//   [opening_plies: 開始局面まで進める手数（1以上）] [max_plies: 開始局面からの手数の上限（1以上。達したら引き分け）]
//   [time_limit_ms: 1手の時間上限（帯と深さの上限を決める）] [node_limit: 1手のノード数の上限]
//   [new_features・old_features: 新版側と旧版側の探索要素（探索要素の A/B に使う）]
//   [cancel: 取消の旗（nullptr 可。true になったら残りの対局を打ち切る）],
//   補足: [既定の 0 は未指定で、拒否する。呼び出し側が全ての値を決める。時間上限より先にノード上限で打ち切られる値にすると結果が再現する]
// }
struct MatchOptions {
    int games = 0;
    std::uint32_t seed = 0;
    int opening_plies = 0;
    int max_plies = 0;
    std::int64_t time_limit_ms = 0;
    std::int64_t node_limit = 0;
    SearchFeatures new_features{};
    SearchFeatures old_features{};
    const std::atomic<bool>* cancel = nullptr;
};

// {
//   責務: [MatchTally: 新版から見た勝ち・引き分け・負けの数を保持する],
//   フィールド: [wins: 勝ち数] [draws: 引き分け数] [losses: 負け数]
// }
struct MatchTally {
    int wins = 0;
    int draws = 0;
    int losses = 0;
};

// {
//   責務: [play_same_compute_match: 新版と旧版の重みを、同じノード数と時間上限で先後入れ替えて対局させる],
//   処理: [1: 条件を検査する] [2: games/2 個の開始局面を make_fixed_positions で作る] [3: 各局面で新版が先手と後手を1局ずつ指す]
//   [4: 合法手が無い側の負け、千日手（連続王手は王手側の負け）、手数上限の引き分けで終局する],
//   引数: [new_network: 新版の重み] [old_network: 旧版の重み] [options: 対局の条件],
//   戻り値: [tally: 新版から見た集計（judge_comparison に渡せる）],
//   副作用: [なし],
//   エラー: [games が2未満か奇数、その他の条件が 0 以下なら std::invalid_argument],
//   補足: [持将棋は判定せず、手数上限の引き分けに含める（#305）。取消した対局は数えない。League への登録と実対局は #517]
// }
[[nodiscard]] MatchTally play_same_compute_match(const Network& new_network, const Network& old_network,
                                                 const MatchOptions& options);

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

} // namespace kadoka::yukimura
