# The one place that says where the vendored naraku is (vendor/naraku/README.md).
# Included by this Makefile, are/Makefile and ../koruby/Makefile.
NARAKU_DIR    := $(abspath $(dir $(lastword $(MAKEFILE_LIST)))vendor/naraku)
NARAKU_INC    := $(NARAKU_DIR)/include
# AGRE_NARAKU_INC: the baked SDs are compiled by the code store's make, which needs the same -I.
NARAKU_CFLAGS := -I$(NARAKU_INC) -DAGRE_NARAKU_INC='"$(NARAKU_INC)"'
NARAKU_SRCS   := $(NARAKU_DIR)/src/encoding/scheme/next.c \
                 $(NARAKU_DIR)/src/encoding/scheme/head.c \
                 $(NARAKU_DIR)/src/encoding/scheme/info.c
NARAKU_HDRS   := $(NARAKU_INC)/naraku/scheme.h $(NARAKU_INC)/naraku/common.h
