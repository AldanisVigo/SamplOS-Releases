// SPDX-License-Identifier: AGPL-3.0-only
#include "opensampl/opensampl_app.h"

int OpenSamplApp::studioPage() const {
    switch (studioView.load()) {
        case 2: case 3: case 4: return 2;
        case 5: return 3;
        default: return 7;
    }
}
