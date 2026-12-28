#pragma once

// {
//   責務: [流砂の番人（#372）の流れの状態・転換点・適合度・迷信・着手選択・履歴つき探索状態を提供する],
//   依存: [kadoka_shogi_core（Position・Move・合法手）] [kadoka_shogi_specialty（EpisodeState・FlowMeterParams）],
//   補足: [推論の入力は確定済みの履歴と現在の候補だけで、未来の結果は使わない]
// }

#include "kadoka/specialty/episode_state.hpp"
#include "kadoka/specialty/flow_meter.hpp"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace kadoka::specialty {

// {
//   責務: [FlowParams: 流れの判定と着手選択の設定をまとめる],
//   フィールド: [meter: 流れの値の係数] [eval_weight: 評価変化の寄与 #372] [neutral_band: 無風とみなす絶対値 #372] [window: 直近何手を見るか #372]
//               [surge: 転換点とする1手の変化量 #372] [blunder: 悪手とする評価低下量 #372] [torrent: 激流とする変動度 #372]
//               [lambda: 流れ適合度の重み #372] [mu: 迷信の重み #372]
// }
struct FlowParams {
    FlowMeterParams meter{};
    // 仮の値（Issue #372）
    double eval_weight{0.25};
    // 仮の値（Issue #372）
    double neutral_band{0.05};
    // 仮の値（Issue #372）
    std::size_t window{8};
    // 仮の値（Issue #372）
    double surge{0.25};
    // 仮の値（Issue #372）
    double blunder{0.3};
    // 仮の値（Issue #372）
    double torrent{0.15};
    // 仮の値（Issue #372）
    double lambda{0.2};
    // 仮の値（Issue #372）
    double mu{0.05};

    // {
    //   責務: [validate: 設定が有限で範囲内かを検査する],
    //   引数: [なし],
    //   戻り値: [なし],
    //   エラー: [NaN・Inf・負の値・window が0なら invalid_argument]
    // }
    void validate() const;
};

// {
//   責務: [MoveSignals: 1手から盤面だけで決まる信号を表す],
//   フィールド: [capture: 駒取り] [check: 王手] [promote: 成り] [drop: 打ち] [retreat: 自陣側への後退] [evasion: 王手からの回避]
//               [major_capture: 飛角（成り駒を含む）を取った] [piece: 動かした駒または打った駒の種類]
// }
struct MoveSignals {
    bool capture{false};
    bool check{false};
    bool promote{false};
    bool drop{false};
    bool retreat{false};
    bool evasion{false};
    bool major_capture{false};
    shogi::PieceType piece{shogi::PieceType::None};

    // {
    //   責務: [eventful: 駒取り・王手・成りのいずれかがあるかを返す],
    //   戻り値: [eventful: いずれかが真なら真]
    // }
    [[nodiscard]] bool eventful() const noexcept {
        return capture || check || promote;
    }
};

// {
//   責務: [signals_of: 合法手1つの信号を求める],
//   引数: [before: 指す前の局面] [move: 指し手（before の合法手）],
//   戻り値: [signals: 手の信号],
//   エラー: [不正なマスは Position の例外に従う]
// }
[[nodiscard]] MoveSignals signals_of(const shogi::Position& before, shogi::Move move);

// {
//   責務: [PlyRecord: 採用された1手の記録（信号は評価変化と分けて保持する）],
//   フィールド: [mover: 指した側] [signals: 盤面の信号] [eval_delta: 先手視点の評価変化（評価がなければ0）]
// }
struct PlyRecord {
    shogi::Color mover{shogi::Color::Black};
    MoveSignals signals{};
    double eval_delta{0.0};
};

// {
//   責務: [flow_timeline: 記録の列から各手の後の流れの値（先手視点・[-1,1]）を作る],
//   処理: [1: 直前の値を alpha で減衰し、手番側の信号の寄与と評価変化の寄与を加えて範囲に収める],
//   引数: [records: 記録の列] [params: 設定],
//   戻り値: [timeline: records と同じ長さの値の列]
// }
[[nodiscard]] std::vector<double> flow_timeline(const std::vector<PlyRecord>& records, const FlowParams& params);

// {
//   責務: [TurningPoint: 流れが変わった手を表す],
//   フィールド: [ply: 0始まりの手数] [cause: 原因の分類] [before_flow: 直前の値] [after_flow: 直後の値] [magnitude: 変化量の絶対値]
// }
struct TurningPoint {
    std::uint32_t ply{0};
    std::string cause{};
    double before_flow{0.0};
    double after_flow{0.0};
    double magnitude{0.0};
};

// {
//   責務: [detect_turning_points: 流れの向きの反転と急な変化を転換点として抽出する],
//   処理: [1: 直近の非無風の向きと逆の向きになった手を選ぶ] [2: 変化量が surge 以上の手も選ぶ] [3: 原因を手の信号と評価変化から分類する],
//   引数: [records: 記録の列] [params: 設定],
//   戻り値: [points: 手数の昇順の転換点]
// }
[[nodiscard]] std::vector<TurningPoint> detect_turning_points(const std::vector<PlyRecord>& records,
                                                              const FlowParams& params);

// {
//   責務: [FlowDirection: 視点の側から見た流れの向き],
//   フィールド: [Ours: 追い風] [Neutral: 無風] [Opponent: 向かい風]
// }
enum class FlowDirection { Ours, Neutral, Opponent };

// {
//   責務: [FlowState: 視点の側から見た流れの状態の契約],
//   フィールド: [direction: 向き] [value: 符号つきの値] [magnitude: 絶対値] [confidence: 直近の事象の割合] [persistence: 同じ向きが続く手数]
//               [volatility: 直近の平均変化量] [streak_length: 自分の連続事象数から相手の連続事象数を引いた値] [initiative: 直近の事象数の差の割合]
//               [comeback_pressure: 直近の最小値からの回復量] [collapse_risk: 直近の最大値からの下落量] [last_turning_point: 直近の転換点]
//               [narrative_tags: tailwind・headwind・calm・torrent・turned の表示用の札]
// }
struct FlowState {
    FlowDirection direction{FlowDirection::Neutral};
    double value{0.0};
    double magnitude{0.0};
    double confidence{0.0};
    std::uint32_t persistence{0};
    double volatility{0.0};
    int streak_length{0};
    double initiative{0.0};
    double comeback_pressure{0.0};
    double collapse_risk{0.0};
    std::optional<TurningPoint> last_turning_point{};
    std::vector<std::string> narrative_tags{};
};

// {
//   責務: [flow_state_of: 記録の列から視点の側の FlowState を作る],
//   引数: [records: 記録の列] [perspective: 視点の側] [params: 設定],
//   戻り値: [state: 流れの状態]
// }
[[nodiscard]] FlowState flow_state_of(const std::vector<PlyRecord>& records, shogi::Color perspective,
                                      const FlowParams& params);

// {
//   責務: [FlowHistory: 1局分の確定済み履歴を保持する対局状態（対局開始時に初期化する）],
//   フィールド: [records_: 手の記録] [last_eval_: 直前の先手視点の評価],
//   副作用: [on_game_start・on_transition・observe で内部状態を書き換える]
// }
class FlowHistory final : public EpisodeState {
  public:
    // {
    //   責務: [on_game_start: 履歴を消して初期化する],
    //   引数: [start: 開始局面（使わない）],
    //   戻り値: [なし]
    // }
    void on_game_start(const shogi::Position& start) override;

    // {
    //   責務: [on_transition: 評価なしで採用手を記録する],
    //   引数: [before: 指す前の局面] [move: 採用手] [after: 指した後の局面（使わない）],
    //   戻り値: [なし]
    // }
    void on_transition(const shogi::Position& before, shogi::Move move, const shogi::Position& after) override;

    // {
    //   責務: [observe: 採用手と、指した後の先手視点の評価（任意）を記録する],
    //   処理: [1: 評価が範囲内か確かめる] [2: 直前の評価があれば差を評価変化にする] [3: 記録を追加する],
    //   引数: [before: 指す前の局面] [move: 採用手] [black_eval: 指した後の先手視点の評価（[-1,1]）],
    //   戻り値: [なし],
    //   エラー: [評価が有限でないか範囲外なら invalid_argument]
    // }
    void observe(const shogi::Position& before, shogi::Move move, std::optional<double> black_eval);

    // {
    //   責務: [records: 手の記録を返す],
    //   戻り値: [records: 記録の列]
    // }
    [[nodiscard]] const std::vector<PlyRecord>& records() const noexcept {
        return records_;
    }

    // {
    //   責務: [digest: 流れに効く履歴の要約値（FNV-1a）を返す],
    //   戻り値: [digest: 同じ履歴なら同じ64bit値]
    // }
    [[nodiscard]] std::uint64_t digest() const noexcept;

  private:
    std::vector<PlyRecord> records_{};
    std::optional<double> last_eval_{};
};

// {
//   責務: [DecisionState: 局面と流れの履歴を合わせた探索状態のキー（置換表は局面だけで引かない）],
//   フィールド: [position: 局面のSFEN] [history_digest: 履歴の要約値]
// }
struct DecisionState {
    std::string position{};
    std::uint64_t history_digest{0};

    // {
    //   責務: [operator==: 局面と履歴の両方が同じかを比べる],
    //   引数: [a: 左辺] [b: 右辺],
    //   戻り値: [equal: 両方一致なら真]
    // }
    friend bool operator==(const DecisionState& a, const DecisionState& b) = default;
};

// {
//   責務: [decision_state: 局面と履歴から探索状態のキーを作る],
//   引数: [position: 局面] [history: 履歴],
//   戻り値: [state: 探索状態のキー]
// }
[[nodiscard]] DecisionState decision_state(const shogi::Position& position, const FlowHistory& history);

// {
//   責務: [flow_trajectory_score: 読み筋に沿った望ましい流れの割引和を求める（FlowTrajectorySearch の評価部）],
//   処理: [1: 履歴の写しに読み筋を順に加える] [2: 各手の後の視点側の流れを gamma の累乗で重み付けして足す],
//   引数: [history: 現在の履歴] [position: 現在の局面] [line: 合法手の列] [perspective: 視点の側] [gamma: 割引率 [0,1]] [params: 設定],
//   戻り値: [score: 割引和],
//   エラー: [gamma が範囲外なら invalid_argument]
// }
[[nodiscard]] double flow_trajectory_score(const FlowHistory& history, const shogi::Position& position,
                                           const std::vector<shogi::Move>& line, shogi::Color perspective, double gamma,
                                           const FlowParams& params);

// {
//   責務: [FlowMode: 流れに対する行動原理],
//   フィールド: [Continue: 流れを維持] [Neutral: 流れを使わない] [Reset: 流れを切る]
// }
enum class FlowMode { Continue, Neutral, Reset };

// {
//   責務: [flow_mode: 向きから行動原理を決める],
//   引数: [state: 流れの状態],
//   戻り値: [mode: 追い風は Continue・向かい風は Reset・無風は Neutral]
// }
[[nodiscard]] FlowMode flow_mode(const FlowState& state) noexcept;

// {
//   責務: [flow_compatibility: 候補手が行動原理に合う度合い（[-1,1]）を求める],
//   処理: [1: Continue は強制力の高い手を好む] [2: Reset は交換を最も好み、静かな手を次に好み、王手と成りの攻めを控える] [3: 値に流れの強さを掛ける],
//   引数: [state: 流れの状態] [signals: 候補手の信号],
//   戻り値: [compatibility: [-1,1]]
// }
[[nodiscard]] double flow_compatibility(const FlowState& state, const MoveSignals& signals) noexcept;

// {
//   責務: [Superstition: 合理的根拠の薄い信念の点数と根拠（盤面評価とは分けて記録する）],
//   フィールド: [score: 成立した信念の割合（[0,1]）] [reasons: 成立した信念の名前]
// }
struct Superstition {
    double score{0.0};
    std::vector<std::string> reasons{};
};

// {
//   責務: [superstition_of: 候補手に対する迷信を判定する],
//   処理: [1: 3回続けて良いことが起きた] [2: 同じ駒種が続けて活躍した] [3: 直前の勝負手が成功した] [4: 相手が続けて後退した] [5: 成立数を4で割る],
//   引数: [records: 記録の列] [mover: 手番] [signals: 候補手の信号],
//   戻り値: [superstition: 点数と根拠]
// }
[[nodiscard]] Superstition superstition_of(const std::vector<PlyRecord>& records, shogi::Color mover,
                                           const MoveSignals& signals);

// {
//   責務: [FlowCandidate: 選択の入力となる候補手],
//   フィールド: [move: 指し手] [signals: 信号] [board_value: 探索や評価器の値（手番視点・[-1,1]）]
// }
struct FlowCandidate {
    shogi::Move move{};
    MoveSignals signals{};
    double board_value{0.0};
};

// {
//   責務: [FlowCandidateScore: 候補1手の内訳（GUI と検査に使う）],
//   フィールド: [compatibility: 流れ適合度] [superstition: 迷信] [total: 合計点]
// }
struct FlowCandidateScore {
    double compatibility{0.0};
    Superstition superstition{};
    double total{0.0};
};

// {
//   責務: [FlowDecision: 選択の結果と理由],
//   フィールド: [selected: 選んだ添字（なければ nullopt）] [off_selected: 流れを使わない時の添字] [mode: 行動原理] [state: 使った流れの状態]
//               [scores: 調べた候補の内訳] [stop_reason: selected・no_candidates・cancelled・budget]
// }
struct FlowDecision {
    std::optional<std::size_t> selected{};
    std::optional<std::size_t> off_selected{};
    FlowMode mode{FlowMode::Neutral};
    FlowState state{};
    std::vector<FlowCandidateScore> scores{};
    std::string stop_reason{};
};

// {
//   責務: [FlowLimits: 選択の予算と取消を表す],
//   フィールド: [max_candidates: 調べる候補の上限（0は無制限）] [cancelled: 真を返すと打ち切る関数（空なら取消なし）]
// }
struct FlowLimits {
    std::size_t max_candidates{0};
    std::function<bool()> cancelled{};
};

// {
//   責務: [select_flow_move: 与えた流れの状態で候補を採点して選ぶ（同点は先の候補）],
//   処理: [1: 取消と予算を確かめる] [2: total = board_value + lambda*適合度 + mu*迷信 を求める] [3: 最大の候補と、board_value 最大の候補を記録する],
//   引数: [candidates: 候補] [state: 流れの状態] [records: 迷信の判定に使う記録] [mover: 手番] [params: 設定] [limits: 予算と取消],
//   戻り値: [decision: 選択の結果],
//   エラー: [設定が不正、または board_value が範囲外なら invalid_argument]
// }
[[nodiscard]] FlowDecision select_flow_move(const std::vector<FlowCandidate>& candidates, const FlowState& state,
                                            const std::vector<PlyRecord>& records, shogi::Color mover,
                                            const FlowParams& params, const FlowLimits& limits = {});

// {
//   責務: [choose_flow_move: 局面の合法手を作って流れに従う1手を選ぶ（Core との接続）],
//   処理: [1: 合法手と信号を作る] [2: 評価関数で board_value を得る] [3: 履歴の流れで選ぶ],
//   引数: [position: 現在の局面] [history: 対局状態] [evaluate: 指した後の局面を手番視点で評価する関数] [params: 設定] [limits: 予算と取消],
//   戻り値: [decision と合法手: 終局では stop_reason が no_candidates],
//   エラー: [evaluate が空、または範囲外の値なら invalid_argument]
// }
[[nodiscard]] std::pair<FlowDecision, std::vector<FlowCandidate>>
choose_flow_move(const shogi::Position& position, const FlowHistory& history,
                 const std::function<double(const shogi::Position&)>& evaluate, const FlowParams& params,
                 const FlowLimits& limits = {});

} // namespace kadoka::specialty
