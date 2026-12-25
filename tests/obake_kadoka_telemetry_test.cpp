#undef NDEBUG
#include "kadoka/obake_kadoka/kadoka_telemetry.hpp"

#include <cassert>
#include <cstdio>
#include <string>
#include <vector>

using namespace kadoka::obake_kadoka;

int main() {
    // 受理と拒否の振り分け: 拒否は legal 対局データに入らず、元の順番を保つ
    {
        const std::vector<KadokaAttempt> attempts = {
            {1, 1, "7g7f", false},
            {1, 2, "2h2i", true},
            {2, 1, "3c3d", false},
            {2, 2, "8c8d", true},
        };
        const KadokaSplitResult first = split_attempts(attempts);
        const KadokaSplitResult second = split_attempts(attempts);
        assert(first.legal_moves == std::vector<std::string>({"2h2i", "8c8d"}));
        assert(first.rejected.size() == 2);
        assert(first.rejected[0].usi == "7g7f" && first.rejected[1].usi == "3c3d");
        assert(first.legal_moves == second.legal_moves);
        for (const std::string& usi : first.legal_moves) {
            assert(usi != "7g7f" && usi != "3c3d");
        }
    }

    // 空の入力: 両方とも空
    {
        const KadokaSplitResult empty = split_attempts({});
        assert(empty.legal_moves.empty());
        assert(empty.rejected.empty());
    }

    // 出どころの検査: 空の項目があれば説明を返し、揃えば空文字列を返す。seed 0 は有効
    {
        KadokaProvenance provenance;
        provenance.generator = "obake_kadoka";
        provenance.engine_version = "stage2";
        provenance.config_hash = "hash";
        provenance.seed = 0;
        assert(validate_provenance(provenance).empty());

        KadokaProvenance no_generator = provenance;
        no_generator.generator.clear();
        assert(!validate_provenance(no_generator).empty());

        KadokaProvenance no_version = provenance;
        no_version.engine_version.clear();
        assert(!validate_provenance(no_version).empty());

        KadokaProvenance no_hash = provenance;
        no_hash.config_hash.clear();
        assert(!validate_provenance(no_hash).empty());
    }

    // sidecar の行: 同じ入力なら同じ文字列になり、必要な key を含む
    {
        KadokaProvenance provenance;
        provenance.generator = "obake_kadoka";
        provenance.engine_version = "stage2";
        provenance.config_hash = "hash";
        provenance.seed = 42;
        const std::string header = provenance_line(provenance);
        assert(header == provenance_line(provenance));
        assert(header.rfind("#provenance\t", 0) == 0);
        assert(header.find("generator=obake_kadoka") != std::string::npos);
        assert(header.find("seed=42") != std::string::npos);

        const KadokaAttempt rejected{3, 2, "1a1b", false};
        const std::string line = rejected_line(rejected);
        assert(line == "turn=3\tattempt=2\tusi=1a1b\taccepted=0");
        assert(rejected_line(KadokaAttempt{3, 2, "1a1b", true}).find("accepted=1") != std::string::npos);
    }

    std::printf("obake_kadoka_telemetry_test: OK\n");
    return 0;
}
