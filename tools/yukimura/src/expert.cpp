#include "kadoka/yukimura/expert.hpp"

#include <stdexcept>

namespace kadoka::yukimura {

// {
//   責務: [make_expert_manifest: OfficialManifest の各フィールドを同じ値で ExpertManifest にする],
//   処理: [1: id・display_name・network_version・search・learns を順に複写する],
//   引数: [manifest: 公式 manifest（例: yukimura_manifest() の戻り値）],
//   戻り値: [expert_manifest: 複写した識別情報],
//   副作用: [なし],
//   エラー: [なし]
// }
ExpertManifest make_expert_manifest(const OfficialManifest& manifest) {
    return ExpertManifest{manifest.id, manifest.display_name, manifest.network_version, manifest.search,
                          manifest.learns};
}

// {
//   責務: [YukiExpert: 重みを参照して Expert を作る],
//   引数: [network: 重み（寿命は Expert より長いこと）],
//   戻り値: [expert: 作った Expert],
//   副作用: [なし],
//   エラー: [なし]
// }
YukiExpert::YukiExpert(const Network& network) : network_(network) {}

// {
//   責務: [choose: 予算（ミリ秒）の帯に応じて choose_move で1手を選ぶ],
//   処理: [1: budget_ms から帯を求める（profile_for_time）] [2: time が求めた帯と名前・上限時間・最大深さで一致するか確かめる]
//   [3: choose_move(network, position, budget_ms) の結果をそのまま返す],
//   引数: [position: 局面（変更しない）] [time: 応答時間の帯（TimeProfile）。budget_ms の帯と一致していること]
//   [budget_ms: 予算（ミリ秒、1以上）],
//   戻り値: [result: choose_move の選択結果],
//   副作用: [なし],
//   エラー: [budget_ms が 0 以下、または time が budget_ms の帯と一致しなければ std::invalid_argument]
// }
ChoiceResult YukiExpert::choose(const shogi::Position& position, const TimeProfile& time,
                                std::int64_t budget_ms) const {
    // 予算が 0 以下なら profile_for_time が std::invalid_argument を送出する。
    const TimeProfile expected = profile_for_time(budget_ms);
    if (time.name != expected.name || time.time_limit_ms != expected.time_limit_ms ||
        time.max_depth != expected.max_depth)
        throw std::invalid_argument("time profile must match the budget band");
    return choose_move(network_, position, budget_ms);
}

// {
//   責務: [manifest: この Expert の識別情報を返す],
//   処理: [1: yukimura_manifest() を make_expert_manifest で複写する],
//   引数: [],
//   戻り値: [expert_manifest: 識別情報],
//   副作用: [なし],
//   エラー: [なし]
// }
ExpertManifest YukiExpert::manifest() const {
    return make_expert_manifest(yukimura_manifest());
}

} // namespace kadoka::yukimura
