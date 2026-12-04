#include "opensampl/shared_arranger_fx_parameters.h"
#include <cassert>
#include <cstring>
int main() {
    using namespace opensampl_fx;
    assert(arrangerParameterCount(2) == 7);
    assert(!std::strcmp(arrangerParameterLabel(2,3), "KNEE"));
    assert(!std::strcmp(arrangerParameterLabel(2,4), "MAKEUP"));
    assert(!std::strcmp(arrangerParameterLabel(2,5), "ATTACK"));
    assert(!std::strcmp(arrangerParameterLabel(2,6), "RELEASE"));
    assert(!std::strcmp(arrangerParameterLabel(4,0), "AMOUNT"));
    assert(arrangerParameterCount(7) == 2);
    assert(arrangerParameterCount(6) == 2);
}
