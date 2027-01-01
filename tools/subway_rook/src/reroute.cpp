#include "kadoka/subway/reroute.hpp"

#include <algorithm>
#include <stdexcept>

namespace kadoka::shogi::subway {

namespace {

/*
{
  "責務": { "is_valid_file": "筋の番号が 1〜9 の範囲かを確かめる" },
  "引数": { "file": "筋の番号" },
  "戻り値": { "valid": "範囲内なら真" }
}
*/
bool is_valid_file(int file) {
    return file >= 1 && file <= 9;
}

} /* namespace */

RerouteResult choose_reroute(const std::vector<RookRoute>& routes, int current_file,
                             const std::vector<int>& blocked_files) {
    /* 行き先が無いことを表す 0 と、盤の筋 1〜9 以外は受け付けない */
    if (current_file != 0 && !is_valid_file(current_file)) {
        throw std::invalid_argument("current_file は 0 か 1〜9 でなければなりません");
    }
    for (const int file : blocked_files) {
        if (!is_valid_file(file)) {
            throw std::invalid_argument("blocked_files の筋は 1〜9 でなければなりません");
        }
    }

    const auto is_blocked = [&blocked_files](int file) {
        return std::find(blocked_files.begin(), blocked_files.end(), file) != blocked_files.end();
    };

    /* 現在の行き先が塞がれておらず、路線が残っていれば、その路線を続ける */
    if (current_file != 0 && !is_blocked(current_file)) {
        for (std::size_t index = 0; index < routes.size(); ++index) {
            if (routes[index].destination_file == current_file) {
                return RerouteResult{RerouteDecision::Keep, index};
            }
        }
    }

    /* 塞がれていない最初の路線（良い順）へ転線する。現在の行き先とは別の筋に限る */
    for (std::size_t index = 0; index < routes.size(); ++index) {
        const int file = routes[index].destination_file;
        if (!is_blocked(file) && file != current_file) {
            return RerouteResult{RerouteDecision::Switch, index};
        }
    }

    /* 通れる行き先が無いので、地下鉄を捨てる */
    return RerouteResult{RerouteDecision::Abandon, kNoRouteIndex};
}

} // namespace kadoka::shogi::subway
