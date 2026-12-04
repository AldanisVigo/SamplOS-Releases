// SPDX-License-Identifier: AGPL-3.0-only
// Build with the original XLand! G2 src and framework directories on the include path.
// Run with MPC_PLUGIN_FOLDER pointing to the original bundle containing Content.
#include <Xpand3.cpp>
#include <iomanip>
#include <iostream>
#include <limits>

int main() {
    Xpand3 source;
    if (source.numPrograms() != 278) {
        std::cerr << "Expected the G2 library with 278 factory presets, got "
                  << source.numPrograms() << '\n';
        return 1;
    }
    std::cout << "XLAND_FACTORY_PRESETS_V1\n"
              << std::setprecision(std::numeric_limits<float>::max_digits10);
    for (int i = 0; i < source.numPrograms(); ++i) {
        source.setProgram(i);
        std::cout << i + 1 << '\t' << source.programName(i);
        for (int param = 0; param < source.numParams(); ++param) {
            const auto& id = source.param(param).id;
            // Host display, browser position and meters are derived values.
            if (id.find("library_") == 0 || id.find("peak_") == 0 ||
                id.find("_display") != std::string::npos ||
                id.find("_choose") != std::string::npos ||
                id.find("_browse") != std::string::npos) continue;
            std::cout << '\t' << id << '=' << source.get(param);
        }
        std::cout << '\n';
    }
    return std::cout.good() ? 0 : 2;
}
