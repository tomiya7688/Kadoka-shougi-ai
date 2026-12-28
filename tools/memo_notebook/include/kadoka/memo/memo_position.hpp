#pragma once

/* {"責務": "誰かのメモ帳（#441）の局面側の部品。Core の局面から抽象化版1の粗い鍵を作り、棋譜の再生（replay）と訓練専用のスナップショットで局面・履歴・手番を復元して照合する", "依存": ["kadoka_shogi_core", "memo_history_key"]} */

#include "kadoka/memo/memo_archive.hpp"
#include "kadoka/position.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace kadoka::memo {

/* {"責務": "kAbstractionVersion: coarseKeyOf の抽象化の版。特徴の定義を変えたら増やす"} */
inline constexpr std::uint32_t kAbstractionVersion = 1;

/* {"責務": "coarseKeyOf: 局面から抽象化版1の粗い鍵を作る。同一性や勝敗の証明には使わない", "処理": ["手番", "先手玉と後手玉の区域（3x3）", "各側の駒台の駒種の有無（ビット列）", "各側の盤上の玉以外の駒数を 3x3 区域ごとに段階化（0 / 1 / 2-3 / 4以上）", "各側の成駒数と敵陣の駒数の段階（攻守構造の代理）", "進行度の段階（手数）"], "引数": {"position": "局面"}, "戻り値": "固定順の特徴列を持つ粗い鍵", "副作用": "なし", "補足": "段階の区切りと進行度の幅は仮の値（#441）。戦型の分類は含めない"} */
CoarseCellKey coarseKeyOf(const kadoka::shogi::Position& position);

/* {"責務": "ReplayedState: 再生で得た局面・履歴・完全な履歴鍵を保持する", "フィールド": {"history": "初期局面から現在局面までの局面列（千日手の判定に使う）", "moves": "適用した着手列（USI）", "key": "完全な履歴鍵"}} */
struct ReplayedState {
    std::vector<kadoka::shogi::Position> history{};
    std::vector<std::string> moves{};
    ExactHistoryKey key{};
};

/* {"責務": "replayTrajectory: 初期局面から着手列を Core の合法手で一手ずつ再生する", "引数": {"initial_sfen": "開始局面", "moves": "USI の着手列"}, "戻り値": "再生した状態", "エラー": "不正な SFEN、または合法でない着手があれば std::invalid_argument を投げる", "副作用": "なし"} */
ReplayedState replayTrajectory(const std::string& initial_sfen, const std::vector<std::string>& moves);

/* {"責務": "advanceState: 再生済みの状態を合法手1手だけ進める（経路全体の合法手判定をやり直さない）", "引数": {"state": "現在の状態", "move": "USI の着手"}, "戻り値": "進めた状態", "エラー": "合法でなければ std::invalid_argument", "副作用": "なし"} */
ReplayedState advanceState(const ReplayedState& state, const std::string& move);

/* {"責務": "verifyReplay: 代表を再生し、完全な履歴鍵（局面・履歴・手番を含む）と粗い鍵が記録と一致するかを照合する", "引数": {"initial_sfen": "開始局面", "record": "照合する代表"}, "戻り値": "一致すれば true。再生できない場合も false", "副作用": "なし"} */
bool verifyReplay(const std::string& initial_sfen, const CellRecord& record);

/* {"責務": "Snapshot: 訓練専用の局面スナップショット。履歴を持たないため単独では使わず、到達可能性の証明にもしない", "フィールド": {"sfen": "局面の SFEN", "key": "保存時の完全な履歴鍵"}} */
struct Snapshot {
    std::string sfen{};
    ExactHistoryKey key{};
};

/* {"責務": "snapshotOf: 再生済みの状態から訓練用のスナップショットを作る", "引数": {"state": "再生した状態"}, "戻り値": "スナップショット", "副作用": "なし"} */
Snapshot snapshotOf(const ReplayedState& state);

/* {"責務": "verifySnapshot: スナップショットの局面と鍵が、着手列の再生結果と一致するかを照合する", "引数": {"initial_sfen": "開始局面", "moves": "着手列", "snapshot": "照合するスナップショット"}, "戻り値": "一致すれば true", "副作用": "なし"} */
bool verifySnapshot(const std::string& initial_sfen, const std::vector<std::string>& moves, const Snapshot& snapshot);

} // namespace kadoka::memo
