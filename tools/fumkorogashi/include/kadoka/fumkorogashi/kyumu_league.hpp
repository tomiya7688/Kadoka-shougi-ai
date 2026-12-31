#pragma once

// フンコロガシ（Issue #342）の対抗集団・対局・benchmark・指標・可視化データ・stress test 局面。

#include "kadoka/fumkorogashi/kyumu_board.hpp"

#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace kadoka::fumkorogashi {

/* { "責務": "対局者の接続口。局面・履歴・seed から着手を返す（Registry の AI もこの形で繋ぐ）" } */
using Policy = std::function<std::optional<shogi::Move>(const shogi::Position&, const std::vector<shogi::Position>&,
                                                        std::uint32_t)>;

/* { "責務": "Anti-Bougyoku population の戦い方（Issue #342 の §11）" } */
enum class AntiKind : std::uint8_t {
    ContinuousCheck,
    SacrificeCheck,
    RetreatLaneCut,
    EscortRemoval,
    LongRangeTargeting,
    MatingNet,
    KingIsolation,
    FakeCorridor,
    ForwardKingTrap
};

/* { "責務": "population の全種類" } */
inline constexpr std::array<AntiKind, 9> kAntiPopulation{
    AntiKind::ContinuousCheck, AntiKind::SacrificeCheck,     AntiKind::RetreatLaneCut,
    AntiKind::EscortRemoval,   AntiKind::LongRangeTargeting, AntiKind::MatingNet,
    AntiKind::KingIsolation,   AntiKind::FakeCorridor,       AntiKind::ForwardKingTrap};

/* { "責務": "戦い方の識別名を返す", "引数": { "kind": "種類" }, "戻り値": "anti_..." } */
std::string_view anti_id(AntiKind kind);

/* { "責務": "棒玉殺しの方策を作る", "処理": ["即詰みを優先する", "それ以外は駒得と種類ごとの目的の和が最大の手を指す"], "引数": { "kind": "種類" }, "戻り値": "方策。重みは実測前の仮値（#342）" } */
Policy make_anti_policy(AntiKind kind);

/* { "責務": "対局の終わり方" } */
enum class MatchEnd : std::uint8_t {
    Checkmate,
    Declaration,
    Repetition,
    PerpetualCheck,
    PlyLimit,
    IllegalMove,
    Resign
};

/* { "責務": "対局の結果と履歴", "フィールド": { "winner": "勝者（引き分けは空）", "end": "終わり方", "entering_king_win": "勝者の玉が敵陣にある勝ち", "history": "初期局面からの局面" } } */
struct MatchRecord {
    std::optional<shogi::Color> winner{};
    MatchEnd end = MatchEnd::PlyLimit;
    bool entering_king_win = false;
    std::vector<shogi::Position> history{};
};

/* { "責務": "Core の終局判定で1局指す", "引数": { "black": "先手", "white": "後手", "start": "初期局面", "max_plies": "手数の上限", "seed": "seed" }, "戻り値": "記録" } */
MatchRecord play_match(const Policy& black, const Policy& white, const shogi::Position& start, int max_plies,
                       std::uint32_t seed);

/* { "責務": "データの分類（Issue #342 の §15）" } */
enum class DatasetBucket : std::uint8_t {
    Entry,
    Rolling,
    Escorted,
    FrontKing,
    Contact,
    CheckStorm,
    Trapped,
    Retreat,
    SecondAdvance,
    MateEscape,
    Descendant,
    OutsideControl
};

/* { "責務": "局面を1つの bucket に分類する", "引数": { "position": "局面", "color": "フンコロガシ側", "history": "履歴の要約" }, "戻り値": "bucket" } */
DatasetBucket classify_bucket(const shogi::Position& position, shogi::Color color, const KingHistory& history);

/* { "責務": "分類付きの局面", "フィールド": { "sfen": "局面", "bucket": "分類", "source": "生成元（provenance）" } } */
struct LabeledPosition {
    std::string sfen{};
    DatasetBucket bucket = DatasetBucket::OutsideControl;
    std::string source{};
};

/* { "責務": "フンコロガシが負けた対局の終盤を hard dataset にする", "引数": { "record": "対局", "color": "フンコロガシ側", "source": "相手の識別名", "tail": "末尾の局面数" }, "戻り値": "負けでなければ空" } */
std::vector<LabeledPosition> hard_positions(const MatchRecord& record, shogi::Color color, std::string_view source,
                                            std::size_t tail = 8);

/* { "責務": "Merry Slime の stress test 用に珍しい玉位置（段数3以上）の局面を重複なく集める", "引数": { "records": "対局", "color": "フンコロガシ側" }, "戻り値": "分類付き局面（Merry Slime への接続は #16）" } */
std::vector<LabeledPosition> stress_positions(std::span<const MatchRecord> records, shogi::Color color);

/* { "責務": "Issue #342 の §16 の対局指標", "フィールド": { "max_forward": "最大段数", "front_duration": "段数4以上の割合", "active_king": "能動価値の平均", "escort_coverage": "護衛率の平均", "corridor_rate": "敵陣への経路がある割合", "check_tax": "CheckTax の平均", "checks_received": "被王手", "checks_survived": "被王手後も対局が続いた数", "retreats": "後退の回数", "retreat_correctness": "後退のうち後で元の段数を超えた割合", "second_advance_success": "再前進が敵陣へ届いた割合", "trapped_rate": "逃げ場なしの割合", "catastrophic_mate": "詰まされて負け", "entered": "敵陣へ入った", "rare_coverage": "玉が踏んだ升の割合" } } */
struct MatchMetrics {
    int max_forward = 0;
    double front_duration = 0.0;
    double active_king = 0.0;
    double escort_coverage = 0.0;
    double corridor_rate = 0.0;
    double check_tax = 0.0;
    int checks_received = 0;
    int checks_survived = 0;
    int retreats = 0;
    double retreat_correctness = 0.0;
    double second_advance_success = 0.0;
    double trapped_rate = 0.0;
    bool catastrophic_mate = false;
    bool entered = false;
    double rare_coverage = 0.0;
};

/* { "責務": "1局の指標を求める", "引数": { "record": "対局", "color": "フンコロガシ側" }, "戻り値": "指標" } */
MatchMetrics measure_match(const MatchRecord& record, shogi::Color color);

/* { "責務": "詰み危険などの予測の較正誤差（Brier score）を返す", "引数": { "predictions": "確率", "outcomes": "実際（0か1）" }, "戻り値": "平均二乗誤差", "エラー": "空・長さ不一致・範囲外なら std::invalid_argument" } */
double calibration_error(std::span<const double> predictions, std::span<const int> outcomes);

/* { "責務": "勝敗と Elo 差と入玉の内訳", "フィールド": { "wins": "勝", "losses": "敗", "draws": "分", "entering_wins": "入玉勝ち", "normal_wins": "通常勝ち", "elo": "得点率から換算した Elo 差" } } */
struct Score {
    int wins = 0;
    int losses = 0;
    int draws = 0;
    int entering_wins = 0;
    int normal_wins = 0;
    double elo = 0.0;
};

/* { "責務": "先後を入れ替えて対局を重ね、subject の成績を求める", "引数": { "subject": "対象", "opponent": "相手", "start": "初期局面", "pairs": "先後の組の数", "max_plies": "手数の上限", "seed": "seed" }, "戻り値": "成績", "エラー": "pairs か max_plies が1未満なら std::invalid_argument" } */
Score run_series(const Policy& subject, const Policy& opponent, const shogi::Position& start, int pairs, int max_plies,
                 std::uint32_t seed);

/* { "責務": "Constrained Supremacy の結果", "フィールド": { "constrained": "棒玉制約の相手ごとの成績", "general": "無制約の相手との成績（Absolute Strength）", "general_gap": "無制約との Elo 差（正は不足）", "supreme": "全制約相手に勝ち越し" } } */
struct SupremacyReport {
    std::vector<Score> constrained{};
    Score general{};
    double general_gap = 0.0;
    bool supreme = false;
};

/* { "責務": "制約相手と無制約相手を分けて測る", "引数": { "subject": "対象", "constrained": "棒玉制約の相手", "general": "無制約の相手", "start": "初期局面", "pairs": "組の数", "max_plies": "手数の上限", "seed": "seed" }, "戻り値": "結果" } */
SupremacyReport run_constrained_supremacy(const Policy& subject, std::span<const Policy> constrained,
                                          const Policy& general, const shogi::Position& start, int pairs, int max_plies,
                                          std::uint32_t seed);

/* { "責務": "#323 の Oddball 表示用データを JSON にする", "処理": ["玉の軌跡・状態・回廊・護衛・王手・詰み危険・能動価値を手ごとに出す", "成績があれば Elo と General Gap を加える"], "引数": { "record": "対局", "color": "フンコロガシ側", "report": "任意の benchmark 結果" }, "戻り値": "JSON 文字列（GUI への接続は #323）" } */
std::string visualization_json(const MatchRecord& record, shogi::Color color,
                               const std::optional<SupremacyReport>& report = std::nullopt);

} // namespace kadoka::fumkorogashi
