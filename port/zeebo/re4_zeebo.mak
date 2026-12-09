# Build in the same VMware BREW SDK/toolchain used by the existing Zeebo ports.
_shortname=$(strip $(if $(strip $(filter ECHO%,$(shell echo))),$(shell for %%g in ("$(1)") do echo. %%~fsg),$(shell cmd /Q /C for %g in ("$(1)") do echo. %%~fsg)))
MAKE_D:=$(call _shortname,$(BREWMP_PLATFORM)/../make.d)
include $(MAKE_D)/defines.min
BUILD_BREWMODS = re4_zeebo
re4_zeebo_C_SRCS = AEEAppGen AEEModGen re4_brew re4_input re4_package re4_fibers re4_context re4_memory re4_kos re4_fs re4_validation re4_engine re4_gles re4_math_aliases re4_zam zeebo_libc vendor/miniz/miniz
re4_zeebo_CIFS = re4_zeebo
re4_zeebo_CPP_SRCS = re4_ta_renderer re4_pvr re4_vblank re4_platform re4_system re4_aica_mixer re4_skin
re4_zeebo_C_SRCS += re4_audio_stream re4_pvr_prim re4_pvr_texture re4_pvr_palette re4_pvr_fog
AEEModGen_CC = $(ARMCC)
INCDIRS := . vendor/hid vendor/miniz \
    ../../include \
    $(BREWMP_PLATFORM_DIR)/connectivity/inc $(BREWMP_PLATFORM_DIR)/database/inc \
    $(BREWMP_PLATFORM_DIR)/deprecated/inc $(BREWMP_PLATFORM_DIR)/hardware/inc \
    $(BREWMP_PLATFORM_DIR)/languages/inc $(BREWMP_PLATFORM_DIR)/media/inc \
    $(BREWMP_PLATFORM_DIR)/networking/inc $(BREWMP_PLATFORM_DIR)/security/inc \
    $(BREWMP_PLATFORM_DIR)/system/inc $(BREWMP_PLATFORM_DIR)/telephony/inc \
    $(BREWMP_PLATFORM_DIR)/ui/inc $(BREWMP_PLATFORM_DIR)/inc $(BREWMP_PLATFORM_DIR)/../inc
INCDIRS += include/override ../3ds/include/override ../3ds/include/kosinc ../3ds/kos3ds/kos
VPATH += .
CC_FLAGS := $(filter-out -Werror,$(CC_FLAGS))
CC_FLAGS += -DRE4DC_ZEEBO=1 -std=gnu99 -O2 -mcpu=arm1136jf-s -mtune=arm1136jf-s \
    -marm -mfloat-abi=soft -fshort-wchar -fno-strict-aliasing \
    -fno-unwind-tables -fno-asynchronous-unwind-tables \
    -ffunction-sections -fdata-sections -fomit-frame-pointer \
    -DMINIZ_NO_STDIO -DMINIZ_NO_TIME -DMINIZ_NO_ARCHIVE_APIS -DMINIZ_NO_ZLIB_APIS
empty :=
CXX_FLAGS := $(filter-out -Werror,$(CXX_FLAGS))
CXX_FLAGS += -DRE4DC_ZEEBO=1 -std=gnu++14 -O2 -mcpu=arm1136jf-s -mtune=arm1136jf-s \
    -marm -mfloat-abi=soft -fshort-wchar -fno-strict-aliasing -fno-exceptions -fno-rtti \
    -fno-threadsafe-statics -fno-unwind-tables -fno-asynchronous-unwind-tables \
    -ffunction-sections -fdata-sections -fomit-frame-pointer -include include/re4dc_zeebo_pre.h
space := $(empty) $(empty)
LD_FLAGS += -nostartfiles$(space) -Wl,--gc-sections$(space) -Wl,--strip-debug$(space)
# Additional -T alias scripts make ld ignore --default-script from the SDK.
# Load the BREW section/segment layout explicitly as well.
LD_FLAGS += -Wl,--script=$(ELF2MOD_LINKER_SCRIPT)$(space)
LD_FLAGS += -Wl,--wrap=malloc,--wrap=calloc,--wrap=realloc,--wrap=free$(space)
LD_FLAGS += -Wl,--wrap=_malloc_r,--wrap=_calloc_r,--wrap=_realloc_r,--wrap=_free_r$(space)
LD_FLAGS += -Wl,--wrap=memalign,--wrap=_memalign_r$(space)
ifneq ($(wildcard generated/engine-vm/link.mk),)
include generated/engine-vm/link.mk
endif
include $(RULES_MIN)
# BREW passes every normal prerequisite ($^) directly to the linker.
# Configuration files must therefore be dependencies of the archive, not MOD inputs.
$(OBJ_DIR)/re4_zeebo.mod: generated/engine-vm/re4_engine.lib
