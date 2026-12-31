# LDFU simulator: host build of the radio DFU code of this bootloader and of
# the LDFU updater session, run against each other in virtual time.
#
#   make -C test/ldfu run       build and run every scenario
#   make -C test/ldfu run S=loss    one scenario, with its log
#
# Needs a host gcc/g++. On 64-bit Linux the binary is linked at fixed low
# addresses (-no-pie): the bootloader code casts pointers to uint32_t.

ROOT    := ../..
CC      ?= gcc
CXX     ?= g++
OUT     ?= build
X       := $(if $(filter Windows_NT,$(OS)),.exe,)
EXE     := $(OUT)/ldfu_sim$(X)

TC   := $(ROOT)/lib/tinycrypt/lib
INC := -DLDFU -DNRF52840_XXAA -Istub -I$(TC)/include -I$(ROOT)/src/ldfu -I$(ROOT)/src \
       -I$(ROOT)/lib/sdk11/components/libraries/bootloader_dfu \
       -I$(ROOT)/lib/sdk/components/libraries/crc16

WARN  := -Wall -Wno-unused-function -Wno-unused-variable -Wno-unused-but-set-variable \
         -Wno-missing-braces -Wno-maybe-uninitialized
COMMON := -O2 -g $(WARN)
ifneq ($(OS),Windows_NT)
  COMMON += -no-pie -fno-pie
  LDFLAGS += -no-pie
endif

CFLAGS   += $(COMMON) -std=gnu11 -Wno-int-to-pointer-cast -Wno-pointer-to-int-cast $(INC)
CXXFLAGS += $(COMMON) -std=gnu++11 -Wno-sign-compare -Istub -Iupd_stub -Iupdater -I. -I$(ROOT)/src/ldfu -I$(TC)/include

C_SRC   := crc16.c ldfu_sha256.c sha256.c utils.c
CXX_SRC := world.cpp upd_env.cpp scenarios.cpp session.cpp scan.cpp

SHARED := $(patsubst %.c,$(OUT)/%.o,$(C_SRC)) $(patsubst %.cpp,$(OUT)/%.o,$(CXX_SRC))
OBJ    := $(OUT)/bl_unit.o $(SHARED)

vpath %.c   . $(ROOT)/lib/sdk/components/libraries/crc16 $(ROOT)/src/ldfu $(TC)/source
vpath %.cpp . updater

all: $(EXE)

$(OUT):
	mkdir -p $(OUT)

$(OUT)/%.o: %.c | $(OUT)
	$(CC) $(CFLAGS) -c $< -o $@

$(OUT)/%.o: %.cpp | $(OUT)
	$(CXX) $(CXXFLAGS) -c $< -o $@

$(EXE): $(OBJ)
	$(CXX) $(LDFLAGS) $(OBJ) -o $@

run: $(EXE)
	$(EXE) $(if $(S),-v $(S),)

clean:
	rm -rf $(OUT)

.PHONY: all run clean
