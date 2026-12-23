#pragma once

#include <cstddef>
#include <cstdint>
#include <deque>
#include <string>
#include <vector>

namespace kadoka::music {

/* {
  "責務": { "Side": "着手した側を表す。先手と後手の区別は音色のチャンネルにだけ使う" }
}
*/
enum class Side : std::uint8_t {
    Black, /* 先手 */
    White, /* 後手 */
};

/* {
  "責務": { "PieceKind": "着手した駒の種類を表す。成り駒の区別は MoveEvent::promoted で持つ" }
}
*/
enum class PieceKind : std::uint8_t {
    Pawn,   /* 歩 */
    Lance,  /* 香 */
    Knight, /* 桂 */
    Silver, /* 銀 */
    Gold,   /* 金 */
    Bishop, /* 角 */
    Rook,   /* 飛 */
    King,   /* 玉 */
};

/* {
  "責務": { "MoveEvent": "1手の着手を Core に依存しない素の値として表す。Core の手から作るアダプタは本体に含めない" },
  "フィールド": {
    "side": "着手した側",
    "piece": "動かした駒の種類",
    "is_drop": "打ちかどうか。打ちの時は from_file と from_rank を 0 にする",
    "from_file": "移動元の筋（1から9）。打ちの時は 0",
    "from_rank": "移動元の段（1から9）。打ちの時は 0",
    "to_file": "移動先の筋（1から9）",
    "to_rank": "移動先の段（1から9）",
    "promoted": "成りかどうか",
    "capture": "駒を取るかどうか",
    "check": "王手かどうか"
  },
  "補足": ["入力の範囲は sonify_move が検証する。合法性は呼び出し側（Core）の責務"]
}
*/
struct MoveEvent {
    Side side = Side::Black;
    PieceKind piece = PieceKind::Pawn;
    bool is_drop = false;
    int from_file = 0;
    int from_rank = 0;
    int to_file = 1;
    int to_rank = 1;
    bool promoted = false;
    bool capture = false;
    bool check = false;
};

/* {
  "責務": { "NoteEvent": "1手から変換された1つの音を表す。値は決定論的な写像の結果だけを持つ" },
  "フィールド": {
    "pitch": "MIDI ノート番号（0から127）",
    "duration_beats": "音価（拍）。正の値",
    "velocity": "強さ（1から127）",
    "channel": "音色のチャンネル。先手は0、後手は1",
    "tension_event": "駒取りまたは王手かどうか。緊張と解決の判定に使う"
  }
}
*/
struct NoteEvent {
    int pitch = 0;
    double duration_beats = 0.0;
    int velocity = 0;
    int channel = 0;
    bool tension_event = false;
};

/* {
  "責務": { "SonifierPreset": "棋譜から音への写像の版と数値を表す。版ごとに同じ入力は同じ音になる" },
  "フィールド": {
    "version": "写像の版名。結果の保存と再現に使う",
    "base_pitch": "最低音のMIDI番号。0から94の範囲",
    "base_velocity": "基準の強さ（1から127）",
    "capture_velocity_bonus": "駒取り時の強さの加算（0から127）",
    "check_velocity_bonus": "王手時の強さの加算（0から127）",
    "promoted_velocity_bonus": "成り時の強さの加算（0から127）"
  },
  "補足": ["既定値は仮の値で、実測と設計の決定後に変更する #362"]
}
*/
struct SonifierPreset {
    std::string version = "pure_shogi_sonification_v1";
    int base_pitch = 48;             /* #362 仮: 最低音。C3 を仮置きする */
    int base_velocity = 64;          /* #362 仮: 基準の強さ */
    int capture_velocity_bonus = 24; /* #362 仮: 駒取りの加算 */
    int check_velocity_bonus = 16;   /* #362 仮: 王手の加算 */
    int promoted_velocity_bonus = 8; /* #362 仮: 成りの加算 */
};

/* {
  "責務": { "validate_move": "着手の値が写像の入力として有効かを検査する" },
  "処理": [
    "移動先の筋と段が1から9か検査する",
    "打ちでない時は移動元の筋と段が1から9か検査する",
    "打ちの時は移動元が0であることを検査する"
  ],
  "引数": { "move": "検査する着手" },
  "戻り値": {},
  "エラー": { "std::invalid_argument": "範囲外の座標、または打ちと移動元の不整合がある" }
}
*/
void validate_move(const MoveEvent& move);

/* {
  "責務": { "validate_preset": "写像の数値が音として有効な範囲かを検査する" },
  "処理": [
    "基準音が0から94の範囲か検査する（最も高い音が127を超えないため）",
    "基準の強さが1から127か検査する",
    "各加算が0から127か検査する"
  ],
  "引数": { "preset": "検査する写像の設定" },
  "戻り値": {},
  "エラー": { "std::invalid_argument": "範囲外の値が含まれる" }
}
*/
void validate_preset(const SonifierPreset& preset);

/* {
  "責務": { "sonify_move": "1手を決定論的に1つの音へ変換する。同じ着手と版なら必ず同じ音になる" },
  "処理": [
    "着手と写像の設定を検査する",
    "移動先の段から3段ごとのオクターブを決める",
    "移動先の筋から5音音階の度数を決める",
    "駒の種類から音価を決める。打ちは音価を半分にする #362",
    "駒取り・王手・成りから強さを決める。結果は1から127へ丸める",
    "先後からチャンネルを決める"
  ],
  "引数": { "move": "変換する着手", "preset": "写像の設定" },
  "戻り値": { "note": "変換された1つの音" },
  "エラー": { "std::invalid_argument": "着手または写像の設定が無効" }
}
*/
NoteEvent sonify_move(const MoveEvent& move, const SonifierPreset& preset);

/* {
  "責務": { "MusicState": "対局中の音列の状態を保持する。append で増分更新し、元の状態は変えない" },
  "フィールド": {
    "recent": "直近の音列。window を超えた古い音は捨てる",
    "phrase_position": "現在のフレーズ内の位置（0からphrase_length-1）",
    "tension": "駒取りまたは王手が連続した回数。静かな手で0に戻る",
    "total_notes": "これまでに追加された音の総数"
  },
  "処理": [
    "音を直近の列へ追加する",
    "window を超えた古い音を捨てる",
    "フレーズ内の位置を進める",
    "緊張の連続数を更新する"
  ],
  "補足": ["状態は値として扱う。候補ごとに append した結果を比べ、元の状態は残す"]
}
*/
class MusicState {
  public:
    /* {
      "責務": { "MusicState": "窓の大きさとフレーズ長を指定して空の音列状態を作る" },
      "処理": ["窓とフレーズ長が1以上か検査する"],
      "引数": { "window": "直近に保持する音の最大数", "phrase_length": "1フレーズの音数" },
      "戻り値": {},
      "エラー": { "std::invalid_argument": "window または phrase_length が0" }
    }
    */
    explicit MusicState(std::size_t window = 32, std::size_t phrase_length = 4);

    /* {
      "責務": { "append": "音を1つ追加した新しい状態を返す。この状態は変えない" },
      "処理": [
        "直近の列の末尾へ音を追加する",
        "窓を超えた先頭の音を捨てる",
        "フレーズ内の位置を phrase_length で循環させる",
        "緊張の連続数を更新する"
      ],
      "引数": { "note": "追加する音" },
      "戻り値": { "next": "追加後の音列状態" }
    }
    */
    MusicState append(const NoteEvent& note) const;

    /* {
      "責務": { "recent": "直近の音列を読み取り専用で返す" },
      "処理": ["内部の列への参照を返す"],
      "引数": {},
      "戻り値": { "notes": "直近の音列（古い順）" }
    }
    */
    const std::deque<NoteEvent>& recent() const;

    /* {
      "責務": { "phrase_position": "現在のフレーズ内の位置を返す" },
      "処理": ["保持している位置を返す"],
      "引数": {},
      "戻り値": { "position": "0からphrase_length-1の位置" }
    }
    */
    std::size_t phrase_position() const;

    /* {
      "責務": { "tension": "駒取りまたは王手の連続数を返す" },
      "処理": ["保持している連続数を返す"],
      "引数": {},
      "戻り値": { "count": "連続した緊張イベントの数" }
    }
    */
    std::size_t tension() const;

    /* {
      "責務": { "total_notes": "これまでに追加された音の総数を返す" },
      "処理": ["保持している総数を返す"],
      "引数": {},
      "戻り値": { "count": "追加された音の総数" }
    }
    */
    std::size_t total_notes() const;

  private:
    /* 直近の音列。古い音は先頭から捨てる */
    std::deque<NoteEvent> recent_;
    /* 直近に保持する音の最大数 */
    std::size_t window_;
    /* 1フレーズの音数 */
    std::size_t phrase_length_;
    /* 現在のフレーズ内の位置 */
    std::size_t phrase_position_ = 0;
    /* 緊張イベントの連続数 */
    std::size_t tension_ = 0;
    /* 追加された音の総数 */
    std::size_t total_notes_ = 0;
};

/* {
  "責務": { "MusicScore": "音列の評価を項目ごとの値と合計で表す。各項目は0から1" },
  "フィールド": {
    "scale": "音階に収まる音の割合",
    "leap": "急な跳躍（max_leap を超える音程）が無い隣接音の割合",
    "repetition": "同じ音が隣り合わない割合。単純反復の抑制に使う",
    "cadence": "フレーズ末尾の音が基準音の主音に当たるか（当たれば1、外れれば0）",
    "total": "重み付きの合計（0から1）"
  }
}
*/
struct MusicScore {
    double scale = 0.0;
    double leap = 0.0;
    double repetition = 0.0;
    double cadence = 0.0;
    double total = 0.0;
};

/* {
  "責務": { "MusicWeights": "規則評価の各項目の重みを表す。既定値は仮の値で、実験で決める #362" },
  "フィールド": {
    "scale": "音階項目の重み（0以上）",
    "leap": "跳躍項目の重み（0以上）",
    "repetition": "反復項目の重み（0以上）",
    "cadence": "終止項目の重み（0以上）"
  }
}
*/
struct MusicWeights {
    double scale = 0.2;      /* #362 仮 */
    double leap = 0.3;       /* #362 仮 */
    double repetition = 0.3; /* #362 仮 */
    double cadence = 0.2;    /* #362 仮 */
};

/* {
  "責務": { "DegeneracyFlags": "音列が退化（単純反復や長い同音連続）しているかの検出結果を表す" },
  "フィールド": {
    "constant_run": "同じ音の連続が max_constant_run 以上あるか",
    "trivial_repetition": "隣り合う同音の割合が max_identical_ratio を超えたか"
  }
}
*/
struct DegeneracyFlags {
    bool constant_run = false;
    bool trivial_repetition = false;

    /* {
      "責務": { "any": "いずれかの退化が検出されたかを返す" },
      "処理": ["2つのフラグの論理和を返す"],
      "引数": {},
      "戻り値": { "flagged": "退化が1つでもあれば true" }
    }
    */
    bool any() const;
};

/* {
  "責務": { "MusicEvaluator": "音列の評価器の差し替え口。規則評価器と将来の学習評価器が共通で実装する" },
  "処理": ["音列の状態を受け取り、評価を返す"],
  "補足": ["学習評価器はこの口の後ろに置き、本体の純粋部分には含めない"]
}
*/
class MusicEvaluator {
  public:
    /* {
      "責務": { "~MusicEvaluator": "派生評価器を基底の参照から安全に破棄する" },
      "処理": ["既定の破棄を行う"],
      "引数": {},
      "戻り値": {}
    }
    */
    virtual ~MusicEvaluator() = default;

    /* {
      "責務": { "evaluate": "音列状態を評価する" },
      "処理": ["派生クラスが項目ごとの評価と合計を返す"],
      "引数": { "state": "評価する音列状態" },
      "戻り値": { "score": "項目ごとの値と合計" }
    }
    */
    virtual MusicScore evaluate(const MusicState& state) const = 0;
};

/* {
  "責務": { "RuleMusicEvaluator": "音階・跳躍・反復・終止の規則から音列を評価する。学習を使わない" },
  "フィールド": {
    "preset_": "音の基準（基準音）を与える写像の設定",
    "weights_": "各項目の重み",
    "max_leap_": "許容する最大音程（半音数）"
  },
  "処理": ["基準音からの音階判定", "隣接音の跳躍判定", "隣接音の反復判定", "末尾音の主音判定", "重み付き平均で合計する"]
}
*/
class RuleMusicEvaluator final : public MusicEvaluator {
  public:
    /* {
      "責務": { "RuleMusicEvaluator": "写像の設定、重み、許容跳躍を検査して評価器を作る" },
      "処理": ["写像の設定を検査する", "重みが有限で0以上、合計が0より大きいか検査する", "許容跳躍が0から24か検査する"],
      "引数": { "preset": "基準音を含む写像の設定", "weights": "各項目の重み", "max_leap": "許容する最大音程（半音数）" },
      "戻り値": {},
      "エラー": { "std::invalid_argument": "設定、重み、許容跳躍のいずれかが無効" }
    }
    */
    explicit RuleMusicEvaluator(SonifierPreset preset = {}, MusicWeights weights = {}, int max_leap = 12);

    /* {
      "責務": { "evaluate": "音階・跳躍・反復・終止の4項目を計算し、重み付き平均を返す" },
      "処理": [
        "音が空なら跳躍・反復を1、終止を0とする",
        "基準音からの音程で音階に収まる音の割合を求める",
        "隣接音の音程が max_leap 以下の割合を求める",
        "隣接音で同音が続く割合を求め、反復は1からその割合を引く",
        "末尾音が基準音と同じ音名なら終止を1とする",
        "重みで合計し、重みの合計で割る"
      ],
      "引数": { "state": "評価する音列状態" },
      "戻り値": { "score": "項目ごとの値と合計（各0から1）" }
    }
    */
    MusicScore evaluate(const MusicState& state) const override;

  private:
    /* 基準音を含む写像の設定 */
    SonifierPreset preset_;
    /* 各項目の重み */
    MusicWeights weights_;
    /* 許容する最大音程（半音数） */
    int max_leap_;
};

/* {
  "責務": { "MusicGuard": "音列の退化（単純反復・長い同音連続）を検出する。評価器の穴を突く手を抑える" },
  "フィールド": {
    "max_constant_run_": "同音連続の許容長",
    "max_identical_ratio_": "隣接音が同音である割合の許容上限"
  },
  "処理": ["最長の同音連続を数える", "隣接音の同音割合を求める", "許容値を超えたフラグを立てる"]
}
*/
class MusicGuard {
  public:
    /* {
      "責務": { "MusicGuard": "許容値を検査してガードを作る" },
      "処理": ["max_constant_run が2以上か検査する", "max_identical_ratio が0から1か検査する"],
      "引数": { "max_constant_run": "同音連続の許容長", "max_identical_ratio": "隣接同音割合の許容上限" },
      "戻り値": {},
      "エラー": { "std::invalid_argument": "許容値が範囲外" }
    }
    */
    explicit MusicGuard(std::size_t max_constant_run = 4, double max_identical_ratio = 0.5);

    /* {
      "責務": { "inspect": "音列の退化を検出する" },
      "処理": [
        "音が4未満なら退化なしとする",
        "最長の同音連続が許容長以上ならconstant_runを立てる",
        "隣接同音割合が許容上限を超えたらtrivial_repetitionを立てる"
      ],
      "引数": { "state": "検査する音列状態" },
      "戻り値": { "flags": "検出された退化" }
    }
    */
    DegeneracyFlags inspect(const MusicState& state) const;

  private:
    /* 同音連続の許容長 */
    std::size_t max_constant_run_;
    /* 隣接同音割合の許容上限 */
    double max_identical_ratio_;
};

/* {
  "責務": { "MusicSelection": "着手選択の結果を、選ばれた候補と評価で表す" },
  "フィールド": {
    "index": "選ばれた候補の添字",
    "score": "選ばれた候補を適用した後の評価",
    "flags": "選ばれた候補の退化検出結果",
    "final_score": "退化の罰則を引いた最終得点"
  }
}
*/
struct MusicSelection {
    std::size_t index = 0;
    MusicScore score;
    DegeneracyFlags flags;
    double final_score = 0.0;
};

/* {
  "責務": { "select_move": "合法手の候補から、適用後の音列評価が最も高い手を選ぶ。合法性の判定は呼び出し側が行う" },
  "処理": [
    "候補が空なら例外にする",
    "罰則の値を検査する",
    "各候補の音を作って音列へ追加する",
    "追加後の状態を評価し、退化があれば罰則を引く",
    "最も高い最終得点を選ぶ。同点は先に並んだ候補を選ぶ"
  ],
  "引数": {
    "state": "現在の音列状態",
    "candidates": "合法手の候補（呼び出し側が合法性を保証する）",
    "preset": "写像の設定",
    "evaluator": "評価器",
    "guard": "退化検出器",
    "guard_penalty": "退化が検出された候補から引く得点（0以上）"
  },
  "戻り値": { "selection": "選ばれた候補の添字と評価" },
  "エラー": { "std::invalid_argument": "候補が空、または罰則や写像の設定が無効" }
}
*/
MusicSelection select_move(const MusicState& state, const std::vector<MoveEvent>& candidates,
                           const SonifierPreset& preset, const MusicEvaluator& evaluator, const MusicGuard& guard,
                           double guard_penalty);

} /* namespace kadoka::music */
