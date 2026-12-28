#pragma once

/* {"責務": "誰かのメモ帳（#441）の訓練時の探索循環（select→replay→explore→update）を予算と seed 付きで繰り返す runner と、ablation の切替・計測を提供する。実戦では呼ばない", "依存": ["memo_archive", "memo_position"]} */

#include "kadoka/memo/memo_archive.hpp"
#include "kadoka/memo/memo_position.hpp"
#include "kadoka/position.hpp"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <set>
#include <string>
#include <vector>

namespace kadoka::memo {

/* {"責務": "Rng: seed から決定的な64bit値を作る。処理系に依存する分布を使わない", "フィールド": {"state": "内部状態"}} */
struct Rng {
    std::uint64_t state = 0;

    /* {"責務": "next: 次の64bit値を返す（splitmix64）", "引数": {}, "戻り値": "64bit値", "副作用": "state を進める"} */
    std::uint64_t next();

    /* {"責務": "below: 0 以上 bound 未満の添字を返す", "引数": {"bound": "1 以上の上限"}, "戻り値": "添字", "副作用": "state を進める"} */
    std::size_t below(std::size_t bound);
};

/* {"責務": "Policy: 局面の合法手（USI、昇順、1件以上）から1手の添字を返す方策。自分側と相手側の両方に使う", "引数": {"position": "局面", "moves": "合法手", "rng": "乱数"}, "戻り値": "選んだ添字"} */
using Policy = std::function<std::size_t(const kadoka::shogi::Position& position, const std::vector<std::string>& moves,
                                         Rng& rng)>;

/* {"責務": "uniformPolicy: 合法手から一様に選ぶ方策を返す", "引数": {}, "戻り値": "方策", "副作用": "なし"} */
Policy uniformPolicy();

/* {"責務": "capturePolicy: 駒を取る手があればその中から、無ければ全体から一様に選ぶ方策を返す（異種の相手として使う）", "引数": {}, "戻り値": "方策", "副作用": "なし"} */
Policy capturePolicy();

/* {"責務": "legalUsiMoves: 局面の合法手を USI の昇順で返す", "引数": {"position": "局面"}, "戻り値": "合法手", "副作用": "なし"} */
std::vector<std::string> legalUsiMoves(const kadoka::shogi::Position& position);

/* {"責務": "ExplorationMode: 同じ予算で比べる探索の方式", "値": {"Full": "重み付きの再訪（本方式）", "UniformReturn": "archive から一様に再訪（ランダム）", "NoveltyOnly": "新規性が最大の代表だけへ再訪", "NoArchive": "毎回起点から探索し、発見は計測にだけ使う", "NoReturn": "再訪せず前回の終点から続け、終局したら起点へ戻る"}} */
enum class ExplorationMode { Full, UniformReturn, NoveltyOnly, NoArchive, NoReturn };

/* {"責務": "ExplorationConfig: 探索の設定。数値の既定はすべて仮の値（#441）で、pilot 後に固定する", "フィールド": {"initial_sfen": "起点の局面", "source": "記録の由来", "mode": "探索の方式", "seed": "乱数の seed", "move_budget": "適用する着手の総数の上限（再生の着手も数える）", "rollout_depth": "1回の探索で進める手数の上限", "opponent_policy_version": "相手方策の版", "provenance": "出典と生成方法"}} */
struct ExplorationConfig {
    std::string initial_sfen{};
    RecordSource source = RecordSource::SelfGenerated;
    ExplorationMode mode = ExplorationMode::Full;
    std::uint64_t seed = 0;
    std::uint64_t move_budget = 2000; // 仮の値（#441）
    std::uint32_t rollout_depth = 8;  // 仮の値（#441）
    std::uint32_t opponent_policy_version = 1;
    std::string provenance = "self-play";
};

/* {"責務": "FailureKind: 失敗ページの区分。反例・打切り・低成果を混ぜない", "値": {"ReplayMismatch": "再生の照合に失敗（反例）", "BudgetCutoff": "予算による打切り（到達不能ではない）", "LowOutcome": "自分側の負けで終わった"}} */
enum class FailureKind { ReplayMismatch, BudgetCutoff, LowOutcome };

/* {"責務": "FailurePage: 失敗した経路1件", "フィールド": {"kind": "区分", "trajectory": "起点からの着手列"}} */
struct FailurePage {
    FailureKind kind = FailureKind::BudgetCutoff;
    std::vector<std::string> trajectory{};
};

/* {"責務": "ExplorationLedger: 再開に必要な探索の台帳", "フィールド": {"tried": "完全な履歴鍵ごとの試した着手（未試行の応答の判定に使う）", "failures": "失敗ページ"}} */
struct ExplorationLedger {
    std::map<std::string, std::set<std::string>> tried{};
    std::vector<FailurePage> failures{};
};

/* {"責務": "StopReason: runner の停止理由", "値": {"BudgetExhausted": "着手の予算を使い切った", "Cancelled": "取消された", "NoLegalMoves": "起点に合法手が無い"}} */
enum class StopReason { BudgetExhausted, Cancelled, NoLegalMoves };

/* {"責務": "ExplorationReport: 1回の実行の計測。cell 数は同じ抽象化の版の中でだけ比べる", "フィールド": {"stop_reason": "停止理由", "abstraction_version": "抽象化の版", "rollouts": "探索の回数", "replay_moves": "再生に使った着手数", "explore_moves": "探索に使った着手数", "return_attempts": "再訪の試行", "return_successes": "再訪の成功", "new_cells": "新しい cell の発見数", "improved": "既存 cell の改善代表の数", "duplicates": "重複（支配された候補）の数", "discovered_cells": "この実行で通った異なる cell の数（方式に依存しない coverage）", "trace": "固有の trace（再訪先と結果の行）"}} */
struct ExplorationReport {
    StopReason stop_reason = StopReason::BudgetExhausted;
    std::uint32_t abstraction_version = kAbstractionVersion;
    std::uint64_t rollouts = 0;
    std::uint64_t replay_moves = 0;
    std::uint64_t explore_moves = 0;
    std::uint64_t return_attempts = 0;
    std::uint64_t return_successes = 0;
    std::uint64_t new_cells = 0;
    std::uint64_t improved = 0;
    std::uint64_t duplicates = 0;
    std::size_t discovered_cells = 0;
    std::vector<std::string> trace{};
};

/* {"責務": "revisitWeight: Full の再訪の重み。未試行の応答、訪問回数、到達難度、新規性、成果、費用を組み合わせる（係数は仮の値、#441）", "引数": {"record": "代表"}, "戻り値": "正の重み", "副作用": "なし"} */
double revisitWeight(const CellRecord& record);

/* {"責務": "runExploration: 予算を使い切るまで 選択→再生・照合→探索→更新 を繰り返す。両側の手は方策が決め、相手側は opponent が合法手から応答する", "引数": {"archive": "更新する archive", "ledger": "更新する台帳", "config": "設定", "agent": "自分側（起点の手番側）の方策", "opponent": "相手側の方策", "cancelled": "取消の問合せ（空なら取消なし）"}, "戻り値": "計測と trace", "エラー": "不正な起点、rollout_depth が 0、方策の添字が範囲外なら std::invalid_argument", "副作用": "archive と ledger を更新する"} */
ExplorationReport runExploration(Archive& archive, ExplorationLedger& ledger, const ExplorationConfig& config,
                                 const Policy& agent, const Policy& opponent,
                                 const std::function<bool()>& cancelled = {});

/* {"責務": "countReachable: 固定の再訪セットのうち、再生と照合に成功する件数を返す（方策更新や圧縮による忘却の監視）", "引数": {"initial_sfen": "起点", "revisit_set": "固定の代表"}, "戻り値": "成功した件数", "副作用": "なし"} */
std::size_t countReachable(const std::string& initial_sfen, const std::vector<CellRecord>& revisit_set);

} // namespace kadoka::memo
