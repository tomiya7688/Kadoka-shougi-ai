#ifndef KADOKA_HYPER_FAST_CORE_H
#define KADOKA_HYPER_FAST_CORE_H

/* Hyper Fast C コアの公開 ABI（Issue #503）。C99 で書き、C++ から extern "C" で呼ぶ。 */

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define HF_ABI_VERSION 1u
#define HF_CORE_VERSION "hf-core-1.0.0"
#define HF_MAX_MOVES 640
#define HF_MAX_ACTIVE 48
#define HF_TOPN 8
#define HF_TRAJ_CAPACITY 8192
#define HF_NO_SQUARE 0xFFu
#define HF_COLOR_WHITE_BIT 0x10u

/*
{
  "責務": { "hf_stop_reason": "refinement を止めた理由を表す" },
  "フィールド": {
    "HF_STOP_NONE": "まだ止まっていない（再開できる）",
    "HF_STOP_CONVERGED": "これ以上、順位を変えうる追加計算が無い",
    "HF_STOP_WORK_LIMIT": "work unit の上限に達した",
    "HF_STOP_DEADLINE": "hard deadline に達した",
    "HF_STOP_CANCEL": "中断旗が立った",
    "HF_STOP_SINGLE_MOVE": "合法手が1つで即返した",
    "HF_STOP_PROBE_LIMIT": "probe（静的探索の節点）数の上限に達した",
    "HF_STOP_NO_MOVES": "合法手が無い"
  }
}
*/
typedef enum hf_stop_reason {
    HF_STOP_NONE = 0,
    HF_STOP_CONVERGED = 1,
    HF_STOP_WORK_LIMIT = 2,
    HF_STOP_DEADLINE = 3,
    HF_STOP_CANCEL = 4,
    HF_STOP_SINGLE_MOVE = 5,
    HF_STOP_PROBE_LIMIT = 6,
    HF_STOP_NO_MOVES = 7
} hf_stop_reason;

/*
{
  "責務": { "hf_move": "コアが使う着手の最小表現" },
  "フィールド": {
    "from": "移動元の升（0..80、rank-1 を9倍して file-1 を足した値）。打つ手は HF_NO_SQUARE",
    "to": "移動先の升（0..80）",
    "drop_piece": "打つ駒の種類（PieceType と同じ値）。打たない手は 0",
    "promote": "成るなら 1"
  }
}
*/
typedef struct hf_move {
    uint8_t from;
    uint8_t to;
    uint8_t drop_piece;
    uint8_t promote;
} hf_move;

/*
{
  "責務": { "hf_position": "正本の局面から変換した Hyper Fast 用のコンパクトな局面" },
  "フィールド": {
    "board": "81升。0は空。下位4bitが PieceType、HF_COLOR_WHITE_BIT が後手",
    "hands": "持ち駒の枚数。[0]先手 [1]後手。歩・香・桂・銀・金・角・飛の順",
    "side": "手番。0が先手、1が後手"
  }
}
*/
typedef struct hf_position {
    uint8_t board[81];
    uint8_t hands[2][7];
    uint8_t side;
} hf_position;

/*
{
  "責務": { "hf_params": "実行時に固定する極小の重みと候補管理の設定（固定小数点、1.0 = 16）" },
  "フィールド": {
    "piece_value": "駒の価値（PieceType の添字、cp）",
    "w_capture": "取る駒の価値の重み",
    "w_promo": "成りの価値増分の重み",
    "w_check": "王手の信号の重み（cp 換算の固定値に掛ける）",
    "w_hang": "取られる危険（hanging）の重み",
    "w_king_danger": "敵玉の周りへの利きの重み",
    "w_attack_delta": "新たに利く敵駒の価値の重み",
    "w_activity": "駒の前進（活動度）の重み",
    "w_locality": "敵玉に近い着手への重み",
    "w_king_move": "玉を動かす着手への罰の重み",
    "k_base": "既定の active 候補数 K",
    "k_min": "K の下限",
    "k_max": "K の上限",
    "reserve_slots": "予備候補の数",
    "diversity_slots": "駒種の多様性を確保する枠の数",
    "tactical_slots": "王手・取りを必ず含める枠の数",
    "prune_margin": "最善との差がこれを超えた候補を active から外す閾値（cp）",
    "revive_margin": "外した候補を戻す閾値（cp）",
    "max_qdepth": "静的探索（取り合い）の最大深さ",
    "full_stages": "取り合いの後に追加する全応手 probe（相手の全合法候補 + 静的探索、詰み検出）の段階数",
    "q_node_budget": "1回の追加計算で使う静的探索の節点数の上限",
    "preset_id": "プリセット番号（0: 手書き既定、1: 学習済み tiny）"
  }
}
*/
typedef struct hf_params {
    int32_t piece_value[15];
    int32_t w_capture;
    int32_t w_promo;
    int32_t w_check;
    int32_t w_hang;
    int32_t w_king_danger;
    int32_t w_attack_delta;
    int32_t w_activity;
    int32_t w_locality;
    int32_t w_king_move;
    int32_t k_base;
    int32_t k_min;
    int32_t k_max;
    int32_t reserve_slots;
    int32_t diversity_slots;
    int32_t tactical_slots;
    int32_t prune_margin;
    int32_t revive_margin;
    int32_t max_qdepth;
    int32_t full_stages;
    int32_t q_node_budget;
    int32_t preset_id;
} hf_params;

/*
{
  "責務": { "hf_limits": "1回の hf_run の停止条件" },
  "フィールド": {
    "max_work_units": "work unit の上限。0なら無制限",
    "max_probes": "probe 数の上限。0なら無制限",
    "deadline_ns": "hf_now_ns と同じ時計の絶対期限。0なら期限なし",
    "cancel": "中断旗へのポインタ。NULL なら中断なし（非0で中断）",
    "timing": "1なら first useful move の時刻を計測する"
  }
}
*/
typedef struct hf_limits {
    uint64_t max_work_units;
    uint64_t max_probes;
    uint64_t deadline_ns;
    const volatile int32_t* cancel;
    int32_t timing;
} hf_limits;

/*
{
  "責務": { "hf_entry": "ある時点の候補1件の見え方" },
  "フィールド": { "move": "着手", "score": "FastScore（手番側視点、cp）", "stage": "到達した追加計算の段階", "flags": "bit0 取り、bit1 王手、bit2 成り、bit3 active" }
}
*/
typedef struct hf_entry {
    hf_move move;
    int32_t score;
    uint8_t stage;
    uint8_t flags;
    uint16_t index;
} hf_entry;

/*
{
  "責務": { "hf_snapshot": "任意時点の Best(t)・TopK(t)・Score(t)・Confidence(t) と telemetry" },
  "フィールド": {
    "best": "best_so_far の合法手",
    "score": "best の評価値",
    "confidence": "確信度（0..1000）",
    "top_count": "top の有効件数",
    "top": "上位の候補",
    "legal_count": "合法手数",
    "scanned": "cheap scan を終えた候補数",
    "scan_done": "cheap scan が全合法手で完了したか",
    "active_k": "active 候補数",
    "work_units": "完了した work unit 数",
    "candidate_updates": "refinement の候補更新回数",
    "probes": "probe（静的探索の節点と tactical probe）の回数",
    "cache_hits": "小キャッシュの命中回数",
    "best_changes": "best が替わった回数",
    "rank_changes": "順位が入れ替わった回数",
    "dropped": "active から外した回数",
    "revived": "戻した回数",
    "stop_reason": "停止理由（hf_stop_reason）",
    "t_fallback_ns": "fallback 確保までの時間（timing 有効時）",
    "t_scan_ns": "最初の完全な cheap scan が終わるまでの時間",
    "t_stable_ns": "最後に best が替わるまでの時間",
    "t_total_ns": "hf_run の累計経過時間"
  }
}
*/
typedef struct hf_snapshot {
    hf_move best;
    int32_t score;
    int32_t confidence;
    uint32_t top_count;
    hf_entry top[HF_TOPN];
    uint32_t legal_count;
    uint32_t scanned;
    uint32_t scan_done;
    uint32_t active_k;
    uint64_t work_units;
    uint64_t candidate_updates;
    uint64_t probes;
    uint64_t cache_hits;
    uint32_t best_changes;
    uint32_t rank_changes;
    uint32_t dropped;
    uint32_t revived;
    uint32_t stop_reason;
    uint64_t t_fallback_ns;
    uint64_t t_scan_ns;
    uint64_t t_stable_ns;
    uint64_t t_total_ns;
} hf_snapshot;

/*
{
  "責務": { "hf_traj_event": "candidate trajectory の1イベント（dataset/debug preset のみ記録する）" },
  "フィールド": {
    "work": "イベント時点の work unit 数",
    "index": "合法手配列の添字",
    "kind": "0 初回評価、1 更新、2 active から除外、3 復活、4 best 交代、5 予備から昇格",
    "stage": "候補の段階",
    "rank": "イベント直後の順位（0が最上位）",
    "score": "イベント直後の評価値"
  }
}
*/
typedef struct hf_traj_event {
    uint32_t work;
    uint16_t index;
    uint8_t kind;
    uint8_t stage;
    uint16_t rank;
    uint16_t pad;
    int32_t score;
} hf_traj_event;

typedef struct hf_context hf_context;

/*
{
  "責務": { "hf_abi_version": "ABI の版を返す" },
  "戻り値": { "version": "HF_ABI_VERSION" }
}
*/
uint32_t hf_abi_version(void);

/*
{
  "責務": { "hf_core_version": "C コアの版文字列を返す" },
  "戻り値": { "version": "HF_CORE_VERSION" }
}
*/
const char* hf_core_version(void);

/*
{
  "責務": { "hf_context_size": "コンテキストに必要なバイト数を返す。呼び出し側が1回だけ確保する" },
  "戻り値": { "size": "sizeof(hf_context)" }
}
*/
size_t hf_context_size(void);

/*
{
  "責務": { "hf_now_ns": "単調時計の現在時刻（ns）を返す" },
  "戻り値": { "now": "単調増加の ns" }
}
*/
uint64_t hf_now_ns(void);

/*
{
  "責務": { "hf_params_preset": "プリセット番号から重みを埋める" },
  "引数": { "out": "書き込み先", "preset_id": "0: 手書き既定、1: 学習済み tiny" },
  "戻り値": { "ok": "0 で成功、-1 は未知のプリセット" }
}
*/
int hf_params_preset(hf_params* out, int preset_id);

/*
{
  "責務": { "hf_init": "コンテキストを初期化する（確保はしない）" },
  "引数": { "ctx": "hf_context_size バイト以上の領域", "params": "固定する重み" },
  "戻り値": { "ok": "0 で成功、-1 は引数不正" }
}
*/
int hf_init(hf_context* ctx, const hf_params* params);

/*
{
  "責務": { "hf_enable_trajectory": "candidate trajectory の記録を切り替える（既定は無効）" },
  "引数": { "ctx": "コンテキスト", "enabled": "1で有効" }
}
*/
void hf_enable_trajectory(hf_context* ctx, int enabled);

/*
{
  "責務": { "hf_begin": "局面と正本の合法手を受け取り、fallback を確保して候補表を準備する（Phase 0）" },
  "引数": { "ctx": "初期化済みコンテキスト", "pos": "変換済み局面", "legal": "正本の合法手", "count": "合法手数" },
  "戻り値": { "ok": "0 で成功、-1 は引数不正（count が上限超過など）" },
  "副作用": { "best_so_far": "合法手があれば先頭の合法手が入る" }
}
*/
int hf_begin(hf_context* ctx, const hf_position* pos, const hf_move* legal, uint32_t count);

/*
{
  "責務": { "hf_set_hint": "opening hint の着手を指定する（任意）。合法手に含まれれば cheap scan で加点する" },
  "引数": { "ctx": "コンテキスト", "hint": "ヒントの着手" }
}
*/
void hf_set_hint(hf_context* ctx, hf_move hint);

/*
{
  "責務": { "hf_clear_hint": "opening hint を取り消す（次の探索から加点しない。Issue #503）" },
  "引数": { "ctx": "コンテキスト" },
  "副作用": { "has_hint": "0 になる（hf_begin は hint を保つため、局面ごとに呼ぶ）" }
}
*/
void hf_clear_hint(hf_context* ctx);

/*
{
  "責務": { "hf_run": "停止条件まで cheap scan と progressive refinement を進める。繰り返し呼べば続きから再開する" },
  "引数": { "ctx": "hf_begin 済みコンテキスト", "limits": "停止条件", "out": "終了時の snapshot（NULL 可）" },
  "戻り値": { "reason": "停止理由（hf_stop_reason）" },
  "副作用": { "best_so_far": "完了した候補更新だけを逐次反映する。期限・中断で途中の更新は捨てる" }
}
*/
uint32_t hf_run(hf_context* ctx, const hf_limits* limits, hf_snapshot* out);

/*
{
  "責務": { "hf_snapshot_get": "いま時点の Best/TopK/Score/Confidence と telemetry を取り出す" },
  "引数": { "ctx": "コンテキスト", "out": "書き込み先" }
}
*/
void hf_snapshot_get(const hf_context* ctx, hf_snapshot* out);

/*
{
  "責務": { "hf_candidate_by_rank": "順位順に候補1件を取り出す" },
  "引数": { "ctx": "コンテキスト", "rank": "0が最上位", "out": "書き込み先" },
  "戻り値": { "ok": "0 で成功、-1 は範囲外" }
}
*/
int hf_candidate_by_rank(const hf_context* ctx, uint32_t rank, hf_entry* out);

/*
{
  "責務": { "hf_candidate_by_index": "合法手配列の添字で候補1件の最終状態と初期順位を取り出す" },
  "引数": { "ctx": "コンテキスト", "index": "合法手配列の添字", "out": "書き込み先", "initial_rank": "cheap scan 直後の順位（なければ -1）", "final_rank": "いまの順位" },
  "戻り値": { "ok": "0 で成功、-1 は範囲外" }
}
*/
int hf_candidate_by_index(const hf_context* ctx, uint32_t index, hf_entry* out, int32_t* initial_rank,
                          int32_t* final_rank);

/*
{
  "責務": { "hf_trajectory_count": "記録したイベント数と、あふれて捨てた数を返す" },
  "引数": { "ctx": "コンテキスト", "overflow": "捨てた数の書き込み先（NULL 可）" },
  "戻り値": { "count": "記録済みのイベント数" }
}
*/
uint32_t hf_trajectory_count(const hf_context* ctx, uint32_t* overflow);

/*
{
  "責務": { "hf_trajectory_get": "イベント1件を取り出す" },
  "引数": { "ctx": "コンテキスト", "i": "0 から count-1", "out": "書き込み先" },
  "戻り値": { "ok": "0 で成功、-1 は範囲外" }
}
*/
int hf_trajectory_get(const hf_context* ctx, uint32_t i, hf_traj_event* out);

/*
{
  "責務": { "hf_static_eval": "手番側視点の ultra-light FastScore（駒・持ち駒・活動度）を返す。テストと符号検証に使う" },
  "引数": { "ctx": "初期化済みコンテキスト", "pos": "局面" },
  "戻り値": { "score": "手番側視点の cp" }
}
*/
int32_t hf_static_eval(const hf_context* ctx, const hf_position* pos);

/*
{
  "責務": { "hf_bench_make_unmake": "指定の着手を make/unmake で往復する時間計測用の関数。局面は変わらない" },
  "引数": { "ctx": "初期化済みコンテキスト", "pos": "局面", "mv": "合法な着手", "iterations": "往復の回数" },
  "戻り値": { "checksum": "最適化で消えないための hash の xor（往復後に局面が戻っていれば 0 の連続になる）" }
}
*/
uint64_t hf_bench_make_unmake(const hf_context* ctx, const hf_position* pos, hf_move mv, uint32_t iterations);

#ifdef __cplusplus
}
#endif

#endif
