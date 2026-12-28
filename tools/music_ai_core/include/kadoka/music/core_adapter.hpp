#pragma once

/*
{
  "責務": { "core_adapter": "将棋 Core（#217）の履歴・合法手・終局判定を音楽 AI（#362）の Sonifier・採点・探索へつなぐ" },
  "依存": ["kadoka_shogi_core", "kadoka_shogi_music_sonifier"],
  "補足": ["取消は結果を捨てる。同じ局面列・予算・seed・版なら同じ着手になる"]
}
*/

#include "kadoka/music/music_evaluator.hpp"
#include "kadoka/music/music_guard.hpp"
#include "kadoka/position.hpp"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace kadoka::music {

// 音楽探索の版。探索の結果が変わる変更で上げる
inline constexpr int kMusicSearchVersion = 1;

// { "責務": { "MusicScorer": "音列を 0〜1000 の点にする交換可能な評価器（学習型モデルの接続口。#362）" } }
using MusicScorer = std::function<int(std::span<const MusicNote>)>;

// { "責務": { "ShogiScorer": "指定局面の手番側から見た将棋の評価値を返す（NearEqual だけが使う。#217）" } }
using ShogiScorer = std::function<int(const shogi::Position&)>;

// { "責務": { "GameEnd": "対局内の終了状態を表す" }, "値": { "Ongoing": "継続", "Checkmate": "詰み", "NoLegalMoves": "詰み以外の指し手なし", "Repetition": "千日手（連続王手を含む）" } }
enum class GameEnd { Ongoing, Checkmate, NoLegalMoves, Repetition };

// { "責務": { "GuardMode": "将棋側の制約の強さを表す" }, "値": { "PureMusic": "MusicScore のみ", "WithSurvival": "相手の即詰みを許す手を除く", "NearEqual": "将棋評価が最善に近い手だけから選ぶ" } }
enum class GuardMode { PureMusic, WithSurvival, NearEqual };

// { "責務": { "Aggregate": "先の手順の点のまとめ方" }, "値": { "Mean": "期待値（既定）", "Best": "最大値" } }
enum class Aggregate { Mean, Best };

// { "責務": { "StopReason": "探索が終わった理由" }, "値": { "Completed": "全て探索", "Terminal": "終局", "NodeBudget": "節点の上限", "Cancelled": "取消" } }
enum class StopReason { Completed, Terminal, NodeBudget, Cancelled };

/*
{
  "責務": { "MusicGame": "局面の履歴・MoveEvent・音列・差分更新の状態を対局内で保持する" },
  "フィールド": {
    "positions_": "初期局面からの局面列（千日手の判定に使う）",
    "moves_": "指した手",
    "notes_": "指した手の音",
    "state_": "rule-based 採点の差分状態"
  }
}
*/
class MusicGame {
  public:
    // { "責務": { "MusicGame": "開始局面・プリセット・採点設定から空の対局を作る" }, "引数": ["start: 開始局面", "preset: 写像", "config: 採点設定"], "エラー": ["設定が不正なら std::invalid_argument"] }
    MusicGame(const shogi::Position& start, const SonifierPreset& preset, const EvaluatorConfig& config);

    // { "責務": { "play": "合法手を1手進め、音を追加する" }, "引数": ["move: 指す手"], "戻り値": ["合法でなければ false（状態は変えない）"] }
    bool play(const shogi::Move& move);

    // { "責務": { "end": "現在の終了状態を返す" }, "戻り値": ["GameEnd"] }
    GameEnd end() const;

    // { "責務": { "position": "現在の局面を返す" }, "戻り値": ["現在の局面"] }
    const shogi::Position& position() const {
        return positions_.back();
    }
    // { "責務": { "positions": "局面の履歴を返す" }, "戻り値": ["開始局面からの局面列"] }
    const std::vector<shogi::Position>& positions() const {
        return positions_;
    }
    // { "責務": { "moves": "指した手を返す" }, "戻り値": ["手の列"] }
    const std::vector<shogi::Move>& moves() const {
        return moves_;
    }
    // { "責務": { "notes": "音列を返す" }, "戻り値": ["音の列"] }
    const std::vector<MusicNote>& notes() const {
        return notes_;
    }
    // { "責務": { "state": "差分採点の状態を返す" }, "戻り値": ["MusicState"] }
    const MusicState& state() const {
        return state_;
    }
    // { "責務": { "preset": "使用中のプリセットを返す" }, "戻り値": ["プリセット"] }
    const SonifierPreset& preset() const {
        return preset_;
    }

  private:
    // 写像の値
    SonifierPreset preset_;
    // 局面の履歴
    std::vector<shogi::Position> positions_;
    // 指した手
    std::vector<shogi::Move> moves_;
    // 音の列
    std::vector<MusicNote> notes_;
    // 差分採点の状態
    MusicState state_;
};

/*
{
  "責務": { "to_move_event": "Core の合法手を Sonifier の入力へ変換する" },
  "引数": ["position: 指す前の局面", "move: 合法手", "ply: 対局内の手数（1始まり）"],
  "戻り値": ["MoveEvent"],
  "エラー": ["盤面に移動元の駒が無い等は std::invalid_argument"]
}
*/
MoveEvent to_move_event(const shogi::Position& position, const shogi::Move& move, int ply);

/*
{
  "責務": { "SearchConfig": "音楽探索の設定（予算・seed・制約）" },
  "フィールド": {
    "depth": "読む手数（1以上。相手の手も音になる）",
    "width": "2手目以降の各局面で調べる応手数の上限。超える時は seed で抽出する（0 は全て）",
    "node_budget": "節点の上限（0 は無制限）",
    "seed": "応手の抽出の seed",
    "aggregate": "手順の点のまとめ方",
    "mode": "将棋側の制約",
    "near_equal_margin": "NearEqual で最善との差として許す将棋評価値",
    "degeneracy_penalty": "退化を検出した手順から引く点（0 は無効）",
    "degeneracy": "退化のしきい値",
    "scorer": "交換する評価器。空なら rule-based の差分採点",
    "shogi_scorer": "NearEqual の将棋評価。無ければ NearEqual は拒否",
    "cancelled": "真を返すと打ち切る"
  }
}
*/
struct SearchConfig {
    int depth = 1;
    std::size_t width = 8; // #362 既定値は実測後に確定する
    std::size_t node_budget = 0;
    std::uint64_t seed = 0;
    Aggregate aggregate = Aggregate::Mean;
    GuardMode mode = GuardMode::PureMusic;
    int near_equal_margin = 100;  // #362 既定値は実測後に確定する
    int degeneracy_penalty = 300; // #362 既定値は実測後に確定する
    DegeneracyConfig degeneracy;
    MusicScorer scorer;
    ShogiScorer shogi_scorer;
    std::function<bool()> cancelled;
};

// { "責務": { "CandidateTrace": "候補1つの固有 trace" }, "フィールド": { "move": "候補手", "score": "集約点", "lines": "採点した手順数", "components": "候補を1手追加した時の rule-based 成分", "degenerate": "候補を1手追加した音列の退化", "allowed": "将棋側の制約を通ったか" } }
struct CandidateTrace {
    shogi::Move move;
    int score = 0;
    std::size_t lines = 0;
    MusicScoreBreakdown components;
    bool degenerate = false;
    bool allowed = true;
};

// { "責務": { "SearchResult": "着手・停止理由・固有 trace" }, "フィールド": { "move": "選んだ手（終局・取消で評価が無ければ空）", "score": "選んだ手の集約点", "stop": "停止理由", "nodes": "展開した節点数", "candidates": "候補ごとの trace" } }
struct SearchResult {
    std::optional<shogi::Move> move;
    int score = 0;
    StopReason stop = StopReason::Completed;
    std::size_t nodes = 0;
    std::vector<CandidateTrace> candidates;
};

/*
{
  "責務": { "search_music_move": "全合法手を音楽の点で比べて選ぶ単手・多手の音楽探索" },
  "処理": [
    "1: 終局なら手を選ばない",
    "2: 制約（即詰みの回避・将棋評価の近さ）で候補を絞る。全て外れる場合は全候補に戻す",
    "3: 候補ごとに depth 手まで読み、葉の点（退化の減点後）を集約する",
    "4: 点が最大の手を選ぶ。同点は合法手の順で先頭"
  ],
  "引数": ["game: 対局（変更しない）", "config: 設定"],
  "戻り値": ["SearchResult。予算切れ・取消では評価済みの候補から選ぶ"],
  "エラー": ["depth<1、NearEqual で shogi_scorer が無い場合は std::invalid_argument"]
}
*/
SearchResult search_music_move(const MusicGame& game, const SearchConfig& config);

} // namespace kadoka::music
