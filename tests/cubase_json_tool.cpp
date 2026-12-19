// cuantify-cubase-json: writes or checks cubase.json from the touchpoint table (src/cubase/touchpoints.cpp).
//   cuantify-cubase-json --write <path>     write the file
//   cuantify-cubase-json --check <path>     exit 0 when the file equals the table's output, 1 otherwise
// Build: cmake --build build --target cuantify-cubase-json
// Symbol kinds: in the monorepo CMakeLists.txt gives the tool the core's symbols.cpp (CORE_MAP_PATH) and every kind is the core
// map's (all 68 symbols are core-map names); a name the core map lacks, and every name in the published mod repository (no
// core source), gets the table's guess: global row = global, signature starting "E8 " = call, else func (see touchpoints_json.cpp).
#include "cubase/touchpoints_json.h"

#include <cstdio>
#include <cstring>
#include <string>

int main(int argc, char** argv)
{
    if (argc != 3 || (std::strcmp(argv[1], "--write") != 0 && std::strcmp(argv[1], "--check") != 0)) {
        std::fprintf(stderr, "usage: cuantify-cubase-json --write|--check <path to cubase.json>\n");
        return 2;
    }
#ifdef CORE_MAP_PATH
    const char* coreMap = CORE_MAP_PATH;
#else
    const char* coreMap = nullptr;
#endif
    if (std::strcmp(argv[1], "--write") == 0) {
        if (!cuantify::cubase::tp::writeCubaseJson(argv[2], coreMap)) {
            std::fprintf(stderr, "cannot write %s\n", argv[2]);
            return 1;
        }
        std::printf("wrote %s\n", argv[2]);
        return 0;
    }
    const std::string why = cuantify::cubase::tp::compareCubaseJson(argv[2], coreMap);
    if (!why.empty()) {
        std::fprintf(stderr, "%s\n", why.c_str());
        return 1;
    }
    std::printf("%s matches the touchpoint table\n", argv[2]);
    return 0;
}
