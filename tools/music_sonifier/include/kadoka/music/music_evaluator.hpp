#pragma once

/*
{
  "責務": {
    "music_evaluator": "音列（MusicNote）を規則で採点する rule-based MusicEvaluator と、手ごとに差分更新する MusicState を提供する"
  },
  "依存": ["kadoka/music/sonifier.hpp"],
  "補足": [
    "採点は整数（0〜1000）で行い、同じ音列なら必ず同じ点になる",
    "重みと係数の既定値は #362 で実測後に確定する。確定までは既定値として扱う",
    "学習型の評価器（learned Music Model）、人間の選好、reward hacking の検知は含まない"
  ]
}
*/

#include "kadoka/music/sonifier.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <span>
#include <string>

namespace kadoka::music {

// 採点の満点（各成分と合計の上限）
inline constexpr int kMusicScoreMax = 1000;

// 同じ音がこの数以上連続した音を反復とみなす（既定値は #362）
inline constexpr int kDegenerateRunThreshold = 3;

// 跳躍とみなす半音数の上限（オクターブを超える跳躍は大きな跳躍として減点する。#362）
inline constexpr int kBigLeapSemitones = 12;

/*
{
  "責務": { "EvaluatorConfig": "採点の重みと主音の音度を表す" },
  "フィールド": {
    "tonic_pitch_class": "終止の判定に使う主音の音度（0〜11）",
    "weight_coherence": "音程の滑らかさの重み",
    "weight_repetition": "同音反復の少なさの重み",
    "weight_motif": "動機の再現（同音反復ではない3音の再出現）の重み",
    "weight_cadence": "終わりの音が主音かの重み"
  },
  "補足": ["重みの和は kMusicScoreMax（1000）でなければならない。既定値は #362 で確定する"]
}
*/
struct EvaluatorConfig {
    int tonic_pitch_class = 0;
    int weight_coherence = 300;  // #362 既定値は実測後に確定する
    int weight_repetition = 300; // #362 既定値は実測後に確定する
    int weight_motif = 200;      // #362 既定値は実測後に確定する
    int weight_cadence = 200;    // #362 既定値は実測後に確定する
};

/*
{
  "責務": { "MusicScoreBreakdown": "成分ごとの点と合計点（0〜1000）を表す" },
  "フィールド": {
    "coherence": "音程の滑らかさ",
    "repetition": "同音反復の少なさ",
    "motif": "動機の再現",
    "cadence": "終止の音が主音か",
    "total": "重みを掛けて合計した点"
  }
}
*/
struct MusicScoreBreakdown {
    int coherence = 0;
    int repetition = 0;
    int motif = 0;
    int cadence = 0;
    int total = 0;
};

/*
{
  "責務": { "validate_evaluator_config": "採点の設定が妥当かを検査する" },
  "処理": [
    "1: 主音の音度が0〜11か確認する",
    "2: 重みがすべて0以上で、和が kMusicScoreMax か確認する"
  ],
  "引数": ["config: 検査する設定"],
  "戻り値": ["std::nullopt: 妥当。文字列: 拒否理由"],
  "副作用": ["なし"],
  "エラー": ["例外は投げない。拒否理由を戻り値で返す"],
  "補足": ["MusicState と evaluate_notes は、妥当でない設定を拒否する"]
}
*/
std::optional<std::string> validate_evaluator_config(const EvaluatorConfig& config);

/*
{
  "責務": { "evaluate_notes": "音列を先頭から一括で採点する（差分更新を使わない参照実装）" },
  "処理": [
    "1: 設定を検査し、不正なら std::invalid_argument を投げる",
    "2: 音高の差分から滑らかさを求める（空、1音は満点扱い、差分が無い時は1000）",
    "3: 同音が3回以上続く音の数から反復の少なさを求める",
    "4: 3音の並びのうち同音でないものが再出現した割合から動機の再現を求める",
    "5: 最後の音の音度が主音かで終止を求め、重みで合計する"
  ],
  "引数": [
    "notes: 手数の順に並んだ音列",
    "config: 採点の設定"
  ],
  "戻り値": ["MusicScoreBreakdown: 成分と合計点（0〜1000）"],
  "副作用": ["なし"],
  "エラー": ["設定が妥当でない時は std::invalid_argument を投げる"],
  "補足": ["空の音列は全成分 0 とする"]
}
*/
MusicScoreBreakdown evaluate_notes(std::span<const MusicNote> notes, const EvaluatorConfig& config);

/*
{
  "責務": { "MusicState": "着手ごとに音を追加し、採点の内部値を差分更新する（全体の再計算をしない）" },
  "処理": [
    "1: append で1音ずつ、同音の連続数・音程の和・3音の並びの表を更新する",
    "2: score で evaluate_notes と同じ式により点を求める"
  ],
  "フィールド": {
    "notes_": "これまでに追加された音の数",
    "last_pitch_": "最後の音の MIDI ノート番号",
    "run_length_": "最後の音まで続く同音の数",
    "trigram_seen_": "非同音の3音の並びと、出現回数の表"
  },
  "副作用": ["append で内部状態を変更する"],
  "エラー": ["設定が妥当でない時は、構築時に std::invalid_argument を投げる"],
  "補足": [
    "同じ音列を append した結果の score は、evaluate_notes と一致する（テストで検査）",
    "append_move は MoveEvent を検査してから音にし、手数の連番を確認する"
  ]
}
*/
class MusicState {
  public:
    /*
    {
      "責務": { "MusicState": "設定を受け取り、空の状態を作る" },
      "引数": ["config: 採点の設定"],
      "エラー": ["設定が妥当でない時は std::invalid_argument を投げる"]
    }
    */
    explicit MusicState(const EvaluatorConfig& config);

    /*
    {
      "責務": { "append": "1音を末尾に追加し、内部値を更新する" },
      "処理": [
        "1: 同音の連続数を更新し、反復の判定に使う",
        "2: 直前の音との跳躍を音程の集計に加える",
        "3: 直近3音が非同音なら、その並びの出現を数え、再出現なら動機の数を増やす"
      ],
      "引数": ["note: 追加する音"],
      "戻り値": ["なし"],
      "副作用": ["内部状態を変更する"],
      "エラー": ["例外は投げない"]
    }
    */
    void append(const MusicNote& note);

    /*
    {
      "責務": { "append_move": "1手を Sonifier で音にして末尾に追加する" },
      "処理": [
        "1: validate_move_event で検査し、拒否なら理由を返して状態を変えない",
        "2: ply が size()+1 と一致するか確認し、違えば理由を返して状態を変えない",
        "3: sonify_move で音にし、append する"
      ],
      "引数": [
        "event: 追加する着手",
        "preset: Sonifier の写像"
      ],
      "戻り値": ["std::nullopt: 追加できた。文字列: 拒否理由"],
      "副作用": ["成功時に内部状態を変更する"],
      "エラー": ["拒否は戻り値で返し、例外は投げない"],
      "補足": ["取り消しは行わない。探索で試す時は、呼び出し側が別の MusicState を作る"]
    }
    */
    std::optional<std::string> append_move(const MoveEvent& event, const SonifierPreset& preset);

    /*
    {
      "責務": { "score": "現在の音列の点を返す" },
      "処理": ["1: 内部の集計値から各成分を求め、重みで合計する"],
      "引数": ["なし"],
      "戻り値": ["MusicScoreBreakdown: 成分と合計点"],
      "副作用": ["なし"],
      "エラー": ["例外は投げない"],
      "補足": ["音が無い時は全成分 0"]
    }
    */
    MusicScoreBreakdown score() const;

    /*
    {
      "責務": { "size": "追加済みの音の数を返す" },
      "引数": ["なし"],
      "戻り値": ["追加済みの音の数"],
      "副作用": ["なし"],
      "エラー": ["例外は投げない"]
    }
    */
    std::size_t size() const;

  private:
    // 採点の設定
    EvaluatorConfig config_;
    // 追加された音の数
    std::size_t notes_ = 0;
    // 最後の音の MIDI ノート番号
    int last_pitch_ = 0;
    // 最後の音まで続く同音の数
    std::int64_t run_length_ = 0;
    // 直前2音（直近3音の並びを作るため）
    std::array<int, 2> previous_pitches_{};
    // 同音の連続が閾値以上の音の数
    std::int64_t degenerate_count_ = 0;
    // 音程の和（半音）
    std::int64_t leap_sum_ = 0;
    // 大きな跳躍の数
    std::int64_t big_leap_count_ = 0;
    // 3音の並びの数（同音のみの並びを含む）
    std::int64_t trigram_total_ = 0;
    // 非同音の3音の並びが再出現した数
    std::int64_t recurring_count_ = 0;
    // 非同音の3音の並びと出現回数
    std::map<std::array<int, 3>, std::int64_t> trigram_seen_;
};

} // namespace kadoka::music
