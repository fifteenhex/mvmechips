# rtlbridge - mvmechips chips as one static library an emulator links.
#
#   make            build/libmvmechips.a; the C headers are beside this file
#   make check      build and run the library's smoke tests
#   make clean
#
# One archive with one copy of the verilator runtime: two archives that
# each carried it would collide when the emulator links both.
#
# EACH CHIP IS A FRAGMENT, `<chip>.mk` in this directory, so adding a
# chip touches no shared file. A fragment appends to
#
#   MODELS   verilated tops, each built with a prefix (V<model>); the same
#            RTL can be built more than once with different parameters
#   SHIMS    <shim>_shim.cpp, giving the model(s) the C API of
#            mvmechips_<shim>.h
#   TESTS    test_<x>.c smoke tests of the library (not of the chip)
#
# and sets SRC_<model>, TOP_<model> and PAR_<model>.
#
# SPDX-License-Identifier: GPL-2.0-or-later

VERILATOR ?= verilator
RTL       := ../rtl
BUILD     := build
VROOT     ?= $(shell $(VERILATOR) --getenv VERILATOR_ROOT)
VFLAGS    := --cc -O2 --x-assign fast --x-initial fast -Wno-fatal \
             $(addprefix -I,$(wildcard $(RTL)/*/)) $(RTL)/mvmechips.vlt
CXXFLAGS  ?= -O2 -g -fPIC -std=c++17
CFLAGS    ?= -O2 -g -Wall

.DEFAULT_GOAL := all

MODELS :=
SHIMS  :=
TESTS  :=
include $(sort $(wildcard *.mk))

MODEL_LIBS := $(foreach m,$(MODELS),$(BUILD)/$(m)/V$(m)__ALL.a)

define MODEL_RULE
$(BUILD)/$(1)/V$(1)__ALL.a: FORCE
	@mkdir -p $(BUILD)/$(1)
	@$(VERILATOR) $(VFLAGS) --top-module $(TOP_$(1)) --prefix V$(1) $(PAR_$(1)) \
		-Mdir $(BUILD)/$(1) $(SRC_$(1)) > $(BUILD)/$(1)/verilate.log 2>&1 || \
		{ cat $(BUILD)/$(1)/verilate.log; exit 1; }
	@$(MAKE) -s -C $(BUILD)/$(1) -f V$(1).mk V$(1)__ALL.a \
		OPT_FAST="-O2 -fPIC" OPT_SLOW="-O1 -fPIC" CXXFLAGS="-fPIC" > /dev/null
endef
$(foreach m,$(MODELS),$(eval $(call MODEL_RULE,$(m))))

FORCE:

$(BUILD)/rt/verilated.o: $(VROOT)/include/verilated.cpp
	@mkdir -p $(BUILD)/rt
	$(CXX) $(CXXFLAGS) -I$(VROOT)/include -I$(VROOT)/include/vltstd -c $< -o $@
$(BUILD)/rt/verilated_threads.o: $(VROOT)/include/verilated_threads.cpp
	@mkdir -p $(BUILD)/rt
	$(CXX) $(CXXFLAGS) -I$(VROOT)/include -I$(VROOT)/include/vltstd -c $< -o $@

SHIM_INC := $(foreach m,$(MODELS),-I$(BUILD)/$(m)) -I$(VROOT)/include -I$(VROOT)/include/vltstd -I.

$(BUILD)/%_shim.o: %_shim.cpp mvmechips_%.h $(MODEL_LIBS)
	$(CXX) $(CXXFLAGS) $(SHIM_INC) -c $< -o $@

$(BUILD)/libmvmechips.a: $(MODEL_LIBS) $(BUILD)/rt/verilated.o $(BUILD)/rt/verilated_threads.o \
                          $(foreach s,$(SHIMS),$(BUILD)/$(s)_shim.o)
	@rm -f $@
	@rm -rf $(BUILD)/ar && mkdir -p $(BUILD)/ar
	@cd $(BUILD)/ar && for a in $(abspath $(MODEL_LIBS)); do \
		d=$$(basename $$(dirname $$a)); mkdir -p $$d && (cd $$d && ar x $$a); done
	ar rcs $@ $(BUILD)/ar/*/*.o $(BUILD)/rt/*.o $(foreach s,$(SHIMS),$(BUILD)/$(s)_shim.o)
	@rm -rf $(BUILD)/ar
	@echo "built $@"

# The same models and shims without the Verilator runtime, for an emulator
# that already links an archive carrying one: qemu-amiga links
# libamigachips.a, and two copies of the runtime would collide. Both are
# built by this VM's one verilator, so the runtimes are the same version.
$(BUILD)/libmvmechips_models.a: $(BUILD)/libmvmechips.a
	@rm -f $@
	@cp $< $@ && ar d $@ verilated.o verilated_threads.o
	@echo "built $@"

all: $(BUILD)/libmvmechips.a $(BUILD)/libmvmechips_models.a

$(BUILD)/test_%: test_%.c $(BUILD)/libmvmechips.a
	$(CC) $(CFLAGS) -I. $< $(BUILD)/libmvmechips.a -lstdc++ -lpthread -lm -o $@

check: $(addprefix $(BUILD)/,$(TESTS))
	@for t in $(TESTS); do ./$(BUILD)/$$t || exit 1; done
	@echo "rtlbridge: all checks passed"

clean:
	rm -rf $(BUILD)

.PHONY: all check clean FORCE
