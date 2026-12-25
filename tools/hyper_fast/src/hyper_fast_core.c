/* Hyper Fast C コア（Issue #503）。探索中の動的確保は行わない（コンテキストは呼び出し側が1回だけ確保する）。 */

#ifndef _WIN32
#define _POSIX_C_SOURCE 200809L
#endif

#include "kadoka/hyper_fast/hyper_fast_core.h"

#include <string.h>
#include <time.h>
#ifdef _WIN32
#include <windows.h>
#endif

#define HF_INF 1000000
#define HF_MATE 30000
#define HF_MAX_STAGE_BASE 3
#define HF_CAP_MAX 96
#define HF_TT_SIZE 256
#define HF_KING 8

/* 方向 i の (dx, dy_rel)。dy_rel は手番から見て前が +1 */
static const int8_t kDirDx[8] = {0, 1, 1, 1, 0, -1, -1, -1};
static const int8_t kDirDyRel[8] = {1, 1, 0, -1, -1, -1, 0, 1};
/* PieceType ごとの1歩利きと走り利きの方向ビット */
static const uint8_t kStepMask[15] = {0, 1, 0, 0, 171, 215, 0, 0, 255, 215, 215, 215, 215, 85, 170};
static const uint8_t kSlideMask[15] = {0, 0, 1, 0, 0, 0, 170, 85, 0, 0, 0, 0, 0, 170, 85};
/* 成り駒の対応（成れない駒は 0） */
static const uint8_t kPromoted[15] = {0, 9, 10, 11, 12, 0, 13, 14, 0, 0, 0, 0, 0, 0, 0};
/* 持ち駒へ戻すときの種類 */
static const uint8_t kUnpromoted[15] = {0, 1, 2, 3, 4, 5, 6, 7, 8, 1, 2, 3, 4, 6, 7};
/* 段階ごとの不確かさ。順位を変えうる度合いの上限として refinement の優先度に使う */
static const int32_t kUncertainty[16] = {2000, 1000, 600, 300, 150, 75, 40, 20, 10, 5, 2, 1, 0, 0, 0, 0};

typedef struct hf_work {
    uint8_t board[81];
    uint8_t hands[2][7];
    uint8_t side;
    uint8_t ksq[2];
    int32_t mat;
    uint64_t hash;
} hf_work;

typedef struct hf_undo {
    uint8_t moved;
    uint8_t captured;
    uint8_t prev_ksq;
    int32_t mat;
    uint64_t hash;
} hf_undo;

typedef struct hf_cand {
    hf_move mv;
    int32_t score;
    int32_t delta_eval;
    int32_t extra;
    int32_t pos;
    int32_t tact;
    int32_t hang;
    int32_t reply;
    int32_t qv;
    uint8_t stage;
    uint8_t flags;
    uint8_t ptype;
    uint8_t active;
    uint8_t dropped;
    uint8_t scanned;
    int16_t initial_rank;
    uint16_t rank;
} hf_cand;

typedef struct hf_tt_entry {
    uint64_t key;
    int32_t value;
    int16_t depth;
    int16_t valid;
} hf_tt_entry;

typedef struct hf_cap {
    hf_move mv;
    int32_t key;
} hf_cap;

struct hf_context {
    hf_params prm;
    uint64_t zob_piece[32][81];
    uint64_t zob_hand[2][7][19];
    uint64_t zob_side;
    hf_work root;
    hf_work w;
    hf_cand cand[HF_MAX_MOVES];
    uint16_t order[HF_MAX_MOVES];
    hf_tt_entry tt[HF_TT_SIZE];
    hf_traj_event traj[HF_TRAJ_CAPACITY];
    hf_move fallback;
    hf_move hint;
    int32_t has_hint;
    int32_t eval_before;
    int32_t kd_before;
    uint32_t order_n;
    uint32_t legal_n;
    uint32_t scan_pos;
    uint32_t active_n;
    uint32_t target_k;
    uint32_t best_index;
    uint32_t has_best;
    uint32_t traj_n;
    uint32_t traj_overflow;
    int32_t traj_on;
    int32_t begun;
    int32_t scan_done;
    int32_t narrowed;
    int32_t aborted;
    int32_t q_left;
    int32_t best_score;
    uint32_t stop_reason;
    uint32_t abort_reason;
    uint32_t best_changes;
    uint32_t rank_changes;
    uint32_t dropped;
    uint32_t revived;
    uint64_t work_units;
    uint64_t updates;
    uint64_t probes;
    uint64_t cache_hits;
    uint64_t t_begin;
    uint64_t t_fallback;
    uint64_t t_scan;
    uint64_t t_stable;
    uint64_t t_total;
    hf_limits lim;
    int32_t timing_on;
    uint32_t poll_counter;
};

/*
{
  "責務": { "hf_abi_version": "ABI の版を返す" },
  "戻り値": { "version": "HF_ABI_VERSION" }
}
*/
uint32_t hf_abi_version(void) {
    return HF_ABI_VERSION;
}

/*
{
  "責務": { "hf_core_version": "C コアの版文字列を返す" },
  "戻り値": { "version": "HF_CORE_VERSION" }
}
*/
const char* hf_core_version(void) {
    return HF_CORE_VERSION;
}

/*
{
  "責務": { "hf_context_size": "コンテキストに必要なバイト数を返す" },
  "戻り値": { "size": "sizeof(hf_context)" }
}
*/
size_t hf_context_size(void) {
    return sizeof(hf_context);
}

/*
{
  "責務": { "hf_now_ns": "単調時計の現在時刻（ns）を返す" },
  "戻り値": { "now": "単調増加の ns" }
}
*/
uint64_t hf_now_ns(void) {
#ifdef _WIN32
    static LARGE_INTEGER frequency;
    LARGE_INTEGER counter;
    if (frequency.QuadPart == 0) {
        QueryPerformanceFrequency(&frequency);
    }
    QueryPerformanceCounter(&counter);
    return (uint64_t)((counter.QuadPart * 1000000000ULL) / (uint64_t)frequency.QuadPart);
#else
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000000ULL + (uint64_t)ts.tv_nsec;
#endif
}

/*
{
  "責務": { "hf_params_preset": "プリセット番号から重みを埋める" },
  "処理": ["0 は手書きの既定値を入れる", "1 は offline 学習済みの tiny 重みを入れる（学習結果は doc/ai/search/HYPER_FAST_V1.md に記録）"],
  "引数": { "out": "書き込み先", "preset_id": "プリセット番号" },
  "戻り値": { "ok": "0 で成功、-1 は未知のプリセット" }
}
*/
int hf_params_preset(hf_params* out, int preset_id) {
    static const int32_t kValues[15] = {0, 100, 300, 400, 500, 600, 800, 1000, 0, 600, 600, 600, 600, 1000, 1200};
    if (out == NULL || (preset_id != 0 && preset_id != 1)) {
        return -1;
    }
    memset(out, 0, sizeof(*out));
    memcpy(out->piece_value, kValues, sizeof(kValues));
    out->w_capture = 16;
    out->w_promo = 8;
    out->w_check = 16;
    out->w_hang = 16;
    out->w_king_danger = 16;
    out->w_attack_delta = 16;
    out->w_activity = 16;
    out->w_locality = 16;
    out->w_king_move = 16;
    out->k_base = 12;
    out->k_min = 4;
    out->k_max = 24;
    out->reserve_slots = 2;
    out->diversity_slots = 2;
    out->tactical_slots = 3;
    out->prune_margin = 400;
    out->revive_margin = 150;
    out->max_qdepth = 3;
    out->full_stages = 2;
    out->q_node_budget = 96;
    out->preset_id = preset_id;
    if (preset_id == 1) {
        /* 学習結果。hyper_fast_bench tune 80（学習局面 seed 1001、teacher は αβ 玉安全評価 深さ 3、160 work unit）で得た重み */
        out->w_capture = 24;
        out->w_hang = 32;
        out->w_attack_delta = 20;
    }
    return 0;
}

/*
{
  "責務": { "splitmix": "決定的な疑似乱数を1つ進めて返す（zobrist 表の生成用）" },
  "引数": { "state": "乱数の状態（更新される）" },
  "戻り値": { "value": "64bit 乱数" }
}
*/
static uint64_t splitmix(uint64_t* state) {
    uint64_t z = (*state += 0x9E3779B97F4A7C15ULL);
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL;
    return z ^ (z >> 31);
}

/*
{
  "責務": { "hf_init": "コンテキストを初期化する" },
  "処理": ["重みをコピーする", "zobrist 表を決定的に作る"],
  "引数": { "ctx": "領域", "params": "重み" },
  "戻り値": { "ok": "0 で成功、-1 は引数不正" }
}
*/
int hf_init(hf_context* ctx, const hf_params* params) {
    uint64_t state = 0x4B41444F4B41ULL;
    int i;
    int j;
    int k;
    if (ctx == NULL || params == NULL) {
        return -1;
    }
    memset(ctx, 0, sizeof(*ctx));
    ctx->prm = *params;
    for (i = 0; i < 32; ++i) {
        for (j = 0; j < 81; ++j) {
            ctx->zob_piece[i][j] = splitmix(&state);
        }
    }
    for (i = 0; i < 2; ++i) {
        for (j = 0; j < 7; ++j) {
            for (k = 0; k < 19; ++k) {
                ctx->zob_hand[i][j][k] = splitmix(&state);
            }
        }
    }
    ctx->zob_side = splitmix(&state);
    return 0;
}

/*
{
  "責務": { "hf_enable_trajectory": "candidate trajectory の記録を切り替える" },
  "引数": { "ctx": "コンテキスト", "enabled": "1で有効" }
}
*/
void hf_enable_trajectory(hf_context* ctx, int enabled) {
    ctx->traj_on = enabled ? 1 : 0;
}

/*
{
  "責務": { "hf_set_hint": "opening hint の着手を指定する" },
  "引数": { "ctx": "コンテキスト", "hint": "ヒントの着手" }
}
*/
void hf_set_hint(hf_context* ctx, hf_move hint) {
    ctx->hint = hint;
    ctx->has_hint = 1;
}

/*
{
  "責務": { "hf_clear_hint": "opening hint を取り消す（次の探索から加点しない。Issue #503）" },
  "引数": { "ctx": "コンテキスト" },
  "副作用": { "has_hint": "0 になる" }
}
*/
void hf_clear_hint(hf_context* ctx) {
    ctx->has_hint = 0;
}

/*
{
  "責務": { "piece_sign": "駒コードの符号（先手 +1、後手 -1）を返す" },
  "引数": { "p": "駒コード" },
  "戻り値": { "sign": "+1 または -1" }
}
*/
static inline int piece_sign(uint8_t p) {
    return (p & HF_COLOR_WHITE_BIT) ? -1 : 1;
}

/*
{
  "責務": { "piece_pst": "駒の前進（活動度）の cp を返す。玉は前進するほど減点する" },
  "引数": { "c": "コンテキスト", "type": "駒の種類", "white": "後手なら 1", "sq": "升" },
  "戻り値": { "value": "cp" }
}
*/
static inline int32_t piece_pst(const hf_context* c, int type, int white, int sq) {
    const int rank = sq / 9 + 1;
    const int progress = white ? rank - 1 : 9 - rank;
    const int32_t value = (int32_t)progress * c->prm.w_activity / 4;
    return type == HF_KING ? -value : value;
}

/*
{
  "責務": { "board_value": "盤上の駒の価値と活動度の合計（駒の色の符号なし）を返す" },
  "引数": { "c": "コンテキスト", "p": "駒コード", "sq": "升" },
  "戻り値": { "value": "cp" }
}
*/
static inline int32_t board_value(const hf_context* c, uint8_t p, int sq) {
    const int type = p & 15;
    return c->prm.piece_value[type] + piece_pst(c, type, (p & HF_COLOR_WHITE_BIT) ? 1 : 0, sq);
}

/*
{
  "責務": { "work_init": "変換済み局面から作業用の局面を作り、評価値・玉位置・hash を求める" },
  "引数": { "c": "コンテキスト", "w": "書き込み先", "pos": "変換済み局面" }
}
*/
static void work_init(const hf_context* c, hf_work* w, const hf_position* pos) {
    int sq;
    int side;
    int t;
    memset(w, 0, sizeof(*w));
    memcpy(w->board, pos->board, 81);
    memcpy(w->hands, pos->hands, sizeof(w->hands));
    w->side = pos->side ? 1 : 0;
    w->ksq[0] = HF_NO_SQUARE;
    w->ksq[1] = HF_NO_SQUARE;
    for (sq = 0; sq < 81; ++sq) {
        const uint8_t p = w->board[sq];
        if (p != 0) {
            w->mat += piece_sign(p) * board_value(c, p, sq);
            w->hash ^= c->zob_piece[p & 31][sq];
            if ((p & 15) == HF_KING) {
                w->ksq[(p & HF_COLOR_WHITE_BIT) ? 1 : 0] = (uint8_t)sq;
            }
        }
    }
    for (side = 0; side < 2; ++side) {
        for (t = 0; t < 7; ++t) {
            const int count = w->hands[side][t] > 18 ? 18 : w->hands[side][t];
            w->mat += (side == 0 ? 1 : -1) * count * c->prm.piece_value[t + 1];
            w->hash ^= c->zob_hand[side][t][count];
        }
    }
    if (w->side) {
        w->hash ^= c->zob_side;
    }
}

/*
{
  "責務": { "eval_side": "手番側視点の FastScore を返す" },
  "引数": { "w": "作業局面" },
  "戻り値": { "score": "cp" }
}
*/
static inline int32_t eval_side(const hf_work* w) {
    return w->side ? -w->mat : w->mat;
}

/*
{
  "責務": { "hand_key_swap": "持ち駒の枚数が変わるときの hash を更新する" },
  "引数": { "c": "コンテキスト", "w": "作業局面", "side": "色", "t": "持ち駒の種類添字", "from": "元の枚数", "to": "新しい枚数" }
}
*/
static inline void hand_key_swap(const hf_context* c, hf_work* w, int side, int t, int from, int to) {
    w->hash ^= c->zob_hand[side][t][from > 18 ? 18 : from] ^ c->zob_hand[side][t][to > 18 ? 18 : to];
}

/*
{
  "責務": { "in_zone": "升が手番側の敵陣（成れる3段）にあるかを返す" },
  "引数": { "side": "手番", "sq": "升" },
  "戻り値": { "in": "敵陣なら 1" }
}
*/
static inline int in_zone(int side, int sq) {
    const int rank = sq / 9 + 1;
    return side == 0 ? rank <= 3 : rank >= 7;
}

/*
{
  "責務": { "work_make": "着手を作業局面へ反映する。評価値・玉位置・hash は差分で更新する" },
  "処理": ["打つ手は持ち駒を減らす", "取った駒は成りを戻して持ち駒へ加える"],
  "引数": { "c": "コンテキスト", "w": "作業局面", "mv": "着手", "u": "取り消し用の記録の書き込み先" },
  "副作用": { "w": "盤面・持ち駒・手番・評価値・hash が更新される" }
}
*/
static void work_make(const hf_context* c, hf_work* w, hf_move mv, hf_undo* u) {
    const int side = w->side;
    const int to = mv.to;
    uint8_t p;
    u->mat = w->mat;
    u->hash = w->hash;
    u->prev_ksq = w->ksq[side];
    u->captured = w->board[to];
    if (mv.from == HF_NO_SQUARE) {
        const int t = mv.drop_piece - 1;
        const int count = w->hands[side][t];
        p = (uint8_t)(mv.drop_piece | (side ? HF_COLOR_WHITE_BIT : 0));
        u->moved = p;
        w->hands[side][t] = (uint8_t)(count - 1);
        hand_key_swap(c, w, side, t, count, count - 1);
        w->mat -= (side ? -1 : 1) * c->prm.piece_value[mv.drop_piece];
    } else {
        p = w->board[mv.from];
        u->moved = p;
        w->mat -= piece_sign(p) * board_value(c, p, mv.from);
        w->hash ^= c->zob_piece[p & 31][mv.from];
        w->board[mv.from] = 0;
        if (mv.promote) {
            p = (uint8_t)((p & HF_COLOR_WHITE_BIT) | kPromoted[p & 15]);
        }
    }
    if (u->captured != 0) {
        const int ct = kUnpromoted[u->captured & 15];
        w->mat -= piece_sign(u->captured) * board_value(c, u->captured, to);
        w->hash ^= c->zob_piece[u->captured & 31][to];
        if (ct >= 1 && ct <= 7) {
            const int count = w->hands[side][ct - 1];
            w->hands[side][ct - 1] = (uint8_t)(count + 1);
            hand_key_swap(c, w, side, ct - 1, count, count + 1);
            w->mat += (side ? -1 : 1) * c->prm.piece_value[ct];
        }
    }
    w->board[to] = p;
    w->mat += piece_sign(p) * board_value(c, p, to);
    w->hash ^= c->zob_piece[p & 31][to];
    if ((p & 15) == HF_KING) {
        w->ksq[side] = (uint8_t)to;
    }
    w->side = (uint8_t)(side ^ 1);
    w->hash ^= c->zob_side;
}

/*
{
  "責務": { "work_unmake": "work_make を取り消し、盤面・持ち駒・手番・評価値・玉位置・hash を元へ戻す" },
  "引数": { "w": "作業局面", "mv": "取り消す着手", "u": "work_make が書いた記録" }
}
*/
static void work_unmake(hf_work* w, hf_move mv, const hf_undo* u) {
    const int side = w->side ^ 1;
    const int to = mv.to;
    w->side = (uint8_t)side;
    w->board[to] = u->captured;
    if (u->captured != 0) {
        const int ct = kUnpromoted[u->captured & 15];
        if (ct >= 1 && ct <= 7) {
            w->hands[side][ct - 1] = (uint8_t)(w->hands[side][ct - 1] - 1);
        }
    }
    if (mv.from == HF_NO_SQUARE) {
        w->hands[side][mv.drop_piece - 1] = (uint8_t)(w->hands[side][mv.drop_piece - 1] + 1);
    } else {
        w->board[mv.from] = u->moved;
    }
    w->ksq[side] = u->prev_ksq;
    w->mat = u->mat;
    w->hash = u->hash;
}

/*
{
  "責務": { "count_attackers": "升へ利いている指定色の駒の数と、その最小の価値を返す（飛び駒は先頭の駒だけ数える）" },
  "引数": { "c": "コンテキスト", "board": "盤面", "sq": "対象の升", "color": "利きを数える色（0/1）", "lowest": "最小の価値の書き込み先（NULL 可）" },
  "戻り値": { "count": "利きの数" }
}
*/
static int count_attackers(const hf_context* c, const uint8_t* board, int sq, int color, int32_t* lowest) {
    const int x = sq % 9;
    const int y = sq / 9;
    const int fwd = color == 0 ? -1 : 1;
    int count = 0;
    int32_t low = HF_INF;
    int i;
    int dxk;
    for (i = 0; i < 8; ++i) {
        const int dx = kDirDx[i];
        const int dy = kDirDyRel[i] * fwd;
        int ax = x - dx;
        int ay = y - dy;
        int k = 1;
        while (ax >= 0 && ax < 9 && ay >= 0 && ay < 9) {
            const uint8_t p = board[ay * 9 + ax];
            if (p != 0) {
                if (((p & HF_COLOR_WHITE_BIT) ? 1 : 0) == color) {
                    const int t = p & 15;
                    const int ok = (k == 1 && ((kStepMask[t] >> i) & 1)) || ((kSlideMask[t] >> i) & 1);
                    if (ok) {
                        const int32_t v = t == HF_KING ? 10000 : c->prm.piece_value[t];
                        ++count;
                        if (v < low) {
                            low = v;
                        }
                    }
                }
                break;
            }
            ax -= dx;
            ay -= dy;
            ++k;
        }
    }
    for (dxk = -1; dxk <= 1; dxk += 2) {
        const int ax = x - dxk;
        const int ay = y - 2 * fwd;
        if (ax >= 0 && ax < 9 && ay >= 0 && ay < 9) {
            const uint8_t p = board[ay * 9 + ax];
            if ((p & 15) == 3 && p != 0 && (((p & HF_COLOR_WHITE_BIT) ? 1 : 0) == color)) {
                ++count;
                if (c->prm.piece_value[3] < low) {
                    low = c->prm.piece_value[3];
                }
            }
        }
    }
    if (lowest != NULL) {
        *lowest = low;
    }
    return count;
}

/*
{
  "責務": { "gen_attacks": "駒1枚の利きの升を列挙する（空き升と相手の駒の升を含み、自分の駒の升は含めない）" },
  "引数": { "board": "盤面", "p": "駒コード", "from": "駒の升", "out": "書き込み先", "cap": "out の容量" },
  "戻り値": { "count": "列挙した数" }
}
*/
static int gen_attacks(const uint8_t* board, uint8_t p, int from, uint8_t* out, int cap) {
    const int type = p & 15;
    const int color = (p & HF_COLOR_WHITE_BIT) ? 1 : 0;
    const int fwd = color == 0 ? -1 : 1;
    const int x = from % 9;
    const int y = from / 9;
    int n = 0;
    int i;
    for (i = 0; i < 8; ++i) {
        const int dx = kDirDx[i];
        const int dy = kDirDyRel[i] * fwd;
        const int step = (kStepMask[type] >> i) & 1;
        const int slide = (kSlideMask[type] >> i) & 1;
        int nx = x + dx;
        int ny = y + dy;
        if (!step && !slide) {
            continue;
        }
        while (nx >= 0 && nx < 9 && ny >= 0 && ny < 9) {
            const uint8_t q = board[ny * 9 + nx];
            if (q != 0 && (((q & HF_COLOR_WHITE_BIT) ? 1 : 0) == color)) {
                break;
            }
            if (n < cap) {
                out[n++] = (uint8_t)(ny * 9 + nx);
            }
            if (q != 0 || !slide) {
                break;
            }
            nx += dx;
            ny += dy;
        }
    }
    if (type == 3) {
        int dxk;
        for (dxk = -1; dxk <= 1; dxk += 2) {
            const int nx = x + dxk;
            const int ny = y + 2 * fwd;
            if (nx >= 0 && nx < 9 && ny >= 0 && ny < 9) {
                const uint8_t q = board[ny * 9 + nx];
                if (q == 0 || (((q & HF_COLOR_WHITE_BIT) ? 1 : 0) != color)) {
                    if (n < cap) {
                        out[n++] = (uint8_t)(ny * 9 + nx);
                    }
                }
            }
        }
    }
    return n;
}

/*
{
  "責務": { "loss_if_attacked": "升にある駒が取り合いで失う価値の見積もり（SEE-lite）を返す" },
  "処理": ["相手の利きが無ければ 0", "味方の利きが無ければ駒の価値", "あれば、駒の価値から相手の最小利きの価値を引いた値（負は 0）"],
  "引数": { "c": "コンテキスト", "board": "盤面", "sq": "升" },
  "戻り値": { "loss": "cp。玉と空き升は 0" }
}
*/
static int32_t loss_if_attacked(const hf_context* c, const uint8_t* board, int sq) {
    const uint8_t p = board[sq];
    const int color = (p & HF_COLOR_WHITE_BIT) ? 1 : 0;
    int32_t enemy_low = 0;
    int32_t value;
    int32_t loss;
    if (p == 0 || (p & 15) == HF_KING) {
        return 0;
    }
    if (count_attackers(c, board, sq, color ^ 1, &enemy_low) == 0) {
        return 0;
    }
    value = c->prm.piece_value[p & 15];
    if (count_attackers(c, board, sq, color, NULL) == 0) {
        return value;
    }
    loss = value - enemy_low;
    return loss > 0 ? loss : 0;
}

/*
{
  "責務": { "max_threat": "指定色の駒が取り合いで失う最大の価値を返す" },
  "引数": { "c": "コンテキスト", "board": "盤面", "color": "色" },
  "戻り値": { "loss": "cp" }
}
*/
static int32_t max_threat(const hf_context* c, const uint8_t* board, int color) {
    int32_t best = 0;
    int sq;
    for (sq = 0; sq < 81; ++sq) {
        const uint8_t p = board[sq];
        if (p != 0 && (((p & HF_COLOR_WHITE_BIT) ? 1 : 0) == color)) {
            const int32_t loss = loss_if_attacked(c, board, sq);
            if (loss > best) {
                best = loss;
            }
        }
    }
    return best;
}

/*
{
  "責務": { "king_danger": "指定色の玉の周りで、相手の利きがある升の数を返す" },
  "引数": { "c": "コンテキスト", "w": "作業局面", "color": "玉の色" },
  "戻り値": { "count": "利きのある隣接升の数（玉が無ければ 0）" }
}
*/
static int king_danger(const hf_context* c, const hf_work* w, int color) {
    const int k = w->ksq[color];
    int count = 0;
    int dx;
    int dy;
    if (k == HF_NO_SQUARE) {
        return 0;
    }
    for (dy = -1; dy <= 1; ++dy) {
        for (dx = -1; dx <= 1; ++dx) {
            const int nx = k % 9 + dx;
            const int ny = k / 9 + dy;
            if ((dx != 0 || dy != 0) && nx >= 0 && nx < 9 && ny >= 0 && ny < 9) {
                const uint8_t q = w->board[ny * 9 + nx];
                if ((q == 0 || (((q & HF_COLOR_WHITE_BIT) ? 1 : 0) == color)) &&
                    count_attackers(c, w->board, ny * 9 + nx, color ^ 1, NULL) > 0) {
                    ++count;
                }
            }
        }
    }
    return count;
}

/*
{
  "責務": { "poll_abort": "中断旗と hard deadline を確かめ、立っていれば中断理由を記録して 1 を返す" },
  "引数": { "c": "コンテキスト" },
  "戻り値": { "abort": "中断すべきなら 1" }
}
*/
static int poll_abort(hf_context* c) {
    if (c->aborted) {
        return 1;
    }
    if (c->lim.cancel != NULL && *c->lim.cancel != 0) {
        c->aborted = 1;
        c->abort_reason = HF_STOP_CANCEL;
        return 1;
    }
    if (c->lim.deadline_ns != 0 && hf_now_ns() >= c->lim.deadline_ns) {
        c->aborted = 1;
        c->abort_reason = HF_STOP_DEADLINE;
        return 1;
    }
    return 0;
}

/*
{
  "責務": { "gen_captures": "手番側の取る手（擬似合法）を価値の高い獲物・安い駒の順で列挙する" },
  "処理": ["敵陣へ入る、または敵陣から出る駒は成る手にする", "玉を取る手が見つかったら king_hit を立てる"],
  "引数": { "c": "コンテキスト", "w": "作業局面", "out": "書き込み先", "king_hit": "玉を取れるときに 1 を書く" },
  "戻り値": { "count": "列挙した数" }
}
*/
static int gen_captures(const hf_context* c, const hf_work* w, hf_cap* out, int* king_hit) {
    const int side = w->side;
    uint8_t targets[40];
    int n = 0;
    int sq;
    *king_hit = 0;
    for (sq = 0; sq < 81; ++sq) {
        const uint8_t p = w->board[sq];
        int count;
        int i;
        if (p == 0 || (((p & HF_COLOR_WHITE_BIT) ? 1 : 0) != side)) {
            continue;
        }
        count = gen_attacks(w->board, p, sq, targets, 40);
        for (i = 0; i < count; ++i) {
            const uint8_t q = w->board[targets[i]];
            if (q != 0) {
                const int type = p & 15;
                hf_move mv;
                int32_t key;
                if ((q & 15) == HF_KING) {
                    *king_hit = 1;
                    return n;
                }
                mv.from = (uint8_t)sq;
                mv.to = targets[i];
                mv.drop_piece = 0;
                mv.promote = (uint8_t)(kPromoted[type] != 0 && (in_zone(side, sq) || in_zone(side, targets[i])));
                key = c->prm.piece_value[q & 15] * 16 - c->prm.piece_value[type] / 8;
                if (n < HF_CAP_MAX) {
                    int j = n++;
                    while (j > 0 && out[j - 1].key < key) {
                        out[j] = out[j - 1];
                        --j;
                    }
                    out[j].mv = mv;
                    out[j].key = key;
                }
            }
        }
    }
    return n;
}

/*
{
  "責務": { "qsearch": "取り合いだけの静的探索（fail-soft negamax）。小キャッシュと節点数の上限を使う" },
  "処理": ["節点ごとに probes を増やし、16節点ごとに中断旗と期限を確かめる", "stand-pat と取る手だけを読む", "玉を取れる局面は詰みの値を返す"],
  "引数": { "c": "コンテキスト", "w": "作業局面", "alpha": "下限", "beta": "上限", "depth": "残りの深さ", "ply": "根からの手数" },
  "戻り値": { "value": "手番側視点の値。中断時は 0（呼び出し側が aborted で捨てる）" }
}
*/
static int32_t qsearch(hf_context* c, hf_work* w, int32_t alpha, int32_t beta, int depth, int ply) {
    hf_cap caps[HF_CAP_MAX];
    int king_hit;
    int n;
    int i;
    int32_t stand;
    int32_t best;
    int32_t a;
    const int32_t alpha_orig = alpha;
    hf_tt_entry* entry;
    ++c->probes;
    if ((c->probes & 15u) == 0 && poll_abort(c)) {
        return 0;
    }
    if (c->aborted) {
        return 0;
    }
    stand = eval_side(w);
    if (depth <= 0 || c->q_left <= 0) {
        return stand;
    }
    --c->q_left;
    entry = &c->tt[w->hash & (HF_TT_SIZE - 1)];
    if (entry->valid && entry->key == w->hash && entry->depth >= depth) {
        ++c->cache_hits;
        return entry->value;
    }
    if (stand >= beta) {
        return stand;
    }
    n = gen_captures(c, w, caps, &king_hit);
    if (king_hit) {
        return HF_MATE - ply;
    }
    best = stand;
    a = stand > alpha ? stand : alpha;
    for (i = 0; i < n; ++i) {
        hf_undo u;
        int32_t v;
        work_make(c, w, caps[i].mv, &u);
        v = -qsearch(c, w, -beta, -a, depth - 1, ply + 1);
        work_unmake(w, caps[i].mv, &u);
        if (c->aborted) {
            return 0;
        }
        if (v > best) {
            best = v;
            if (v > a) {
                a = v;
            }
            if (a >= beta) {
                break;
            }
        }
    }
    if (best > alpha_orig && best < beta) {
        entry->key = w->hash;
        entry->value = best;
        entry->depth = (int16_t)depth;
        entry->valid = 1;
    }
    return best;
}

/*
{
  "責務": { "can_drop": "駒を升へ打てるか（二歩・行き所のない駒）を判定する" },
  "引数": { "w": "作業局面", "side": "打つ側", "type": "駒の種類", "sq": "升" },
  "戻り値": { "ok": "打てるなら 1" }
}
*/
static int can_drop(const hf_work* w, int side, int type, int sq) {
    const int rank = sq / 9 + 1;
    const int last = side == 0 ? 1 : 9;
    const int second = side == 0 ? 2 : 8;
    if (type == 1 || type == 2) {
        if (rank == last) {
            return 0;
        }
    }
    if (type == 3 && (rank == last || rank == second)) {
        return 0;
    }
    if (type == 1) {
        int r;
        const int file = sq % 9;
        for (r = 0; r < 9; ++r) {
            const uint8_t p = w->board[r * 9 + file];
            if (p != 0 && (p & 15) == 1 && (((p & HF_COLOR_WHITE_BIT) ? 1 : 0) == side)) {
                return 0;
            }
        }
    }
    return 1;
}

/*
{
  "責務": { "gen_all_moves": "手番側の擬似合法手（移動と打ち）をすべて列挙する。自玉の王手放置は除かない（静的探索が玉を取る手で弾く）" },
  "引数": { "w": "作業局面", "out": "書き込み先", "cap": "out の容量" },
  "戻り値": { "count": "列挙した数" }
}
*/
static int gen_all_moves(const hf_work* w, hf_move* out, int cap) {
    const int side = w->side;
    uint8_t targets[40];
    int n = 0;
    int sq;
    int t;
    for (sq = 0; sq < 81; ++sq) {
        const uint8_t p = w->board[sq];
        int count;
        int i;
        if (p == 0 || (((p & HF_COLOR_WHITE_BIT) ? 1 : 0) != side)) {
            continue;
        }
        count = gen_attacks(w->board, p, sq, targets, 40);
        for (i = 0; i < count; ++i) {
            const int type = p & 15;
            const int to = targets[i];
            const int rank = to / 9 + 1;
            const int last = side == 0 ? 1 : 9;
            const int second = side == 0 ? 2 : 8;
            const int can_promote = kPromoted[type] != 0 && (in_zone(side, sq) || in_zone(side, to));
            const int must =
                (type == 1 || type == 2) ? rank == last : (type == 3 ? (rank == last || rank == second) : 0);
            if (!must && n < cap) {
                out[n].from = (uint8_t)sq;
                out[n].to = (uint8_t)to;
                out[n].drop_piece = 0;
                out[n].promote = 0;
                ++n;
            }
            if (can_promote && n < cap) {
                out[n].from = (uint8_t)sq;
                out[n].to = (uint8_t)to;
                out[n].drop_piece = 0;
                out[n].promote = 1;
                ++n;
            }
        }
    }
    for (t = 1; t <= 7; ++t) {
        if (w->hands[side][t - 1] == 0) {
            continue;
        }
        for (sq = 0; sq < 81; ++sq) {
            if (w->board[sq] == 0 && can_drop(w, side, t, sq) && n < cap) {
                out[n].from = HF_NO_SQUARE;
                out[n].to = (uint8_t)sq;
                out[n].drop_piece = (uint8_t)t;
                out[n].promote = 0;
                ++n;
            }
        }
    }
    return n;
}

/*
{
  "責務": { "full_reply": "相手の全擬似合法手それぞれに静的探索を付けて、相手視点の最善値を返す（2 手読み + 静的探索）。全応手が玉を取られるなら詰みとして大きな負の値になる" },
  "引数": { "c": "コンテキスト", "w": "着手後の作業局面（相手の手番）", "qdepth": "各応手後の静的探索の深さ", "budget": "応手ごとの節点数の上限" },
  "戻り値": { "value": "相手視点の値。中断時は 0" }
}
*/
static int32_t full_reply(hf_context* c, hf_work* w, int qdepth, int budget) {
    hf_move moves[HF_MAX_MOVES];
    int n = gen_all_moves(w, moves, HF_MAX_MOVES);
    int32_t best = -HF_INF;
    int i;
    for (i = 0; i < n; ++i) {
        hf_undo u;
        int32_t v;
        c->q_left = budget;
        work_make(c, w, moves[i], &u);
        v = -qsearch(c, w, -HF_INF, HF_INF, qdepth, 2);
        work_unmake(w, moves[i], &u);
        if (c->aborted) {
            return 0;
        }
        if (v > best) {
            best = v;
        }
    }
    return best;
}

/*
{
  "責務": { "traj_emit": "candidate trajectory のイベントを1件記録する（無効時は何もしない。あふれたら数だけ数える）" },
  "引数": { "c": "コンテキスト", "kind": "イベント種別", "idx": "候補の添字" }
}
*/
static void traj_emit(hf_context* c, int kind, uint32_t idx) {
    if (!c->traj_on) {
        return;
    }
    if (c->traj_n >= HF_TRAJ_CAPACITY) {
        ++c->traj_overflow;
        return;
    }
    {
        hf_traj_event* e = &c->traj[c->traj_n++];
        e->work = (uint32_t)c->work_units;
        e->index = (uint16_t)idx;
        e->kind = (uint8_t)kind;
        e->stage = c->cand[idx].stage;
        e->rank = c->cand[idx].rank;
        e->pad = 0;
        e->score = c->cand[idx].score;
    }
}

/*
{
  "責務": { "cand_total": "候補の段階に応じた FastScore を合成する" },
  "処理": ["段階1: 静的差分 + 補正 + 位置 - 取られる危険", "段階2: + 戦術項", "段階3: 危険を全駒の最大脅威へ置換", "段階4以上: 静的探索の値へ置換"],
  "引数": { "c": "コンテキスト", "k": "候補" },
  "戻り値": { "score": "cp（手番側視点）" }
}
*/
static int32_t cand_total(const hf_context* c, const hf_cand* k) {
    const int32_t hang_w = c->prm.w_hang;
    if (k->stage <= 1) {
        return k->delta_eval + k->extra + k->pos - k->hang * hang_w / 16;
    }
    if (k->stage == 2) {
        return k->delta_eval + k->extra + k->pos + k->tact - k->hang * hang_w / 16;
    }
    if (k->stage == 3) {
        return k->delta_eval + k->extra + k->pos + k->tact - k->reply * hang_w / 16;
    }
    return k->qv + k->extra + k->pos + k->tact;
}

/*
{
  "責務": { "piece_class": "候補の分類（取り・王手・成り）をフラグにする" },
  "引数": { "capture": "取りなら 1", "check": "王手なら 1", "promo": "成りなら 1" },
  "戻り値": { "flags": "bit0 取り、bit1 王手、bit2 成り" }
}
*/
static inline uint8_t piece_class(int capture, int check, int promo) {
    return (uint8_t)((capture ? 1 : 0) | (check ? 2 : 0) | (promo ? 4 : 0));
}

/*
{
  "責務": { "stage1": "cheap scan。候補1件の静的差分・取り/成りの補正・王手・位置・取られる危険を求める" },
  "処理": ["make して手番側視点の評価差を求める", "王手信号と目的地の危険を求めて unmake する"],
  "引数": { "c": "コンテキスト", "idx": "合法手の添字" },
  "副作用": { "cand[idx]": "stage=1 と各項が入る" }
}
*/
static void stage1(hf_context* c, uint32_t idx) {
    hf_cand* k = &c->cand[idx];
    hf_work* w = &c->w;
    const hf_move mv = k->mv;
    const int side = w->side;
    const int enemy = side ^ 1;
    const uint8_t victim = w->board[mv.to];
    const uint8_t mover = mv.from == HF_NO_SQUARE ? (uint8_t)mv.drop_piece : (uint8_t)(w->board[mv.from] & 15);
    hf_undo u;
    int check;
    int32_t extra = 0;
    int32_t pos = 0;
    k->ptype = mover;
    work_make(c, w, mv, &u);
    k->delta_eval = -eval_side(w) - c->eval_before;
    if (victim != 0) {
        extra += c->prm.piece_value[victim & 15] * (c->prm.w_capture - 16) / 16;
    }
    if (mv.promote) {
        extra += (c->prm.piece_value[kPromoted[mover]] - c->prm.piece_value[mover]) * c->prm.w_promo / 16;
    }
    check = w->ksq[enemy] != HF_NO_SQUARE && count_attackers(c, w->board, w->ksq[enemy], side, NULL) > 0;
    if (check) {
        pos += 60 * c->prm.w_check / 16;
    }
    if (w->ksq[enemy] != HF_NO_SQUARE) {
        const int kx = w->ksq[enemy] % 9;
        const int ky = w->ksq[enemy] / 9;
        const int dx = mv.to % 9 > kx ? mv.to % 9 - kx : kx - mv.to % 9;
        const int dy = mv.to / 9 > ky ? mv.to / 9 - ky : ky - mv.to / 9;
        pos += (16 - dx - dy) * c->prm.w_locality / 16;
    }
    if (mover == HF_KING && victim == 0) {
        pos -= 20 * c->prm.w_king_move / 16;
    }
    if (c->has_hint && c->hint.from == mv.from && c->hint.to == mv.to && c->hint.drop_piece == mv.drop_piece &&
        c->hint.promote == mv.promote) {
        pos += 100;
    }
    k->hang = loss_if_attacked(c, w->board, mv.to);
    work_unmake(w, mv, &u);
    k->extra = extra;
    k->pos = pos;
    k->flags = piece_class(victim != 0, check, mv.promote);
    k->stage = 1;
    c->probes += 2;
}

/*
{
  "責務": { "stage2": "1手の戦術 probe。新しく利く敵駒の脅威と、敵玉の周りの利きの増減を求める" },
  "引数": { "c": "コンテキスト", "idx": "合法手の添字" },
  "副作用": { "cand[idx]": "stage=2 と tact が入る" }
}
*/
static void stage2(hf_context* c, uint32_t idx) {
    hf_cand* k = &c->cand[idx];
    hf_work* w = &c->w;
    const int side = w->side;
    const int enemy = side ^ 1;
    hf_undo u;
    uint8_t targets[40];
    int32_t threat = 0;
    int32_t tact;
    int count;
    int i;
    work_make(c, w, k->mv, &u);
    count = gen_attacks(w->board, w->board[k->mv.to], k->mv.to, targets, 40);
    for (i = 0; i < count; ++i) {
        if (w->board[targets[i]] != 0) {
            const int32_t loss = loss_if_attacked(c, w->board, targets[i]);
            if (loss > threat) {
                threat = loss;
            }
        }
    }
    tact = threat * c->prm.w_attack_delta / 64;
    tact += (king_danger(c, w, enemy) - c->kd_before) * 6 * c->prm.w_king_danger / 16;
    work_unmake(w, k->mv, &u);
    k->tact = tact;
    k->stage = 2;
    c->probes += 4;
}

/*
{
  "責務": { "stage3": "相手の forcing reply scan。着手後に相手が取り合いで得る最大の価値を求める" },
  "引数": { "c": "コンテキスト", "idx": "合法手の添字" },
  "副作用": { "cand[idx]": "stage=3 と reply が入る" }
}
*/
static void stage3(hf_context* c, uint32_t idx) {
    hf_cand* k = &c->cand[idx];
    hf_undo u;
    work_make(c, &c->w, k->mv, &u);
    k->reply = max_threat(c, c->w.board, c->w.side ^ 1);
    work_unmake(&c->w, k->mv, &u);
    k->stage = 3;
    c->probes += 8;
}

/*
{
  "責務": { "stage_q": "shallow selective search。着手後の取り合いを静的探索で読み、評価差を求める" },
  "処理": ["段階 n の深さは n-3", "中断されたら更新を捨てて 0 を返す"],
  "引数": { "c": "コンテキスト", "idx": "合法手の添字" },
  "戻り値": { "ok": "更新を適用できれば 1、中断なら 0" }
}
*/
static int stage_q(hf_context* c, uint32_t idx) {
    hf_cand* k = &c->cand[idx];
    hf_undo u;
    int32_t value;
    const int next = (int)k->stage + 1;
    const int qstages = HF_MAX_STAGE_BASE + c->prm.max_qdepth;
    work_make(c, &c->w, k->mv, &u);
    if (next <= qstages) {
        c->q_left = c->prm.q_node_budget;
        value = -qsearch(c, &c->w, -HF_INF, HF_INF, next - HF_MAX_STAGE_BASE, 1);
    } else {
        const int f = next - qstages;
        value = -full_reply(c, &c->w, 2 * f, 32 * f);
    }
    work_unmake(&c->w, k->mv, &u);
    if (c->aborted) {
        return 0;
    }
    k->qv = value - c->eval_before;
    k->stage = (uint8_t)next;
    return 1;
}

/*
{
  "責務": { "better": "候補 a が候補 b より上位かを返す（評価値の降順、同点は添字の昇順）" },
  "引数": { "c": "コンテキスト", "a": "候補の添字", "b": "候補の添字" },
  "戻り値": { "result": "a が上位なら 1" }
}
*/
static inline int better(const hf_context* c, uint32_t a, uint32_t b) {
    const int32_t sa = c->cand[a].score;
    const int32_t sb = c->cand[b].score;
    return sa > sb || (sa == sb && a < b);
}

/*
{
  "責務": { "order_insert": "新しく採点した候補を順位表へ挿入する" },
  "引数": { "c": "コンテキスト", "idx": "候補の添字" },
  "副作用": { "order": "挿入位置より後ろを1つずつ下げ、各候補の rank を更新する" }
}
*/
static void order_insert(hf_context* c, uint32_t idx) {
    uint32_t pos = c->order_n;
    while (pos > 0 && better(c, idx, c->order[pos - 1])) {
        c->order[pos] = c->order[pos - 1];
        c->cand[c->order[pos]].rank = (uint16_t)pos;
        --pos;
    }
    c->order[pos] = (uint16_t)idx;
    c->cand[idx].rank = (uint16_t)pos;
    ++c->order_n;
}

/*
{
  "責務": { "order_fix": "評価値が変わった候補を順位表の正しい位置へ動かし、順位の入れ替わり数を数える" },
  "引数": { "c": "コンテキスト", "idx": "候補の添字" },
  "副作用": { "order": "対象を上下へ動かす", "rank_changes": "順位が変わった候補数を足す" }
}
*/
static void order_fix(hf_context* c, uint32_t idx) {
    uint32_t pos = c->cand[idx].rank;
    while (pos > 0 && better(c, idx, c->order[pos - 1])) {
        c->order[pos] = c->order[pos - 1];
        c->cand[c->order[pos]].rank = (uint16_t)pos;
        ++c->rank_changes;
        --pos;
    }
    while (pos + 1 < c->order_n && better(c, c->order[pos + 1], idx)) {
        c->order[pos] = c->order[pos + 1];
        c->cand[c->order[pos]].rank = (uint16_t)pos;
        ++c->rank_changes;
        ++pos;
    }
    c->order[pos] = (uint16_t)idx;
    c->cand[idx].rank = (uint16_t)pos;
}

/*
{
  "責務": { "note_best": "best_so_far が替わったかを調べ、替わっていれば記録して時刻を取る" },
  "引数": { "c": "コンテキスト" },
  "副作用": { "best_index": "順位表の先頭へ更新", "best_changes": "替わった回数を足す", "t_stable": "timing 有効時に時刻を記録" }
}
*/
static void note_best(hf_context* c) {
    if (c->order_n == 0) {
        return;
    }
    if (!c->has_best || c->best_index != c->order[0]) {
        if (c->has_best) {
            ++c->best_changes;
        }
        c->best_index = c->order[0];
        c->has_best = 1;
        traj_emit(c, 4, c->best_index);
        if (c->timing_on) {
            c->t_stable = hf_now_ns() - c->t_begin;
        }
    }
    c->best_score = c->cand[c->best_index].score;
}

/*
{
  "責務": { "hf_begin": "局面と正本の合法手を受け取り、fallback を確保して候補表を準備する（Phase 0）" },
  "処理": ["合法手が無ければ停止理由を NO_MOVES にする", "先頭の合法手を deterministic fallback として best に置く", "合法手が1つなら即返せる状態にする", "root の評価値と玉の周りの利きを求める"],
  "引数": { "ctx": "初期化済みコンテキスト", "pos": "変換済み局面", "legal": "正本の合法手", "count": "合法手数" },
  "戻り値": { "ok": "0 で成功、-1 は引数不正" }
}
*/
int hf_begin(hf_context* ctx, const hf_position* pos, const hf_move* legal, uint32_t count) {
    uint32_t i;
    if (ctx == NULL || pos == NULL || (count > 0 && legal == NULL) || count > HF_MAX_MOVES) {
        return -1;
    }
    {
        /* 重みを保ったまま探索状態だけを消す */
        const hf_params prm = ctx->prm;
        const int32_t traj_on = ctx->traj_on;
        const hf_move hint = ctx->hint;
        const int32_t has_hint = ctx->has_hint;
        for (i = 0; i < HF_TT_SIZE; ++i) {
            ctx->tt[i].valid = 0;
        }
        ctx->order_n = 0;
        ctx->scan_pos = 0;
        ctx->active_n = 0;
        ctx->target_k = 0;
        ctx->best_index = 0;
        ctx->has_best = 0;
        ctx->traj_n = 0;
        ctx->traj_overflow = 0;
        ctx->scan_done = 0;
        ctx->narrowed = 0;
        ctx->aborted = 0;
        ctx->best_score = 0;
        ctx->stop_reason = HF_STOP_NONE;
        ctx->best_changes = 0;
        ctx->rank_changes = 0;
        ctx->dropped = 0;
        ctx->revived = 0;
        ctx->work_units = 0;
        ctx->updates = 0;
        ctx->probes = 0;
        ctx->cache_hits = 0;
        ctx->t_fallback = 0;
        ctx->t_scan = 0;
        ctx->t_stable = 0;
        ctx->t_total = 0;
        ctx->poll_counter = 0;
        ctx->prm = prm;
        ctx->traj_on = traj_on;
        ctx->hint = hint;
        ctx->has_hint = has_hint;
    }
    ctx->t_begin = hf_now_ns();
    work_init(ctx, &ctx->root, pos);
    ctx->w = ctx->root;
    ctx->eval_before = eval_side(&ctx->w);
    ctx->kd_before = ctx->w.ksq[ctx->w.side ^ 1] == HF_NO_SQUARE ? 0 : king_danger(ctx, &ctx->w, ctx->w.side ^ 1);
    ctx->legal_n = count;
    memset(&ctx->lim, 0, sizeof(ctx->lim));
    for (i = 0; i < count; ++i) {
        hf_cand* k = &ctx->cand[i];
        memset(k, 0, sizeof(*k));
        k->mv = legal[i];
        k->initial_rank = -1;
    }
    ctx->begun = 1;
    if (count == 0) {
        memset(&ctx->fallback, 0, sizeof(ctx->fallback));
        ctx->stop_reason = HF_STOP_NO_MOVES;
        return 0;
    }
    ctx->fallback = legal[0];
    ctx->best_index = 0;
    ctx->has_best = 0;
    if (count == 1) {
        ctx->stop_reason = HF_STOP_SINGLE_MOVE;
        ctx->cand[0].score = 0;
        ctx->cand[0].scanned = 1;
        ctx->order[0] = 0;
        ctx->order_n = 1;
        ctx->scan_pos = 1;
        ctx->scan_done = 1;
        ctx->has_best = 1;
    }
    ctx->t_fallback = hf_now_ns() - ctx->t_begin;
    return 0;
}

/*
{
  "責務": { "scan_unit": "cheap scan を1件進める（1 work unit）。採点した候補は逐次 best_so_far へ反映する" },
  "引数": { "c": "コンテキスト" }
}
*/
static void scan_unit(hf_context* c) {
    const uint32_t idx = c->scan_pos++;
    hf_cand* k = &c->cand[idx];
    stage1(c, idx);
    k->score = cand_total(c, k);
    k->scanned = 1;
    order_insert(c, idx);
    traj_emit(c, 0, idx);
    note_best(c);
    ++c->work_units;
    if (c->scan_pos >= c->legal_n) {
        uint32_t r;
        c->scan_done = 1;
        for (r = 0; r < c->order_n; ++r) {
            c->cand[c->order[r]].initial_rank = (int16_t)r;
        }
        if (c->timing_on) {
            c->t_scan = hf_now_ns() - c->t_begin;
        }
    }
}

/*
{
  "責務": { "clamp_i": "整数を範囲へ丸める" },
  "引数": { "v": "値", "lo": "下限", "hi": "上限" },
  "戻り値": { "value": "丸めた値" }
}
*/
static inline int32_t clamp_i(int32_t v, int32_t lo, int32_t hi) {
    return v < lo ? lo : (v > hi ? hi : v);
}

/*
{
  "責務": { "narrow": "Phase 2。上位 K を active にし、tactical・diversity の枠を足す。K は合法手数と残り予算から決める" },
  "引数": { "c": "コンテキスト" },
  "副作用": { "cand.active": "選んだ候補が 1 になる", "active_n": "active 数" }
}
*/
static void narrow(hf_context* c) {
    uint32_t k = (uint32_t)c->prm.k_base;
    uint32_t r;
    uint32_t added;
    uint32_t seen_types = 0;
    if (c->lim.max_work_units != 0) {
        const uint64_t left = c->lim.max_work_units > c->work_units ? c->lim.max_work_units - c->work_units : 0;
        k = (uint32_t)clamp_i((int32_t)(left > 1000000 ? 1000000 : left) / 6, c->prm.k_min, c->prm.k_max);
    }
    if (k > c->order_n) {
        k = c->order_n;
    }
    c->target_k = k;
    for (r = 0; r < k; ++r) {
        c->cand[c->order[r]].active = 1;
        seen_types |= 1u << (c->cand[c->order[r]].ptype & 15);
        ++c->active_n;
    }
    added = 0;
    for (r = k; r < c->order_n && added < (uint32_t)c->prm.tactical_slots && c->active_n < HF_MAX_ACTIVE; ++r) {
        hf_cand* m = &c->cand[c->order[r]];
        if ((m->flags & 3u) != 0) {
            m->active = 1;
            seen_types |= 1u << (m->ptype & 15);
            ++c->active_n;
            ++added;
        }
    }
    added = 0;
    for (r = k; r < c->order_n && added < (uint32_t)c->prm.diversity_slots && c->active_n < HF_MAX_ACTIVE; ++r) {
        hf_cand* m = &c->cand[c->order[r]];
        if (!m->active && !((seen_types >> (m->ptype & 15)) & 1u)) {
            m->active = 1;
            seen_types |= 1u << (m->ptype & 15);
            ++c->active_n;
            ++added;
        }
    }
    c->narrowed = 1;
    ++c->work_units;
}

/*
{
  "責務": { "max_stage": "refinement が到達する最大の段階を返す" },
  "引数": { "c": "コンテキスト" },
  "戻り値": { "stage": "3 + max_qdepth" }
}
*/
static inline int max_stage(const hf_context* c) {
    return HF_MAX_STAGE_BASE + c->prm.max_qdepth + c->prm.full_stages;
}

/*
{
  "責務": { "promote_reserve": "予備から、最上位の未 active・未 drop 候補を1件 active にする" },
  "引数": { "c": "コンテキスト" },
  "戻り値": { "idx": "昇格した候補の添字。無ければ -1" }
}
*/
static int promote_reserve(hf_context* c) {
    uint32_t r;
    if (c->active_n >= HF_MAX_ACTIVE) {
        return -1;
    }
    for (r = 0; r < c->order_n; ++r) {
        hf_cand* m = &c->cand[c->order[r]];
        if (!m->active && !m->dropped && m->stage < max_stage(c)) {
            m->active = 1;
            ++c->active_n;
            traj_emit(c, 5, c->order[r]);
            return (int)c->order[r];
        }
    }
    return -1;
}

/*
{
  "責務": { "pick_candidate": "追加計算1単位を、今もっとも順位を変えそうな active 候補へ割り当てる" },
  "処理": ["優先度 = 段階の不確かさ - 最善との差。最善自身は加点", "同点は添字の小さい方"],
  "引数": { "c": "コンテキスト" },
  "戻り値": { "idx": "選んだ候補の添字。無ければ -1" }
}
*/
static int pick_candidate(const hf_context* c) {
    int best = -1;
    int32_t best_pri = -HF_INF;
    uint32_t r;
    for (r = 0; r < c->order_n; ++r) {
        const uint32_t idx = c->order[r];
        const hf_cand* m = &c->cand[idx];
        if (m->active && m->stage < max_stage(c)) {
            int32_t gap = c->best_score - m->score;
            int32_t pri;
            if (gap < 0) {
                gap = 0;
            }
            pri = kUncertainty[m->stage & 15] - gap + (r == 0 ? 50 : 0) + ((m->flags & 2u) ? 400 : 0);
            if (pri > best_pri) {
                best_pri = pri;
                best = (int)idx;
            }
        }
    }
    return best;
}

/*
{
  "責務": { "refine_unit": "progressive refinement の候補更新を1回行う（1 work unit）" },
  "処理": ["候補を選び、次の段階を計算する", "中断された更新は捨てる", "順位を直し、best を更新し、prune と予備昇格と復活を行う"],
  "引数": { "c": "コンテキスト" },
  "戻り値": { "result": "1 更新した、0 追加計算が無い、-1 中断で更新を捨てた" }
}
*/
static int refine_unit(hf_context* c) {
    int pick = pick_candidate(c);
    hf_cand* k;
    uint32_t idx;
    int32_t before_best;
    if (pick < 0) {
        pick = promote_reserve(c);
        if (pick < 0) {
            return 0;
        }
    }
    idx = (uint32_t)pick;
    k = &c->cand[idx];
    before_best = c->best_score;
    switch (k->stage) {
    case 1:
        stage2(c, idx);
        break;
    case 2:
        stage3(c, idx);
        break;
    default:
        if (!stage_q(c, idx)) {
            return -1;
        }
        break;
    }
    k->score = cand_total(c, k);
    ++c->updates;
    ++c->work_units;
    order_fix(c, idx);
    traj_emit(c, 1, idx);
    note_best(c);
    if (k->stage >= 3 && k->active && idx != c->best_index && (k->flags & 2u) == 0 &&
        c->active_n > (uint32_t)c->prm.k_min && k->score < c->best_score - c->prm.prune_margin) {
        k->active = 0;
        k->dropped = 1;
        --c->active_n;
        ++c->dropped;
        traj_emit(c, 2, idx);
        (void)promote_reserve(c);
    }
    if (c->best_score < before_best) {
        uint32_t i;
        for (i = 0; i < c->legal_n; ++i) {
            hf_cand* m = &c->cand[i];
            if (m->dropped && m->scanned && c->active_n < HF_MAX_ACTIVE &&
                m->score >= c->best_score - c->prm.revive_margin) {
                m->dropped = 0;
                m->active = 1;
                ++c->active_n;
                ++c->revived;
                traj_emit(c, 3, i);
            }
        }
    }
    return 1;
}

/*
{
  "責務": { "confidence_of": "先頭と次点の差と、先頭の段階から確信度（0..1000）を求める" },
  "引数": { "c": "コンテキスト" },
  "戻り値": { "confidence": "0..1000" }
}
*/
static int32_t confidence_of(const hf_context* c) {
    int32_t gap;
    int32_t stage_part;
    if (c->order_n == 0) {
        return 0;
    }
    if (c->legal_n == 1) {
        return 1000;
    }
    if (c->order_n < 2) {
        return 0;
    }
    gap = c->cand[c->order[0]].score - c->cand[c->order[1]].score;
    gap = gap < 0 ? 0 : gap;
    stage_part = (int32_t)c->cand[c->order[0]].stage * 1000 / (max_stage(c) > 0 ? max_stage(c) : 1);
    return (int32_t)((int64_t)(gap * 1000 / (gap + 100)) * stage_part / 1000);
}

/*
{
  "責務": { "hf_snapshot_get": "いま時点の Best/TopK/Score/Confidence と telemetry を取り出す" },
  "引数": { "ctx": "コンテキスト", "out": "書き込み先" }
}
*/
void hf_snapshot_get(const hf_context* ctx, hf_snapshot* out) {
    uint32_t i;
    memset(out, 0, sizeof(*out));
    if (ctx == NULL || !ctx->begun) {
        return;
    }
    out->legal_count = ctx->legal_n;
    out->scanned = ctx->scan_pos;
    out->scan_done = (uint32_t)ctx->scan_done;
    out->active_k = ctx->active_n;
    out->work_units = ctx->work_units;
    out->candidate_updates = ctx->updates;
    out->probes = ctx->probes;
    out->cache_hits = ctx->cache_hits;
    out->best_changes = ctx->best_changes;
    out->rank_changes = ctx->rank_changes;
    out->dropped = ctx->dropped;
    out->revived = ctx->revived;
    out->stop_reason = ctx->stop_reason;
    out->t_fallback_ns = ctx->t_fallback;
    out->t_scan_ns = ctx->t_scan;
    out->t_stable_ns = ctx->t_stable;
    out->t_total_ns = ctx->t_total;
    if (ctx->legal_n == 0) {
        return;
    }
    if (ctx->order_n > 0) {
        out->best = ctx->cand[ctx->order[0]].mv;
        out->score = ctx->cand[ctx->order[0]].score;
    } else {
        out->best = ctx->fallback;
    }
    out->confidence = confidence_of(ctx);
    out->top_count = ctx->order_n < HF_TOPN ? ctx->order_n : HF_TOPN;
    for (i = 0; i < out->top_count; ++i) {
        const hf_cand* m = &ctx->cand[ctx->order[i]];
        out->top[i].move = m->mv;
        out->top[i].score = m->score;
        out->top[i].stage = m->stage;
        out->top[i].flags = (uint8_t)(m->flags | (m->active ? 8 : 0));
        out->top[i].index = ctx->order[i];
    }
}

/*
{
  "責務": { "hf_run": "停止条件まで cheap scan と progressive refinement を進める" },
  "処理": ["各単位の前に work・probe の上限と中断旗と期限を確かめる", "scan が終わったら narrow し、その後は refine を繰り返す", "追加計算が尽きたら CONVERGED"],
  "引数": { "ctx": "hf_begin 済み", "limits": "停止条件（累計で比較する）", "out": "終了時の snapshot（NULL 可）" },
  "戻り値": { "reason": "停止理由" },
  "副作用": { "best_so_far": "完了した更新だけを反映する" }
}
*/
uint32_t hf_run(hf_context* ctx, const hf_limits* limits, hf_snapshot* out) {
    uint64_t run_start = 0;
    uint32_t reason = HF_STOP_NONE;
    if (ctx == NULL || !ctx->begun) {
        return HF_STOP_NO_MOVES;
    }
    if (ctx->stop_reason == HF_STOP_NO_MOVES || ctx->stop_reason == HF_STOP_SINGLE_MOVE) {
        if (out != NULL) {
            hf_snapshot_get(ctx, out);
        }
        return ctx->stop_reason;
    }
    if (limits != NULL) {
        ctx->lim = *limits;
    } else {
        memset(&ctx->lim, 0, sizeof(ctx->lim));
    }
    ctx->timing_on = ctx->lim.timing;
    ctx->aborted = 0;
    if (ctx->timing_on) {
        run_start = hf_now_ns();
    }
    for (;;) {
        if (ctx->lim.max_work_units != 0 && ctx->work_units >= ctx->lim.max_work_units) {
            reason = HF_STOP_WORK_LIMIT;
            break;
        }
        if (ctx->lim.max_probes != 0 && ctx->probes >= ctx->lim.max_probes) {
            reason = HF_STOP_PROBE_LIMIT;
            break;
        }
        if (!ctx->scan_done) {
            if (((ctx->poll_counter++) & 7u) == 0 && poll_abort(ctx)) {
                reason = ctx->abort_reason;
                break;
            }
            scan_unit(ctx);
        } else if (!ctx->narrowed) {
            narrow(ctx);
        } else {
            int result;
            if (poll_abort(ctx)) {
                reason = ctx->abort_reason;
                break;
            }
            result = refine_unit(ctx);
            if (result < 0) {
                reason = ctx->abort_reason;
                break;
            }
            if (result == 0) {
                reason = HF_STOP_CONVERGED;
                break;
            }
        }
    }
    ctx->stop_reason = reason;
    if (ctx->timing_on) {
        ctx->t_total += hf_now_ns() - run_start;
    }
    if (out != NULL) {
        hf_snapshot_get(ctx, out);
    }
    return reason;
}

/*
{
  "責務": { "hf_candidate_by_rank": "順位順に候補1件を取り出す" },
  "引数": { "ctx": "コンテキスト", "rank": "0が最上位", "out": "書き込み先" },
  "戻り値": { "ok": "0 で成功、-1 は範囲外" }
}
*/
int hf_candidate_by_rank(const hf_context* ctx, uint32_t rank, hf_entry* out) {
    const hf_cand* m;
    if (ctx == NULL || rank >= ctx->order_n) {
        return -1;
    }
    m = &ctx->cand[ctx->order[rank]];
    out->move = m->mv;
    out->score = m->score;
    out->stage = m->stage;
    out->flags = (uint8_t)(m->flags | (m->active ? 8 : 0));
    out->index = ctx->order[rank];
    return 0;
}

/*
{
  "責務": { "hf_candidate_by_index": "合法手配列の添字で候補1件と初期順位・最終順位を取り出す" },
  "引数": { "ctx": "コンテキスト", "index": "添字", "out": "書き込み先", "initial_rank": "初期順位", "final_rank": "いまの順位" },
  "戻り値": { "ok": "0 で成功、-1 は範囲外" }
}
*/
int hf_candidate_by_index(const hf_context* ctx, uint32_t index, hf_entry* out, int32_t* initial_rank,
                          int32_t* final_rank) {
    const hf_cand* m;
    if (ctx == NULL || index >= ctx->legal_n) {
        return -1;
    }
    m = &ctx->cand[index];
    out->move = m->mv;
    out->score = m->score;
    out->stage = m->stage;
    out->flags = (uint8_t)(m->flags | (m->active ? 8 : 0));
    out->index = (uint16_t)index;
    if (initial_rank != NULL) {
        *initial_rank = m->initial_rank;
    }
    if (final_rank != NULL) {
        *final_rank = m->scanned ? (int32_t)m->rank : -1;
    }
    return 0;
}

/*
{
  "責務": { "hf_trajectory_count": "記録したイベント数と、あふれて捨てた数を返す" },
  "引数": { "ctx": "コンテキスト", "overflow": "捨てた数の書き込み先（NULL 可）" },
  "戻り値": { "count": "イベント数" }
}
*/
uint32_t hf_trajectory_count(const hf_context* ctx, uint32_t* overflow) {
    if (overflow != NULL) {
        *overflow = ctx->traj_overflow;
    }
    return ctx->traj_n;
}

/*
{
  "責務": { "hf_trajectory_get": "イベント1件を取り出す" },
  "引数": { "ctx": "コンテキスト", "i": "0 から count-1", "out": "書き込み先" },
  "戻り値": { "ok": "0 で成功、-1 は範囲外" }
}
*/
int hf_trajectory_get(const hf_context* ctx, uint32_t i, hf_traj_event* out) {
    if (i >= ctx->traj_n) {
        return -1;
    }
    *out = ctx->traj[i];
    return 0;
}

/*
{
  "責務": { "hf_static_eval": "手番側視点の FastScore を返す" },
  "引数": { "ctx": "コンテキスト", "pos": "局面" },
  "戻り値": { "score": "cp" }
}
*/
int32_t hf_static_eval(const hf_context* ctx, const hf_position* pos) {
    hf_work w;
    work_init(ctx, &w, pos);
    return eval_side(&w);
}

/*
{
  "責務": { "hf_bench_make_unmake": "指定の着手を make/unmake で往復する時間計測用の関数" },
  "引数": { "ctx": "初期化済みコンテキスト", "pos": "局面", "mv": "合法な着手", "iterations": "往復の回数" },
  "戻り値": { "checksum": "往復後の hash の xor" }
}
*/
uint64_t hf_bench_make_unmake(const hf_context* ctx, const hf_position* pos, hf_move mv, uint32_t iterations) {
    hf_work w;
    uint64_t checksum = 0;
    uint32_t i;
    work_init(ctx, &w, pos);
    for (i = 0; i < iterations; ++i) {
        hf_undo u;
        work_make(ctx, &w, mv, &u);
        checksum ^= w.hash;
        work_unmake(&w, mv, &u);
        checksum ^= w.hash;
    }
    return checksum;
}
