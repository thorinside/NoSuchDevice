# If RACK_DIR is not defined when calling the Makefile, default to two directories above
RACK_DIR ?= ../..

# corrupter DSP submodule
FLAGS += -Ivendor/corrupter-dsp/include -Ivendor/corrupter-dsp/src

# Corrupter DSP sources
SOURCES += vendor/corrupter-dsp/src/engine.cpp
SOURCES += vendor/corrupter-dsp/src/c_api.cpp
SOURCES += vendor/corrupter-dsp/src/pitch_quantizer.cpp
SOURCES += vendor/corrupter-dsp/src/internal/clock_engine.cpp
SOURCES += vendor/corrupter-dsp/src/internal/corrupt_engine.cpp

# Rack-only Hyperplane sources. Keep the standalone plugin entry point out.
.DEFAULT_GOAL := all
HP := hyperplane
HP_SOURCES := $(HP)/src/Hyperplane.cpp $(HP)/src/HyperplaneWidget.cpp $(wildcard $(HP)/dsp/*.cpp)
SOURCES += $(HP_SOURCES)
$(addprefix build/,$(addsuffix .o,$(HP_SOURCES))): EXTRA_FLAGS += \
	-I$(HP)/dsp -I$(HP)/third_party/aln/plugins \
	-fno-unsafe-math-optimizations -ffp-contract=off

# Plugin sources
SOURCES += $(wildcard src/*.cpp)

# BEAU DSP out-of-tree generation from pinned vendor/beau submodule (read-only)
BEAU_GEN_DIR := build/beau_gen
BEAU_GEN_FILES := $(BEAU_GEN_DIR)/nt_voice.hpp $(BEAU_GEN_DIR)/model.inc
BEAU_DSP_DEPS := scripts/gen_beau_dsp.py \
	vendor/beau/experiments/cello/student/locked.sha256 \
	vendor/beau/experiments/cello/student/checkpoints/selected.txt \
	vendor/beau/experiments/cello/student/voice.hpp \
	vendor/beau/experiments/cello/student/body.inc \
	vendor/beau/nt/performance.patch

$(BEAU_GEN_DIR)/nt_voice.hpp: $(BEAU_DSP_DEPS)
	python3 -B scripts/gen_beau_dsp.py --beau-dir vendor/beau --out-dir $(BEAU_GEN_DIR)

$(BEAU_GEN_DIR)/model.inc: $(BEAU_GEN_DIR)/nt_voice.hpp
	@test -f $@

build/src/Beau.cpp.o: $(BEAU_GEN_FILES)
build/src/Beau.cpp.o: EXTRA_CXXFLAGS += -std=c++17
build/src/Beau.cpp.o: EXTRA_FLAGS += -fno-unsafe-math-optimizations -ffp-contract=off \
	-I$(BEAU_GEN_DIR) \
	-Ivendor/beau/nt \
	-Ivendor/beau/experiments/cello/student

# Add files to the ZIP package when running `make dist`
DISTRIBUTABLES += res
NOTICES := LICENSE THIRD_PARTY_NOTICES.txt $(HP)/third_party/aln/LICENSE \
	vendor/beau/LICENSE vendor/corrupter-dsp/LICENSE
DISTRIBUTABLES += $(NOTICES)
DISTRIBUTABLES += $(wildcard presets)

# Include the Rack plugin Makefile framework
include $(RACK_DIR)/plugin.mk

.PHONY: check-notices
dist: check-notices
check-notices:
	@jq -e '.license == "MIT"' plugin.json >/dev/null
	@for f in $(NOTICES); do \
		test -s "$$f" || { echo "Missing notice: $$f"; exit 1; }; \
	done
