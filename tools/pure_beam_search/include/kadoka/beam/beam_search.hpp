#pragma once

// {
//   責務: [名前なしBeam Searchの純粋アルゴリズムを提供する。局面や合法手生成に依存せず、子の列挙と評価は BeamGame の派生で与える],
//   依存: [標準ライブラリのみ]
// }

#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <vector>

namespace kadoka::beam {

// 探索木の節を指す不透明な識別子。根は kRootHandle
using NodeHandle = std::size_t;

// 根の節の識別子
inline constexpr NodeHandle kRootHandle = 0;

/*
{
  "責務": { "BeamConfig": "Beam Searchの幅・深さ・評価回数の上限を保持する" },
  "フィールド": {
    "width": "根手ごとの部分木で、各 ply に残す子の数の上限。1以上。既定16は Issue #474 の実装仕様 v1 の値（根手の frontier は根手ごとに分けるため、幅は根手の部分木ごとに数える）",
    "max_depth": "根の手を1手目として数える探索の深さ（plies）。1以上。1なら根手の評価だけになる。既定4は Issue #474 の実装仕様 v1 の値",
    "node_limit": "評価（probe）の回数の上限。上限に達したら探索を止める。既定20000は #474 の暫定値（理由: 同一の評価回数で比べる試験を再現するための上限。#473 の共通予算が決まったら置き換える）"
  },
  "補足": ["既定値は暫定の preset。Issue 本文の確定値ではない（#474）。値は search_config_hash に入る"]
}
*/
struct BeamConfig {
    std::size_t width = 16;
    int max_depth = 4;
    std::uint64_t node_limit = 20000;
};

/*
{
  "責務": { "BeamProbe": "1つの節を評価した結果を保持する" },
  "フィールド": {
    "terminal": "終局（詰み・連続王手の千日手など）なら true",
    "score": "節の手番側の視点の評価値。終局なら終局の値、そうでなければ静的評価"
  }
}
*/
struct BeamProbe {
    bool terminal = false;
    int score = 0;
};

/*
{
  "責務": { "BeamGame": "探索木の子の列挙と節の評価を与える境界。純粋アルゴリズムはこの境界の外に依存しない" },
  "処理": [
    "children: 節の合法な子を、順序を固定して列挙する",
    "probe: 節の終局の有無と手番側の評価値を返す"
  ],
  "補足": [
    "同じ節には同じ結果を返すこと。探索側は結果を覚えて再評価しない",
    "probe の回数が BeamConfig::node_limit に数えられる。children の呼び出しは数えない"
  ]
}
*/
class BeamGame {
  public:
    virtual ~BeamGame() = default;

    // {
    //   責務: [children: 節の合法な子を列挙する],
    //   引数: [node: 子を列挙する節],
    //   戻り値: [children: 子の識別子の列（順序は固定）],
    //   副作用: [なし（実装側の内部状態は増えてよい）],
    //   エラー: [なし]
    // }
    [[nodiscard]] virtual std::vector<NodeHandle> children(NodeHandle node) = 0;

    // {
    //   責務: [probe: 節の終局の有無と手番側の評価値を返す],
    //   引数: [node: 評価する節] [ply: 根からの手数（根の手は1）],
    //   戻り値: [probe: 終局の有無と手番側の評価値],
    //   副作用: [なし（実装側の内部状態は増えてよい）],
    //   エラー: [なし]
    // }
    [[nodiscard]] virtual BeamProbe probe(NodeHandle node, int ply) = 0;
};

/*
{
  "責務": { "StopCheck": "探索を今すぐ止めるかを返す関数（時間上限・中断要求の確認に使う）" },
  "戻り値": { "stop": "止めるなら true" },
  "補足": ["各子の評価の前と、各節の展開の前に呼ばれる"]
}
*/
using StopCheck = std::function<bool()>;

/*
{
  "責務": { "BeamStopReason": "探索が止まった理由を表す" },
  "値": {
    "Completed": "全ての根手の部分木を評価し終えた",
    "NodeLimit": "評価回数の上限に達した",
    "Cancelled": "StopCheck が止めるように答えた",
    "NoMoves": "根に合法手が無かった"
  }
}
*/
enum class BeamStopReason : std::uint8_t {
    Completed,
    NodeLimit,
    Cancelled,
    NoMoves,
};

/*
{
  "責務": { "BeamRootReport": "1つの根手の部分木の評価結果と使ったノード数を保持する" },
  "フィールド": {
    "handle": "根手に対応する節の識別子",
    "complete": "部分木の評価が途中で止まらずに終わったか。false の根手は値を比較に使わない",
    "value": "根の手番側の視点の値（complete の時のみ有効）",
    "nodes": "この根手の部分木で使った評価回数",
    "unexpanded": "枝刈りされて展開されなかった子の数（部分木の未展開数）",
    "approx": "枝刈りが1回でも起きたか。true なら値は近似で、全幅時の minimax とは一致しない"
  }
}
*/
struct BeamRootReport {
    NodeHandle handle = kRootHandle;
    bool complete = false;
    int value = 0;
    std::uint64_t nodes = 0;
    std::size_t unexpanded = 0;
    bool approx = false;
};

/*
{
  "責務": { "BeamResult": "Beam Searchの結果（最良の根手・評価・根手ごとの記録・停止理由）を保持する" },
  "フィールド": {
    "best_index": "完了した根手のうち値が最大の根手の番号（根の子の順）。1つも完了しなければ空",
    "best_score": "best_index の値。空なら0",
    "roots": "根手ごとの記録（根の子の順）。途中で止まった後の根手は complete が false のまま並ぶ",
    "nodes": "全体で使った評価回数",
    "stop": "停止理由"
  }
}
*/
struct BeamResult {
    std::optional<std::size_t> best_index{};
    int best_score = 0;
    std::vector<BeamRootReport> roots{};
    std::uint64_t nodes = 0;
    BeamStopReason stop = BeamStopReason::Completed;
};

/*
{
  "責務": { "run_beam_search": "根手ごとに frontier を分けて段ごとに幅を制限する Beam Search を行い、完了した根手の中で値が最大の手を返す" },
  "処理": [
    "根の子を列挙し、根手を順に処理する",
    "根手の部分木は、各 ply で全ての子を評価し、手番側の評価が上位 width の子だけを残す（同点は列挙順を優先）",
    "残った子のうち、終局でなく max_depth 未満のものを次の ply の frontier にする",
    "各 ply の前に StopCheck と評価回数の上限を確かめ、止めるなら根手の部分木を捨てて終える",
    "完了した部分木は葉から negamax で値を戻す。枝刈りされた子は値に使わない",
    "完了した根手の値の最大を best とする"
  ],
  "引数": {
    "game": "子の列挙と評価を与える境界",
    "config": "幅・深さ・評価回数の上限",
    "should_stop": "時間上限・中断要求を確かめる関数（空なら使わない）"
  },
  "戻り値": { "result": "最良の根手・根手ごとの記録・停止理由" },
  "副作用": ["game の内部状態が増える（子の登録など）"],
  "エラー": {
    "std::invalid_argument": "width が0、または max_depth が1未満の時"
  },
  "補足": [
    "全幅（width が全ての子の数以上）の時は参照 minimax と一致する（reference_negamax と比べる試験を置く）",
    "根手ごとに評価回数を分けて記録するため、根手間の探索量の偏りを確かめられる"
  ]
}
*/
[[nodiscard]] BeamResult run_beam_search(BeamGame& game, const BeamConfig& config, const StopCheck& should_stop);

/*
{
  "責務": { "reference_negamax": "全幅の固定深さ negamax を参照値として返す（枝刈りなし）。試験で全幅の Beam Search と比べるための参照" },
  "処理": [
    "節の終局を probe で確かめ、終局なら終局の値を返す",
    "残りの深さが0の節、または子が無い節は静的評価を返す",
    "子の値の -値 の最大を返す"
  ],
  "引数": {
    "game": "子の列挙と評価を与える境界",
    "node": "評価する節",
    "ply": "根からの手数（根の手は1）",
    "remaining": "残りの深さ（0以上）"
  },
  "戻り値": { "value": "節の手番側の視点の値" },
  "副作用": ["game の内部状態が増える"],
  "エラー": { "なし": "残りの深さが負の値は0として扱う（例外は送出しない）" }
}
*/
[[nodiscard]] int reference_negamax(BeamGame& game, NodeHandle node, int ply, int remaining);

} // namespace kadoka::beam
