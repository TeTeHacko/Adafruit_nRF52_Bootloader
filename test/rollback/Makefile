# Host test of src/rollback (APP_ROLLBACK): make -C test/rollback
TOP = ../..
TC = $(TOP)/lib/tinycrypt/lib
SRC = test_rollback.c $(TOP)/src/rollback/rollback.c $(TC)/source/sha256.c $(TC)/source/utils.c
OUT ?= /tmp/test_rollback-$(shell id -u)

test:
	$(HOSTCC) -std=gnu11 -g -Wall -Wextra -Wno-int-to-pointer-cast -Wno-pointer-to-int-cast -DAPP_WRITES_SETTINGS -DNRF52840_XXAA \
	  -Imock -I$(TC)/include $(SRC) -o $(OUT)
	$(OUT)

HOSTCC ?= cc
.PHONY: test
