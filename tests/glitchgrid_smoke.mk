# SPDX-License-Identifier: AGPL-3.0-only
build/obj/tests/glitchgrid_smoke.o: tests/glitchgrid_smoke.cpp
	@mkdir -p $(@D)
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) -Wall -Wextra -Werror -c $< -o $@

build/glitchgrid-smoke: build/obj/tests/glitchgrid_smoke.o $(filter-out build/obj/main.o,$(OBJECTS))
	$(CXX) $^ $(LDLIBS) -o $@
