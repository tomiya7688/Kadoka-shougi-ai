#include "kadoka/subway/descendant.hpp"

#include <stdexcept>
#include <string>

namespace kadoka::shogi::subway {

namespace {

/*
{
  "責務": { "bool_text": "真偽値を保存用の文字列にする" },
  "引数": { "value": "真偽値" },
  "戻り値": { "text": "true または false" }
}
*/
std::string bool_text(bool value) {
    return value ? "true" : "false";
}

} /* namespace */

DescendantRecord make_descendant_record(const RookRoute& route, RailwayState state, bool subway_origin,
                                        int reroute_count) {
    /* 迂回の回数は負の値を持たない */
    if (reroute_count < 0) {
        throw std::invalid_argument("reroute_count は 0 以上でなければなりません");
    }
    /* 筋と段は 1〜9 の範囲に限る */
    if (route.destination_file < 1 || route.destination_file > 9) {
        throw std::invalid_argument("destination_file は 1〜9 でなければなりません");
    }
    if (route.underground_rank < 1 || route.underground_rank > 9) {
        throw std::invalid_argument("underground_rank は 1〜9 でなければなりません");
    }

    DescendantRecord record;
    record.subway_origin = subway_origin;
    record.underground_rank = route.underground_rank;
    record.destination_file = route.destination_file;
    record.surface_exit = route.surface_exit;
    record.reroute_count = reroute_count;
    record.bucket = bucket_for_state(state);
    return record;
}

std::string format_descendant_record(const DescendantRecord& record) {
    return "subway_origin=" + bool_text(record.subway_origin) + ";route=" + std::to_string(record.underground_rank) +
           "-" + std::to_string(record.destination_file) + ";surface_exit=" + bool_text(record.surface_exit) +
           ";reroute_count=" + std::to_string(record.reroute_count);
}

int count_reroutes(const std::vector<RailwayState>& history) {
    int count = 0;
    /* 直前の段階。先頭は Rerouting ではないものとして扱う */
    RailwayState previous = RailwayState::Outside;
    for (const RailwayState state : history) {
        /* Rerouting へ入った時だけ1回と数える（続く間は同じ迂回） */
        if (state == RailwayState::Rerouting && previous != RailwayState::Rerouting) {
            ++count;
        }
        previous = state;
    }
    return count;
}

} /* namespace kadoka::shogi::subway */
