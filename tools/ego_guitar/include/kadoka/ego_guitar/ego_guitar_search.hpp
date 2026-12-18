#pragma once

// {
//   責務: [エゴギターマシーンの根候補選択（Gumbel）・Sequential Halving・PUCT比較用ベースライン・予算配分・バッチ計画・公式AI manifest を、ゲーム非依存の純粋ロジックとして提供する],
//   依存: [標準ライブラリのみ]
// }

#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace kadoka::ego_guitar {

// {
//   責務: [StopReason: 探索を止めた理由を表す],
//   値: [completed: 予定の予算を使い切った] [budget_exhausted: 予算が0だった] [deadline: 期限に達した] [cancelled: 取消要求があった] [no_candidates: 合法手の候補が無かった]
// }
enum class StopReason { completed, budget_exhausted, deadline, cancelled, no_candidates };

// {
//   責務: [stop_reason_name: 停止理由の表示名を返す],
//   処理: [1: 列挙値に対応する英小文字の名前を返す],
//   引数: [reason: 停止理由],
//   戻り値: [name: 停止理由の名前],
//   副作用: [なし],
//   エラー: [なし]
// }
std::string stop_reason_name(StopReason reason);

// {
//   責務: [CancelToken: 別スレッドから探索の取消を要求する共有フラグを提供する],
//   処理: [1: request で取消フラグを立てる] [2: requested で取消フラグを読む]
//   フィールド: [flag_: 取消要求の有無（atomic。複数スレッドから読み書き可能）]
// }
class CancelToken {
  public:
    // {
    //   責務: [request: 取消を要求する],
    //   処理: [1: 取消フラグを真にする],
    //   引数: [なし],
    //   戻り値: [],
    //   副作用: [requested の結果が真になる],
    //   エラー: [なし]
    // }
    void request() noexcept;

    // {
    //   責務: [requested: 取消が要求されたかを返す],
    //   処理: [1: 取消フラグを読む],
    //   引数: [なし],
    //   戻り値: [requested: 要求があれば真],
    //   副作用: [なし],
    //   エラー: [なし]
    // }
    [[nodiscard]] bool requested() const noexcept;

  private:
    std::atomic<bool> flag_{false};
};

// {
//   責務: [SearchControl: 探索の期限と取消の入力をまとめる],
//   処理: [1: 期限に達したら探索を止める] [2: 取消が要求されたら探索を止める],
//   フィールド: [deadline: 打ち切り時刻（省略時は期限なし）] [cancel: 取消トークン（省略可。寿命は呼び出し側が持つ）]
// }
struct SearchControl {
    std::optional<std::chrono::steady_clock::time_point> deadline;
    const CancelToken* cancel = nullptr;
};

struct BatchLimits;

// {
//   責務: [GumbelConfig: Gumbel根選択とSequential Halvingの設定値を保持する（初期値は設定化し、固定値にしない）],
//   処理: [1: 候補数・救済枠・Gumbel尺度・完成Qの重みを既定値で持つ],
//   フィールド: [candidate_count: 根候補数の目標（既定 32。訓練局面の tune で 16 を上回ったため選択。量の確定は #498）] [quota: 事前確率に依らず Gumbel 値だけで追加する救済候補数（既定 2。仮値 #498）] [gumbel_scale: Gumbel雑音の尺度（既定 1。仮値 #498）] [c_visit: 完成Qの重み c_visit（既定 50。原典照合まで仮値 #498）] [c_scale: 完成Qの重み c_scale（既定 1。原典照合まで仮値 #498）] [final_gumbel_noise: 最終手の選択に Gumbel 雑音を含めるか（既定 true。論文の標準。false は教師手一致率が上がるが自己対局の強さが下がるため採らない）]
// }
struct GumbelConfig {
    std::size_t candidate_count = 32;
    std::size_t quota = 2;
    double gumbel_scale = 1.0;
    double c_visit = 50.0;
    double c_scale = 1.0;
    bool final_gumbel_noise = true;
};

// {
//   責務: [RootEvidence: 根候補1手分の探索証拠（Expert I/F の候補情報）を保持する],
//   フィールド: [index: 根の合法手の添字] [prior: 事前確率] [gumbel: 今回の Gumbel 雑音] [visits: 訪問回数] [mean_q: 完成Q（訪問0なら根の評価値で補完）] [score: 最終スコア] [evaluated: 評価対象に入ったか（予算不足で外れた候補は false。劣位とは確定しない）]
// }
struct RootEvidence {
    std::size_t index = 0;
    double prior = 0.0;
    double gumbel = 0.0;
    std::uint64_t visits = 0;
    double mean_q = 0.0;
    double score = 0.0;
    bool evaluated = false;
};

// {
//   責務: [SearchResult: 探索の結果（選んだ手・候補証拠・停止理由・使用量）を保持する],
//   処理: [1: 選んだ手と候補一覧を返す] [2: 停止理由と使用したシミュレーション数を返す] [3: 信頼度の目安を返す],
//   フィールド: [selected: 選んだ根の合法手の添字（候補が無ければ空）] [candidates: 候補証拠（スコアの降順）] [stop_reason: 停止理由] [simulations_used: 使ったシミュレーション数] [evaluate_calls: 評価関数（推論）の呼び出し回数。逐次なら simulations_used と同じ] [completed_rounds: 完了した Sequential Halving の round 数] [fallback_used: 評価が無く事前確率とGumbelで決めたか] [confidence: 選んだ手の訪問割合（仮。#498）] [marginal_value_estimate: 追加予算の価値の粗い目安（仮。1 - confidence。#498）]
// }
struct SearchResult {
    std::optional<std::size_t> selected;
    std::vector<RootEvidence> candidates;
    StopReason stop_reason = StopReason::no_candidates;
    std::uint64_t simulations_used = 0;
    std::uint64_t evaluate_calls = 0;
    std::size_t completed_rounds = 0;
    bool fallback_used = false;
    double confidence = 0.0;
    double marginal_value_estimate = 1.0;
};

// {
//   責務: [SimulateFn: 根の合法手1つに対して1回のシミュレーションを行い、根の手番側から見た評価値を返す],
//   引数: [index: 根の合法手の添字]
//   戻り値: [value: 根の手番側視点の評価値（有限で -1 以上 1 以下。終局は ±1）],
//   副作用: [呼び出し側の探索木を更新してよい],
//   エラー: [範囲外の評価値は探索側で invalid_argument]
// }
using SimulateFn = std::function<double(std::size_t index)>;

// {
//   責務: [BatchSimulateFn: 根の合法手の添字の列を、1回の推論呼び出しでまとめて評価する（推論器への接続点）],
//   処理: [1: 与えられた順に1回ずつのシミュレーションを行う] [2: 順序どおりの評価値の列を返す],
//   引数: [indices: 根の合法手の添字の列（順序を保つ。空は呼ばれない）],
//   戻り値: [values: indices と同じ長さの評価値の列（各要素は根の手番側視点で有限・-1 以上 1 以下）],
//   副作用: [呼び出し側の探索木を更新してよい],
//   エラー: [長さが違う・範囲外の値は探索側で invalid_argument]
// }
using BatchSimulateFn = std::function<std::vector<double>(std::span<const std::size_t> indices)>;

// {
//   責務: [GumbelRootSearch: Gumbel根候補選択と Sequential Halving で予算を有望候補へ集中させる根探索を提供する],
//   処理: [1: 事前確率と固定seedのGumbel雑音で候補を選ぶ] [2: 救済枠と強制候補を加える] [3: 予算を round ごとに配分し半数ずつ絞る] [4: 期限・取消を見て途中結果を返す],
//   フィールド: [config_: 設定値]
// }
class GumbelRootSearch {
  public:
    // {
    //   責務: [GumbelRootSearch: 設定を指定して作る],
    //   処理: [1: 候補数が1以上か確かめる] [2: 尺度・重みが有限で非負か確かめる],
    //   引数: [config: 設定値],
    //   戻り値: [search: 作った探索器],
    //   副作用: [なし],
    //   エラー: [候補数0・尺度や重みが不正なら invalid_argument]
    // }
    explicit GumbelRootSearch(GumbelConfig config);

    // {
    //   責務: [search: 根の合法手から有望な手を選ぶ（Gumbel候補選択と Sequential Halving）],
    //   処理: [1: 事前確率と根の評価値を検証する] [2: 固定seedのGumbel雑音で候補を選び、強制候補と救済枠を加える] [3: 予算が候補数未満なら候補を縮小する] [4: round ごとに予算を配分し、半数に絞る] [5: 期限・取消・予算切れで停止し、完了 round の生き残りから選ぶ],
    //   引数: [priors: 根の合法手ごとの事前確率（有限・非負。合計は1でなくてよい）] [forced: 必ず候補に入れる手の添字（戦術救済用。重複可）] [root_value: 根の評価値（有限で -1 以上 1 以下。未訪問の完成Qの補完に使う）] [budget: 使うシミュレーション数の上限] [seed: Gumbel雑音の再現seed] [simulate: 1回のシミュレーション] [control: 期限と取消]
    //   戻り値: [result: 選んだ手・候補証拠・停止理由],
    //   副作用: [simulate を呼ぶ],
    //   エラー: [不正な事前確率・評価値・範囲外の添字・simulate が範囲外の値を返した場合は invalid_argument]
    // }
    [[nodiscard]] SearchResult search(std::span<const double> priors, std::span<const std::size_t> forced,
                                      double root_value, std::uint64_t budget, std::uint64_t seed,
                                      const SimulateFn& simulate, const SearchControl& control = {}) const;

    // {
    //   責務: [search_batched: search と同じ探索を、推論をまとめて行う版で実行する（adaptive batching の接続点）],
    //   処理: [1: search と同じ候補選択・予算配分を行う] [2: 訪問の順序は変えず、plan_batch が決めた大きさ（上限 limits.max_batch）ごとに推論を呼ぶ] [3: 期限・取消は推論の呼び出しごとに確かめる],
    //   引数: [priors: 根の合法手ごとの事前確率] [forced: 必ず候補に入れる手の添字] [root_value: 根の評価値] [budget: 使うシミュレーション数の上限] [seed: Gumbel雑音の再現seed] [simulate_batch: まとめた推論] [limits: バッチ上限と最大待ち] [latency_ms: 推論1回の遅延の見積もり（ミリ秒。待ち時間の計算に使う）] [control: 期限と取消],
    //   戻り値: [result: search と同じ形の結果（evaluate_calls に推論の回数）],
    //   副作用: [simulate_batch を呼ぶ],
    //   エラー: [search と同じ入力エラー。simulate_batch の戻りの長さ違い・範囲外の値は invalid_argument]
    // }
    [[nodiscard]] SearchResult search_batched(std::span<const double> priors, std::span<const std::size_t> forced,
                                              double root_value, std::uint64_t budget, std::uint64_t seed,
                                              const BatchSimulateFn& simulate_batch, const BatchLimits& limits,
                                              double latency_ms, const SearchControl& control = {}) const;

    // {
    //   責務: [config: 設定値を返す],
    //   戻り値: [config: 設定値の参照],
    //   副作用: [なし],
    //   エラー: [なし]
    // }
    [[nodiscard]] const GumbelConfig& config() const noexcept;

  private:
    GumbelConfig config_;
};

// {
//   責務: [PuctRootBaseline: 同じ入出力の PUCT（UCB型の事前確率重み付き）根探索を、Gumbel方式との比較用に提供する],
//   処理: [1: 完成Qと事前確率の探索項で1回ずつ選ぶ] [2: 訪問回数の最も多い手を選ぶ],
//   フィールド: [exploration_: PUCT の探索係数 c（0以上の有限値）]
// }
class PuctRootBaseline {
  public:
    // {
    //   責務: [PuctRootBaseline: 探索係数を指定して作る],
    //   引数: [exploration: 探索係数 c（0以上の有限値）],
    //   戻り値: [baseline: 作った比較対象],
    //   副作用: [なし],
    //   エラー: [cが負または非有限なら invalid_argument]
    // }
    explicit PuctRootBaseline(double exploration);

    // {
    //   責務: [search: PUCT で予算分のシミュレーションを配分し、訪問の最も多い手を選ぶ],
    //   処理: [1: 入力を検証する] [2: 各回で完成Q + c * prior * sqrt(N) / (1 + n) の最大を選ぶ] [3: 期限・取消で停止する] [4: 訪問最大の手を選ぶ],
    //   引数: [priors: 根の合法手ごとの事前確率] [root_value: 根の評価値] [budget: 使うシミュレーション数の上限] [simulate: 1回のシミュレーション] [control: 期限と取消],
    //   戻り値: [result: 選んだ手・候補証拠・停止理由],
    //   副作用: [simulate を呼ぶ],
    //   エラー: [不正な入力は invalid_argument]
    // }
    [[nodiscard]] SearchResult search(std::span<const double> priors, double root_value, std::uint64_t budget,
                                      const SimulateFn& simulate, const SearchControl& control = {}) const;

  private:
    double exploration_;
};

// {
//   責務: [BudgetPolicy: 局面の難しさから探索予算を決める範囲と重みを保持する（重みは仮値。#498）],
//   処理: [1: 難しさを重み付きで足す] [2: 最小と最大の間に線形に写す],
//   フィールド: [min_budget: 簡単な局面の予算（既定 10）] [max_budget: 難しい局面の予算（既定 256）] [entropy_weight: 正規化エントロピーの重み（既定 0.5）] [gap_weight: 上位候補差の小ささの重み（既定 0.3）] [uncertainty_weight: 価値の不確かさの重み（既定 0.2）] [tactical_bonus: 戦術指標があるときの加点（既定 0.5）]
// }
struct BudgetPolicy {
    std::uint64_t min_budget = 10;
    std::uint64_t max_budget = 256;
    double entropy_weight = 0.5;
    double gap_weight = 0.3;
    double uncertainty_weight = 0.2;
    double tactical_bonus = 0.5;
};

// {
//   責務: [BudgetSignals: 局面の難しさを表す入力を保持する],
//   フィールド: [normalized_entropy: 事前確率のエントロピーを合法手数の対数で割った値（0〜1）] [top_gap: 上位2手の事前確率の差（0〜1）] [value_uncertainty: 価値の不確かさ（0〜1）] [tactical: 戦術指標があるか]
// }
struct BudgetSignals {
    double normalized_entropy = 0.0;
    double top_gap = 0.0;
    double value_uncertainty = 0.0;
    bool tactical = false;
};

// {
//   責務: [allocate_budget: 局面の難しさから探索予算（シミュレーション数）を決める],
//   処理: [1: 入力の範囲を検証する] [2: 難しさを重み付きで足し、1で頭打ちにする] [3: 最小と最大の間に線形に写し、整数に丸める],
//   引数: [signals: 局面の入力] [policy: 予算の範囲と重み],
//   戻り値: [budget: シミュレーション数（min_budget 以上 max_budget 以下）],
//   副作用: [なし],
//   エラー: [入力が範囲外・非有限、または min_budget > max_budget なら invalid_argument]
// }
std::uint64_t allocate_budget(const BudgetSignals& signals, const BudgetPolicy& policy);

// {
//   責務: [BatchLimits: NN推論バッチの上限と最大待ち時間を保持する（既定値は仮値。#498）],
//   フィールド: [max_batch: バッチ上限（既定 32）] [max_wait_ms: 最大待ち時間（既定 2.0 ms）]
// }
struct BatchLimits {
    std::size_t max_batch = 32;
    double max_wait_ms = 2.0;
};

// {
//   責務: [BatchSignals: バッチ計画の入力（待機中のノード数・推論の遅延・残り時間）を保持する],
//   フィールド: [pending_nodes: 待機中のノード数] [latency_ms: 1バッチの推論遅延（ms）] [remaining_ms: 残り時間（ms。0以下なら待たない）]
// }
struct BatchSignals {
    std::size_t pending_nodes = 0;
    double latency_ms = 0.0;
    double remaining_ms = 0.0;
};

// {
//   責務: [BatchPlan: 次に推論するバッチの大きさと待ち時間を保持する],
//   フィールド: [batch_size: バッチの大きさ（1以上）] [wait_ms: 追加で待つ時間（ms）]
// }
struct BatchPlan {
    std::size_t batch_size = 1;
    double wait_ms = 0.0;
};

// {
//   責務: [plan_batch: 待機ノード数と残り時間からバッチの大きさと待ち時間を決める（残り時間が少ないほど待たない）],
//   処理: [1: 入力を検証する] [2: 待機数を1以上 max_batch 以下に収める] [3: 残り時間の一部と推論遅延の一部のうち小さい方を待ち時間とし、max_wait_ms で頭打ちにする],
//   引数: [signals: 入力] [limits: 上限],
//   戻り値: [plan: バッチ計画],
//   副作用: [なし],
//   エラー: [入力が負または非有限、max_batch が0なら invalid_argument]
// }
BatchPlan plan_batch(const BatchSignals& signals, const BatchLimits& limits);

// {
//   責務: [EgoGuitarManifest: 公式AI「エゴギターマシーン」の構成と対象範囲を宣言する manifest],
//   フィールド: [id: 公式AIの識別子] [display_name: 表示名] [version: 版] [issue: 対応する Issue] [official: 公式個体か] [generic_preset_reference: 汎用 Preset 側の参照（#302）] [components: 使う部品の名前] [budget_points: 評価する simulation 数] [time_bands: 評価する時間帯の名前]
// }
struct EgoGuitarManifest {
    std::string id;
    std::string display_name;
    std::string version;
    std::string issue;
    bool official = true;
    std::string generic_preset_reference;
    std::vector<std::string> components;
    std::vector<std::uint64_t> budget_points;
    std::vector<std::string> time_bands;
};

// {
//   責務: [default_manifest: 既定の公式 manifest（v1）を返す],
//   処理: [1: Issue #312 の部品・simulation 点・時間帯を並べる],
//   引数: [なし],
//   戻り値: [manifest: 既定の manifest],
//   副作用: [なし],
//   エラー: [なし]
// }
EgoGuitarManifest default_manifest();

// {
//   責務: [validate_manifest: manifest の必須項目と値の範囲を検証する],
//   処理: [1: 識別子・版・Issue が空でないか確かめる] [2: 公式個体で汎用Preset参照が無いときは拒否する] [3: 部品・時間帯が空でなく、simulation 点が昇順で正の値か確かめる],
//   引数: [manifest: 検証する manifest],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [不正なら invalid_argument]
// }
void validate_manifest(const EgoGuitarManifest& manifest);

} // namespace kadoka::ego_guitar
