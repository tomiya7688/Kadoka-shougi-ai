#pragma once

/*
{
  "責務": { "research": "自己対局実験・報酬の抜け穴の検査・曲と棋力のベンチマーク・Pure 登録・trace/WAV 出力を提供する（#362）" },
  "依存": ["kadoka/music/core_adapter.hpp"]
}
*/

#include "kadoka/music/core_adapter.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace kadoka::music {

// { "責務": { "PureEntry": "Pure/Reference の登録1件（#317 の全体 Registry への接続口）" }, "フィールド": { "id": "識別子", "component": "AI 作成で使う部品名", "available": "この版で実行できるか" } }
struct PureEntry {
    std::string_view id;
    std::string_view component;
    bool available;
};

// { "責務": { "pure_music_entries": "Pure/Reference の一覧を返す" }, "戻り値": ["5件。学習型は学習データが無いため available=false（#362）"] }
std::span<const PureEntry> pure_music_entries();

// { "責務": { "held_out_evaluator_config": "選択に使わない検査用の重み（学習型の held-out 評価器までの代わり。#362）" }, "戻り値": ["採点設定"] }
EvaluatorConfig held_out_evaluator_config();

// { "責務": { "HackingReport": "報酬の抜け穴の指標（log 用）" }, "フィールド": { "primary": "選択に使う評価の点", "held_out": "別の重みの点", "gap": "primary - held_out", "degeneracy": "退化の検査", "suspicious": "退化、または gap が閾値超" } }
struct HackingReport {
    int primary = 0;
    int held_out = 0;
    int gap = 0;
    DegeneracyReport degeneracy;
    bool suspicious = false;
};

// { "責務": { "assess_reward_hacking": "音列を複数の評価器と退化検出で調べる" }, "引数": ["notes: 音列", "gap_threshold: 疑う差（既定値は #362）"], "戻り値": ["HackingReport"] }
HackingReport assess_reward_hacking(std::span<const MusicNote> notes, int gap_threshold = 200);

// { "責務": { "GameRecord": "自己対局1局の記録" }, "フィールド": { "moves": "指した手", "notes": "音列", "positions": "局面の SFEN（手数欄なし）", "end": "終了状態（Ongoing は手数上限か取消）" } }
struct GameRecord {
    std::vector<shogi::Move> moves;
    std::vector<MusicNote> notes;
    std::vector<std::string> positions;
    GameEnd end = GameEnd::Ongoing;
};

// { "責務": { "run_self_play": "先後とも音楽探索で1局を指す" }, "引数": ["start: 開始局面", "config: 探索設定（手ごとに seed+手数）", "max_plies: 手数上限"], "戻り値": ["GameRecord"] }
GameRecord run_self_play(const shogi::Position& start, const SearchConfig& config, std::size_t max_plies);

// { "責務": { "BenchmarkSummary": "曲側の指標の集計" }, "フィールド": { "games": "局数", "mean_music": "rule-based の平均", "mean_held_out": "別の重みの平均", "degenerate_permille": "退化した局の千分率", "mean_plies": "平均手数", "unique_positions": "異なる局面数" } }
struct BenchmarkSummary {
    std::size_t games = 0;
    int mean_music = 0;
    int mean_held_out = 0;
    int degenerate_permille = 0;
    std::size_t mean_plies = 0;
    std::size_t unique_positions = 0;
};

// { "責務": { "summarize_games": "対局記録から曲の指標を集計する" }, "引数": ["games: 記録"], "戻り値": ["BenchmarkSummary（空なら全て 0）"] }
BenchmarkSummary summarize_games(std::span<const GameRecord> games);

// { "責務": { "ParetoPoint": "設定1つの曲の点と棋力（棋力は呼び出し側の対局評価で測る。#217）" } }
struct ParetoPoint {
    double music = 0.0;
    double strength = 0.0;
};

// { "責務": { "pareto_front": "曲と棋力の両方で支配されない点の番号を返す" }, "引数": ["points: 点の列"], "戻り値": ["入力順の番号"] }
std::vector<std::size_t> pareto_front(std::span<const ParetoPoint> points);

// { "責務": { "trace_to_json": "探索の trace を可視化用の JSON 1行にする（#323 の GUI への接続口）" }, "引数": ["result: 探索結果"], "戻り値": ["JSON 文字列。手は USI 表記"] }
std::string trace_to_json(const SearchResult& result);

// { "責務": { "encode_wav": "音列を正弦波の 16bit モノラル WAV にする" }, "引数": ["notes: 音列", "tempo_bpm: テンポ（四分音符 480 ticks）", "sample_rate: 標本化周波数"], "戻り値": ["バイト列。範囲外の値や10分超は std::nullopt"] }
std::optional<std::vector<std::uint8_t>> encode_wav(std::span<const MusicNote> notes, int tempo_bpm = 120,
                                                    int sample_rate = 22050);

} // namespace kadoka::music
