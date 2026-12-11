TARGET := FroggersGuitar
SRCS := FroggersGuitar.cpp

# Selects the no-reverb, dry-external-in-parallel build. Set before the
# include: daisy.mk composes DEFS immediately.
DEFS += -DFROGGERS_VARIANT_GUITAR

# `make PROFILE=1` builds with FROGGERS_PROFILE (CpuLoadMeter around the audio callback, load on the
# FUEG row's value area) into build-profile/, so the normal build/ is untouched.
ifeq ($(PROFILE),1)
DEFS += -DFROGGERS_PROFILE=1
BUILD_DIR := build-profile
endif

include ../mk/daisy.mk
