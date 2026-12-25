#pragma once

/* {"責務": "順次受理の学習部品を提供する。対局結果から判定の下限と合法手の順序を世代ごとに更新し、信頼区間の下限で採用を絞る。純粋版（学習なし）の判定は変えない", "依存": ["kadoka_shogi_sequential_accept（SequentialAcceptOptions と OrderMethod）"]} */

#include "kadoka/sequential_accept/sequential_accept_selector.hpp"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>

namespace kadoka::sequential_accept {

/* {"責務": "LearnedSettings: 学習で更新する設定（世代番号・下限・候補順・seed）を保持する", "フィールド": {"generation": "世代番号（0始まり。1世代ごとに1増える）", "accept_threshold": "判定の下限（根の視点）", "order": "候補順の方式", "seed": "OrderMethod::Shuffled の seed（それ以外では0）"}} */
struct LearnedSettings {
    int generation = 0;
    int accept_threshold = 0;
    OrderMethod order = OrderMethod::Canonical;
    std::uint64_t seed = 0;
};

/* {"責務": "GameEnd: 対局の終わり方を表す。勝敗への換算は score_of で行う", "値": {"Mate": "詰みで終局（勝敗を数える）", "Resign": "投了で終局（勝敗を数える）", "Sennichite": "千日手で終局（引き分けとして数える）", "MoveLimit": "手数上限で終局（引き分けとして数える）", "IllegalMove": "違法手で終局（結果に数えず件数を記録する）", "Exception": "例外で終局（結果に数えず件数を記録する）"}} */
enum class GameEnd {
    Mate,
    Resign,
    Sennichite,
    MoveLimit,
    IllegalMove,
    Exception,
};

/* {"責務": "GameRecord: 1局の結果を保持する", "フィールド": {"end": "対局の終わり方", "candidate_won": "候補側が勝ったならtrue（引き分けや無効な対局では使わない）"}} */
struct GameRecord {
    GameEnd end = GameEnd::Mate;
    bool candidate_won = false;
};

/* {"責務": "TrainingOptions: 1世代の対局数・採用の信頼係数・候補の作り方の範囲を保持する", "フィールド": {"games_per_generation": "1世代の対局数（1以上。既定200。仮値 #322）", "z": "信頼区間の係数（正の値。既定1.96で95%。仮値 #322）", "threshold_step": "偶数世代に下限を動かす量（1以上。既定1。仮値 #322）", "threshold_limit": "下限の絶対値の上限（0以上。既定500。仮値 #322）"}} */
struct TrainingOptions {
    std::size_t games_per_generation = 200;
    double z = 1.96;
    int threshold_step = 1;
    int threshold_limit = 500;
};

/* {"責務": "GateReason: 候補を採用したか、採用しなかった理由を表す", "値": {"Adopted": "採用した（有効な対局の得点の信頼区間の下限が0.5を超えた）", "NoChange": "候補が現在の設定と同じで、対局していない", "TooFewGames": "有効な対局が2局未満で、判定できない", "LowerBoundNotAboveHalf": "信頼区間の下限が0.5以下"}} */
enum class GateReason {
    Adopted,
    NoChange,
    TooFewGames,
    LowerBoundNotAboveHalf,
};

/* {"責務": "GenerationReport: 1世代の結果（候補・採用の有無・件数・統計）を保持する", "フィールド": {"candidate": "この世代で試した候補", "next": "世代の終わりの設定（採用なら候補、不採用なら現在の設定。世代番号は1増える）", "adopted": "候補を採用したならtrue", "reason": "採用・不採用の理由", "counted": "勝敗または引き分けとして数えた局数", "invalid_games": "違法手と例外で数えなかった局数", "mean_score": "有効な対局の得点の平均（勝ち1・引き分け0.5・負け0）", "lower_bound": "得点の平均の信頼区間の下限"}} */
struct GenerationReport {
    LearnedSettings candidate{};
    LearnedSettings next{};
    bool adopted = false;
    GateReason reason = GateReason::NoChange;
    std::size_t counted = 0;
    std::size_t invalid_games = 0;
    double mean_score = 0.0;
    double lower_bound = 0.0;
};

/* {"責務": "MatchFn: 候補と現在の設定で1局を指し、結果を返す対局の口。実際の対局の実行は呼び出し側が持つ", "引数": {"candidate": "候補の設定", "current": "現在の設定", "game_index": "世代内の対局番号（0始まり。先後の割り当てに使える）"}, "戻り値": {"record": "1局の結果"}, "副作用": "対局の実行（呼び出し側の責務）", "エラー": "例外を投げた時は Exception として数える"} */
using MatchFn =
    std::function<GameRecord(const LearnedSettings& candidate, const LearnedSettings& current, std::size_t game_index)>;

/* {"責務": "initial_settings: 純粋版の既定設定から、学習の初期設定（世代0）を作る", "処理": ["1: 設定の下限・順序・seedを写す", "2: 世代番号を0にする"], "引数": {"options": "基にする設定（通常は pure_options）"}, "戻り値": {"settings": "学習の初期設定"}, "副作用": "なし", "エラー": "なし"} */
[[nodiscard]] LearnedSettings initial_settings(const SequentialAcceptOptions& options);

/* {"責務": "apply_settings: 学習した設定を判定用の設定へ反映する。判定中の設定は変えず、新しい設定を返す", "処理": ["1: 基の設定を複製する", "2: 下限・順序・seed だけを差し替える"], "引数": {"base": "基の判定設定", "settings": "学習した設定"}, "戻り値": {"options": "反映後の判定設定"}, "副作用": "なし", "エラー": "なし"} */
[[nodiscard]] SequentialAcceptOptions apply_settings(const SequentialAcceptOptions& base,
                                                     const LearnedSettings& settings);

/* {"責務": "score_of: 1局の結果を候補側の得点に換算する", "処理": ["1: 詰みと投了は勝ちを1、負けを0にする", "2: 千日手と手数上限は0.5にする", "3: 違法手と例外は得点なしにする"], "引数": {"record": "1局の結果"}, "戻り値": {"score": "得点（数えない時はnullopt）"}, "副作用": "なし", "エラー": "なし"} */
[[nodiscard]] std::optional<double> score_of(const GameRecord& record);

/* {"責務": "propose_candidate: 現在の設定と世代番号から、この世代で試す候補を決定的に作る", "処理": ["1: 偶数の世代は下限を ±step（方向は世代ごとに交互）し、±limit の範囲に収める", "2: 奇数の世代は順序の方式を正準順・逆順・seed付き順の順に一つ進め、seed付き順の seed は世代番号にする", "3: 候補の世代番号は現在の世代番号と同じにする"], "引数": {"current": "現在の設定", "options": "学習の設定"}, "戻り値": {"candidate": "候補の設定（現在と同じなら変化なし）"}, "副作用": "なし", "エラー": "なし"} */
[[nodiscard]] LearnedSettings propose_candidate(const LearnedSettings& current, const TrainingOptions& options);

/* {"責務": "train_generation: 1世代分の対局で候補を試し、信頼区間の下限で採用するかを決める。明示的に呼んだ時だけ動く", "処理": ["1: 設定を検証し、候補を作る", "2: 候補が現在と同じなら対局せず不採用にする", "3: games_per_generation 局を match で指し、違法手と例外は件数だけ数える", "4: 有効な対局の得点の平均と信頼区間の下限を求める", "5: 下限が0.5を超えた時だけ候補を採用し、世代番号を1増やす"], "引数": {"current": "現在の設定", "options": "学習の設定", "match": "対局の口"}, "戻り値": {"report": "1世代の結果"}, "副作用": "match を games_per_generation 回呼ぶ（対局の実行）", "エラー": "設定が不正ならinvalid_argument"} */
[[nodiscard]] GenerationReport train_generation(const LearnedSettings& current, const TrainingOptions& options,
                                                const MatchFn& match);

/* {"責務": "checkpoint_to_text: 学習した設定を版番号付きのテキストにする", "処理": ["1: 先頭行の名前、version 1、世代番号・下限・順序・seedの行を書く"], "引数": {"settings": "学習した設定"}, "戻り値": {"text": "チェックポイントの本文"}, "副作用": "なし", "エラー": "なし"} */
[[nodiscard]] std::string checkpoint_to_text(const LearnedSettings& settings);

/* {"責務": "checkpoint_from_text: チェックポイントの本文を読む。版が違う、項目が欠ける、余分な行がある時は読まない", "処理": ["1: 先頭行の名前と version 1 を確かめる", "2: 4つの項目を順に読み、値の範囲を確かめる", "3: 余分な行があれば拒否する"], "引数": {"text": "チェックポイントの本文"}, "戻り値": {"settings": "読み込んだ設定"}, "副作用": "なし", "エラー": "読めない時は invalid_argument"} */
[[nodiscard]] LearnedSettings checkpoint_from_text(const std::string& text);

} // namespace kadoka::sequential_accept
