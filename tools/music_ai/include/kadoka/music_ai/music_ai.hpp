#pragma once

/*
{
  "責務": { "music_ai": "棋譜の手をMoveEventへ変換し、決定論的なSonifierで音（NoteEvent）にして、合法手の中から短い音列の楽曲評価が最大の手を選ぶ公式AIの v1 部品を提供する" },
  "補足": [
    "依存: kadoka_shogi_core（Position・合法手・終局判定・Engine・SearchRequest）",
    "数値（重み・音高・長さ・音量の既定値）は仮の値で、リーグ結果から自動調整する入口（MusicWeights::values）を持つ。仮の値は #362",
    "学習モデルは含まない（rule-based のみ）。Human Preference・multi-ply・reward hacking 検出は未実装（#362）"
  ]
}
*/

#include "kadoka/engine.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/position.hpp"
#include "kadoka/types.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace kadoka::music_ai {

// Sonifier 契約の版。同じ棋譜・同じ版なら必ず同じ音列になる。
inline constexpr std::string_view kSonifierVersion = "pure_music_sonifier_v1";

// 公式Pure の識別名（設計書 doc/ai/music/MUSIC_AI_V1.md と一致させる）。
inline constexpr std::string_view kPureName = "pure_music_score_selector_v1";

// 楽曲評価の成分数（Leap・Step・Repeat・Motif・Novelty・Release）。
inline constexpr std::size_t kComponentCount = 6;

// 評価に使う短い音列の長さ（音の数）。仮の値 #362
inline constexpr std::size_t kDefaultTailSize = 8;

// 音列の最小長。動機（3音間の3つの音程）を数えるため4音以上が必要。
inline constexpr std::size_t kMinTailSize = 4;

/*
{
  "責務": { "MoveEvent": "1手を、音へ写す前の棋譜の出来事として表す（MoveEvent schema v1）" },
  "フィールド": {
    "ply": "1始まりの手数",
    "mover": "着手した側",
    "piece": "動かした駒の種類。打つ手では打った駒",
    "is_drop": "打つ手なら true",
    "from": "移動元（打つ手では空）",
    "to": "移動先",
    "promote": "成ったなら true",
    "capture": "駒を取ったなら true",
    "captured": "取った駒の種類（取っていなければ None）",
    "check": "着手後に相手が王手されているなら true"
  },
  "補足": ["盤面の色・座標は着手前の局面を基準にする"]
}
*/
struct MoveEvent {
    int ply{1};
    shogi::Color mover{shogi::Color::Black};
    shogi::PieceType piece{shogi::PieceType::None};
    bool is_drop{false};
    std::optional<shogi::Square> from{};
    shogi::Square to{};
    bool promote{false};
    bool capture{false};
    shogi::PieceType captured{shogi::PieceType::None};
    bool check{false};
};

/*
{
  "責務": { "make_move_event": "着手前の局面と合法手から MoveEvent を作る" },
  "処理": [
    "打つ手と移動する手の駒を、着手前の局面から求める",
    "取る駒と王手の有無を求める（王手は着手後に相手が王手されているか）"
  ],
  "引数": {
    "before": "着手前の局面",
    "move": "before の合法手",
    "ply": "1始まりの手数"
  },
  "戻り値": { "event": "作った MoveEvent" },
  "エラー": {
    "std::invalid_argument": "座標が盤外、打つ駒が無い、移動元に手番側の駒が無いとき"
  }
}
*/
[[nodiscard]] MoveEvent make_move_event(const shogi::Position& before, const shogi::Move& move, int ply);

/*
{
  "責務": { "NoteEvent": "1つの音（Sonifier の出力）を表す" },
  "フィールド": {
    "onset": "開始位置（16分音符単位）",
    "pitch": "MIDI 音高（0..127）",
    "duration": "長さ（16分音符単位、1以上）",
    "velocity": "音量（1..127）",
    "channel": "手番側（黒=0、白=1）",
    "tense": "緊張を表す音（駒取りまたは王手）なら true"
  }
}
*/
struct NoteEvent {
    int onset{0};
    int pitch{0};
    int duration{1};
    int velocity{1};
    int channel{0};
    bool tense{false};
};

/*
{
  "責務": { "SonifierPreset": "MoveEvent から NoteEvent への写像の既定値（first preset v1）" },
  "フィールド": {
    "base_pitch": "基準音高（MIDI）",
    "capture_pitch_shift": "駒取りの半音シフト",
    "check_pitch_shift": "王手の半音シフト",
    "major_register_shift": "大駒（飛・角・龍・馬）の音域シフト",
    "drop_duration": "打つ手の長さ",
    "move_duration": "移動する手の長さ",
    "capture_extra_duration": "駒取りの追加の長さ",
    "promote_extra_duration": "成りの追加の長さ",
    "base_velocity": "基準の音量",
    "check_velocity": "王手の追加音量",
    "capture_velocity": "駒取りの追加音量",
    "promote_velocity": "成りの追加音量"
  },
  "補足": ["全ての既定値は仮の値で、Issue #362 の実測・リーグ結果で決める"]
}
*/
struct SonifierPreset {
    int base_pitch{48};            // 仮の値 #362
    int capture_pitch_shift{1};    // 仮の値 #362
    int check_pitch_shift{7};      // 仮の値 #362
    int major_register_shift{12};  // 仮の値 #362
    int drop_duration{1};          // 仮の値 #362
    int move_duration{2};          // 仮の値 #362
    int capture_extra_duration{1}; // 仮の値 #362
    int promote_extra_duration{1}; // 仮の値 #362
    int base_velocity{64};         // 仮の値 #362
    int check_velocity{16};        // 仮の値 #362
    int capture_velocity{16};      // 仮の値 #362
    int promote_velocity{8};       // 仮の値 #362
};

/*
{
  "責務": { "sonify": "MoveEvent を1つの NoteEvent へ決定論的に写す（Sonifier 契約 pure_music_sonifier_v1）" },
  "処理": [
    "座標を手番側の視点へ正規化する（後手は筋・段を反転）",
    "筋から長音階の音度、段から1オクターブ（3段ごと）を求めて音高にする",
    "駒取り・王手・大駒で音高を補正し、長さと音量を決める"
  ],
  "引数": {
    "event": "写す MoveEvent",
    "onset": "開始位置（16分音符単位）",
    "preset": "写像の既定値"
  },
  "戻り値": { "note": "作った NoteEvent" },
  "補足": ["盤面の色を反転し座標も180度回転させた局面では同じ音になる（先後反転の不変性）"]
}
*/
[[nodiscard]] NoteEvent sonify(const MoveEvent& event, int onset, const SonifierPreset& preset);

/*
{
  "責務": { "MusicWeights": "楽曲評価の6成分の重み。リーグ結果から自動調整する入口にする" },
  "フィールド": {
    "values": "成分の重み（添字は MusicComponent の順）。既定値は仮の値（#362）"
  },
  "補足": ["Leap と Repeat は負の重みで、音程の跳躍と同音連打を減点する"]
}
*/
struct MusicWeights {
    std::array<double, kComponentCount> values{-1.0, 0.5, -1.0, 1.0, 0.5, 0.5}; // 仮の値 #362
};

// 楽曲評価の成分の添字。MusicWeights::values と MusicScore::components の順。
enum MusicComponent : std::size_t {
    Leap = 0,
    Step = 1,
    Repeat = 2,
    Motif = 3,
    Novelty = 4,
    Release = 5,
};

/*
{
  "責務": { "MusicScore": "楽曲評価の結果（成分ごとの内訳と合計）" },
  "フィールド": {
    "total": "重み付き和",
    "components": "成分ごとの値（0..1 の割合）"
  }
}
*/
struct MusicScore {
    double total{0.0};
    std::array<double, kComponentCount> components{};
};

/*
{
  "責務": { "MusicState": "対局内の音列を差分で保持する（incremental MusicState）" },
  "処理": [
    "音を追加するたびに、直近の音列（tail）、音程の3つ組の出現数、次の開始位置を更新する",
    "全音列を保持しないため、追加は音1つ分の計算で済む"
  ],
  "フィールド": {
    "tail_size_": "直近に保持する音の数（kMinTailSize 以上）",
    "tail_": "直近の音列（古い順）",
    "note_count_": "追加した音の総数",
    "next_onset_": "次の音の開始位置",
    "motif_counts_": "音程の3つ組（3つの連続する音程）の出現数"
  },
  "補足": ["出現数は追加済みの音だけから数える（候補の音は含まない）"]
}
*/
class MusicState {
  public:
    /*
    {
      "責務": { "MusicState": "空の音列を作る" },
      "引数": { "tail_size": "直近に保持する音の数（kMinTailSize 以上）" },
      "エラー": { "std::invalid_argument": "tail_size が kMinTailSize 未満のとき" }
    }
    */
    explicit MusicState(std::size_t tail_size = kDefaultTailSize);

    /*
    {
      "責務": { "append": "音を1つ追加し、直近の音列・出現数・次の開始位置を差分で更新する" },
      "処理": [
        "直近3音と新しい音から音程の3つ組を作り、出現数を1増やす",
        "直近の音列に追加し、tail_size を超えた古い音を捨てる",
        "次の開始位置を、この音の終わりに進める"
      ],
      "引数": { "note": "追加する音" }
    }
    */
    void append(const NoteEvent& note);

    /*
    {
      "責務": { "tail": "直近の音列（古い順）を返す" },
      "戻り値": { "tail": "最大 tail_size 個の音" }
    }
    */
    [[nodiscard]] const std::vector<NoteEvent>& tail() const noexcept {
        return tail_;
    }

    /*
    {
      "責務": { "motif_counts": "音程の3つ組の出現数を返す" },
      "戻り値": { "counts": "キーは3つの連続する音程、値は出現数" }
    }
    */
    [[nodiscard]] const std::map<std::array<int, 3>, std::size_t>& motif_counts() const noexcept {
        return motif_counts_;
    }

    /*
    {
      "責務": { "note_count": "追加した音の総数を返す" },
      "戻り値": { "count": "総数" }
    }
    */
    [[nodiscard]] std::size_t note_count() const noexcept {
        return note_count_;
    }

    /*
    {
      "責務": { "next_onset": "次の音の開始位置を返す" },
      "戻り値": { "onset": "16分音符単位の開始位置" }
    }
    */
    [[nodiscard]] int next_onset() const noexcept {
        return next_onset_;
    }

    /*
    {
      "責務": { "tail_size": "保持する音の数を返す" },
      "戻り値": { "size": "tail_size" }
    }
    */
    [[nodiscard]] std::size_t tail_size() const noexcept {
        return tail_size_;
    }

  private:
    std::size_t tail_size_{kDefaultTailSize};
    std::vector<NoteEvent> tail_{};
    std::size_t note_count_{0};
    int next_onset_{0};
    std::map<std::array<int, 3>, std::size_t> motif_counts_{};
};

/*
{
  "責務": { "score_window": "音列（窓）と動機の出現フラグから楽曲評価の6成分を求める（rule-based MusicEvaluator）" },
  "処理": [
    "隣り合う音の組ごとに、跳躍（7半音超）・順次進行（1〜2半音）・同音連打・解決（緊張から非緊張）を数える",
    "窓の後ろの音ごとに、窓の中で初めて現れる音高類かを数える（新規性）",
    "各成分を組数または音数で割って0..1にし、重みで合計する（長さの正規化）"
  ],
  "引数": {
    "window": "評価する音列（古い順）",
    "motif_recurs": "最後の3つの音程が、それまでに出現した非自明な動機なら true",
    "weights": "成分の重み"
  },
  "戻り値": { "score": "重み付き和と成分の内訳" },
  "補足": ["窓が2音未満のとき、音程に関する成分は0になる"]
}
*/
[[nodiscard]] MusicScore score_window(std::span<const NoteEvent> window, bool motif_recurs,
                                      const MusicWeights& weights);

/*
{
  "責務": { "evaluate_candidate": "状態の直近音列に候補の音を続けたときの楽曲評価を、状態を変えずに求める" },
  "処理": [
    "状態の直近の tail_size - 1 音と候補の音を窓とする",
    "直近3音と候補の音から音程の3つ組を作り、非自明な出現があれば動機フラグを立てる",
    "score_window で評価する"
  ],
  "引数": {
    "state": "現在の音列の状態",
    "candidate": "続ける候補の音",
    "weights": "成分の重み"
  },
  "戻り値": { "score": "候補を続けたときの楽曲評価" }
}
*/
[[nodiscard]] MusicScore evaluate_candidate(const MusicState& state, const NoteEvent& candidate,
                                            const MusicWeights& weights);

/*
{
  "責務": { "MusicMachineOptions": "公式Pure の設定（写像・重み・音列の長さ）をまとめる" },
  "フィールド": {
    "sonifier": "MoveEvent から NoteEvent への写像の既定値",
    "weights": "楽曲評価の成分の重み",
    "tail_size": "評価する直近の音の数（kMinTailSize 以上）"
  }
}
*/
struct MusicMachineOptions {
    SonifierPreset sonifier{};
    MusicWeights weights{};
    std::size_t tail_size{kDefaultTailSize};
};

/*
{
  "責務": { "MusicChoice": "1手の選択結果と、その根拠（楽曲評価の内訳と候補数）を保存する（トレース用）" },
  "フィールド": {
    "move": "選んだ手",
    "score": "選んだ手の楽曲評価",
    "candidates": "合法手の数"
  }
}
*/
struct MusicChoice {
    shogi::Move move{};
    MusicScore score{};
    std::size_t candidates{0};
};

/*
{
  "責務": { "MusicMachine": "合法手ごとに音を作って続きの音列を評価し、楽曲評価が最大の手を選ぶ Engine の実装（公式Pure）" },
  "処理": [
    "終局していれば投了を返す",
    "合法手を生成し、各手の MoveEvent と NoteEvent を作る",
    "各候補を音列に続けて楽曲評価し、最大の手を選ぶ（同点は手の鍵が小さい方）"
  ],
  "フィールド": { "options_": "設定" },
  "補足": [
    "1手先読みのみで、探索時間・ノード数の制限は参照しない（取消点は無い）",
    "履歴つき search では履歴から音列を作り直すため、対局途中の状態を持たない（決定論的）"
  ]
}
*/
class MusicMachine final : public shogi::Engine {
  public:
    /*
    {
      "責務": { "MusicMachine": "設定を検証して公式Pure を作る" },
      "処理": ["音列の長さが kMinTailSize 以上かを確かめる", "重みが有限かを確かめる", "設定を保存する"],
      "引数": { "options": "設定（既定は公式Pure）" },
      "エラー": { "std::invalid_argument": "音列の長さが短い、または重みが非有限のとき" }
    }
    */
    explicit MusicMachine(MusicMachineOptions options = {});

    /*
    {
      "責務": { "name": "公式Pure の識別名を返す" },
      "戻り値": { "name": "kPureName" }
    }
    */
    [[nodiscard]] std::string name() const override;

    using shogi::Engine::search;

    /*
    {
      "責務": { "search": "履歴なしの局面から1手を選ぶ（空の音列から始める）" },
      "引数": {
        "position": "探索する局面",
        "limits": "探索制限（参照しない）"
      },
      "戻り値": { "result": "選んだ手と内訳の要約（合法手が無いときは投了）" }
    }
    */
    [[nodiscard]] shogi::SearchResult search(const shogi::Position& position,
                                             const shogi::SearchLimits& limits) override;

    /*
    {
      "責務": { "history_aware": "履歴つき search を実装するため true を返す" },
      "戻り値": { "aware": "常に true" }
    }
    */
    [[nodiscard]] bool history_aware() const override {
        return true;
    }

    /*
    {
      "責務": { "search": "履歴から音列を作り直し、現局面で1手を選ぶ" },
      "処理": [
        "履歴の隣り合う局面を、合法手を当てはめて手に戻す",
        "各手を MoveEvent と NoteEvent にして音列へ追加する",
        "現局面で choose を呼ぶ"
      ],
      "引数": { "request": "探索対象の局面、制限、履歴" },
      "戻り値": { "result": "選んだ手と内訳の要約" },
      "エラー": {
        "std::invalid_argument": "履歴が空、履歴の末尾が現局面と一致しない、または隣の局面を合法手で結べないとき"
      }
    }
    */
    [[nodiscard]] shogi::SearchResult search(const shogi::SearchRequest& request) override;

    /*
    {
      "責務": { "choose": "与えた音列の状態から、局面の合法手の中で楽曲評価が最大の手を選ぶ" },
      "処理": [
        "終局していれば投了相当（合法手なし）を返す",
        "各合法手の音を作り、evaluate_candidate で評価する",
        "最大の手を選ぶ。同点は手番側の視点の移動元・移動先・打つ駒・成りの順で小さい方"
      ],
      "引数": {
        "position": "手を選ぶ局面",
        "state": "現在までの音列"
      },
      "戻り値": { "choice": "選んだ手と根拠。合法手が無いときは手が空" }
    }
    */
    [[nodiscard]] MusicChoice choose(const shogi::Position& position, const MusicState& state) const;

  private:
    MusicMachineOptions options_;
};

} // namespace kadoka::music_ai
