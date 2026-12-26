#pragma once

// {
//   責務: [雪の村の死神ユキムラ（Issue #305）を公式 Expert として包む YukiExpert と、Expert の識別情報 ExpertManifest を提供する],
//   依存: [kadoka_shogi_core（局面）] [kadoka_shogi_yukimura（choose_move・TimeProfile・ChoiceResult・OfficialManifest）]
// }

#include "kadoka/position.hpp"
#include "kadoka/yukimura/yukimura.hpp"

#include <cstdint>
#include <string_view>

namespace kadoka::yukimura {

// {
//   責務: [ExpertManifest: Expert の識別情報を保持する。フィールドは OfficialManifest と同じ],
//   フィールド: [id: 識別子（kYukimuraId = "yukimura" #305）] [display_name: 表示名] [network_version: 重みの版（kNetworkVersion = 1 #305）]
//   [search: 探索の方式の説明] [learns: 学習の有無（ユキムラは true #305）],
//   補足: [値の正本は OfficialManifest。make_expert_manifest で複写する]
// }
struct ExpertManifest {
    std::string_view id{};
    std::string_view display_name{};
    std::uint32_t network_version = 0;
    std::string_view search{};
    bool learns = false;
};

// {
//   責務: [make_expert_manifest: OfficialManifest の各フィールドを同じ値で ExpertManifest にする],
//   処理: [1: id・display_name・network_version・search・learns を順に複写する],
//   引数: [manifest: 公式 manifest（例: yukimura_manifest() の戻り値）],
//   戻り値: [expert_manifest: 複写した識別情報],
//   副作用: [なし],
//   エラー: [なし]
// }
[[nodiscard]] ExpertManifest make_expert_manifest(const OfficialManifest& manifest);

// {
//   責務: [YukiExpert: ユキムラの choose_move を包み、局面・応答時間の帯・予算から1手を選ぶ Expert],
//   フィールド: [network_: 重みの参照（寿命は呼び出し側が保つ）]
//   補足: [探索の本体は choose_move に任せ、結果（手・停止理由・trace 相当）を変えずに返す]
// }
class YukiExpert final {
  public:
    // {
    //   責務: [YukiExpert: 重みを参照して Expert を作る],
    //   引数: [network: 重み（寿命は Expert より長いこと）],
    //   戻り値: [expert: 作った Expert],
    //   副作用: [なし],
    //   エラー: [なし]
    // }
    explicit YukiExpert(const Network& network);

    // {
    //   責務: [choose: 予算（ミリ秒）の帯に応じて choose_move で1手を選ぶ],
    //   処理: [1: budget_ms から帯を求める（profile_for_time）] [2: time が求めた帯と名前・上限時間・最大深さで一致するか確かめる]
    //   [3: choose_move(network, position, budget_ms) の結果をそのまま返す],
    //   引数: [position: 局面（変更しない）] [time: 応答時間の帯（TimeProfile）。budget_ms の帯と一致していること]
    //   [budget_ms: 予算（ミリ秒、1以上）],
    //   戻り値: [result: choose_move の選択結果（best_move・score・depth_reached・nodes・profile）],
    //   副作用: [なし],
    //   エラー: [budget_ms が 0 以下、または time が budget_ms の帯と一致しなければ std::invalid_argument]
    // }
    [[nodiscard]] ChoiceResult choose(const shogi::Position& position, const TimeProfile& time,
                                      std::int64_t budget_ms) const;

    // {
    //   責務: [manifest: この Expert の識別情報を返す],
    //   処理: [1: yukimura_manifest() を make_expert_manifest で複写する],
    //   引数: [],
    //   戻り値: [expert_manifest: 識別情報],
    //   副作用: [なし],
    //   エラー: [なし]
    // }
    [[nodiscard]] ExpertManifest manifest() const;

  private:
    const Network& network_;
};

} // namespace kadoka::yukimura
