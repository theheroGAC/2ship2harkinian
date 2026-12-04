export PS3DEV ?= /mnt/d/ps3dev-sdk
export PSL1GHT ?= $(PS3DEV)
PORTLIBS := $(PS3DEV)/portlibs/ppu

CC := $(PS3DEV)/ppu/bin/ppu-gcc
CXX := $(PS3DEV)/ppu/bin/ppu-g++
AS := $(PS3DEV)/ppu/bin/ppu-as
AR := $(PS3DEV)/ppu/bin/ppu-ar
OBJCOPY := $(PS3DEV)/ppu/bin/ppu-objcopy

OBJDIR := build/obj
PCHDIR := build/pch
SHADER_OUT := build/shaders
TARGET := build/2ship.elf
GLOBALS_IO_FIXED_OBJ := build/globals_io-fixed.o
EH_ALLOC_NOCTOR_OBJ := build/eh_alloc-noctor.o

GCC_VER := 13.2.0
BFLAGS := \
	-B$(PS3DEV)/ppu/bin/ \
	-B$(PS3DEV)/ppu/powerpc64-ps3-elf/bin/ \
	-B$(PS3DEV)/ppu/powerpc64-ps3-elf/lib/ \
	-B$(PS3DEV)/ppu/lib/gcc/powerpc64-ps3-elf/$(GCC_VER)/

MACHDEP := $(BFLAGS) -mcpu=cell -m64 -mhard-float -fno-tree-vectorize -fno-tree-slp-vectorize -ffunction-sections -fdata-sections
DEFS := \
	-D__CELLOS_LV2__ \
	-D__NEWLIB__=1 \
	-DF3DEX_GBI_2 \
	-DCONTROLLERBUTTONS_T=uint32_t \
	-DGFX_DEBUG_DISASSEMBLER \
	-DDISABLE_DLL_LOADER \
	-DNDEBUG \
	-DNON_MATCHING \
	-DNON_EQUIVALENT \
	-D_LANGUAGE_C \
	-DSPDLOG_COMPILED_LIB \
	-DSPDLOG_NO_TLS \
	-DSPDLOG_NO_THREAD_ID \
	-DSTBI_NO_THREAD_LOCALS \
	-DSPDLOG_ACTIVE_LEVEL=0 \
	-DLOG_LEVEL_GAME_PRINTS=6 \
	-DIS_BIGENDIAN=1 \
	-DWORDS_BIGENDIAN=1 \
	-DIS_64_BIT=1

SYS_INCLUDES_C := \
	-nostdinc \
	-isystem $(PS3DEV)/ppu/lib/gcc/powerpc64-ps3-elf/$(GCC_VER)/include \
	-isystem $(PS3DEV)/ppu/lib/gcc/powerpc64-ps3-elf/$(GCC_VER)/include-fixed \
	-isystem $(PS3DEV)/ppu/powerpc64-ps3-elf/include \
	-isystem $(PS3DEV)/ppu/include \
	-isystem $(PORTLIBS)/include \
	-isystem $(PORTLIBS)/include/SDL2

SYS_INCLUDES_CXX := \
	-nostdinc \
	-nostdinc++ \
	-isystem $(PS3DEV)/ppu/powerpc64-ps3-elf/include/c++/$(GCC_VER) \
	-isystem $(PS3DEV)/ppu/powerpc64-ps3-elf/include/c++/$(GCC_VER)/powerpc64-ps3-elf \
	-isystem $(PS3DEV)/ppu/powerpc64-ps3-elf/include/c++/$(GCC_VER)/backward \
	-isystem $(PS3DEV)/ppu/lib/gcc/powerpc64-ps3-elf/$(GCC_VER)/include \
	-isystem $(PS3DEV)/ppu/lib/gcc/powerpc64-ps3-elf/$(GCC_VER)/include-fixed \
	-isystem $(PS3DEV)/ppu/powerpc64-ps3-elf/include \
	-isystem $(PS3DEV)/ppu/include \
	-isystem $(PORTLIBS)/include \
	-isystem $(PORTLIBS)/include/SDL2

DEPS_INCLUDES := \
	-Ips3/include \
	-Ips3 \
	-Ideps/imgui \
	-Ideps/imgui/backends \
	-Ideps/spdlog/include \
	-Ideps/json \
	-Ideps/stb \
	-Ideps/dr_libs \
	-Ideps/monocypher \
	-Ideps/thread-pool/include \
	-Iupstream/ZAPDTR/lib/tinyxml2 \
	-Iupstream/ZAPDTR/lib/libgfxd

LUS_INCLUDES := \
	$(DEPS_INCLUDES) \
	-Iupstream/libultraship/include \
	-Iupstream/libultraship/src

MM_INCLUDES := \
	-Iupstream/mm/assets \
	-Iupstream/mm/include \
	-Iupstream/mm/include/PR \
	-Iupstream/mm/src \
	-Iupstream/mm \
	-Iupstream/mm/2s2h \
	-Iupstream/ZAPDTR/ZAPD/resource/type \
	$(LUS_INCLUDES)

PS3_HW_CFLAGS := -std=gnu11 -O2 $(MACHDEP) -MMD -MP -fno-strict-aliasing -fwrapv -Ips3/include $(SYS_INCLUDES_C) -w
GFXD_CFLAGS := -std=gnu11 -O2 $(MACHDEP) -MMD -MP -fno-strict-aliasing -fwrapv -Iupstream/ZAPDTR/lib/libgfxd $(SYS_INCLUDES_C) -w
DEPS_CFLAGS := -std=gnu11 -O2 $(MACHDEP) -MMD -MP -fno-strict-aliasing -fwrapv $(DEFS) $(DEPS_INCLUDES) $(SYS_INCLUDES_C) -w
DEPS_CXXFLAGS := -std=gnu++20 -O2 $(MACHDEP) -MMD -MP -fno-strict-aliasing -fwrapv $(DEFS) $(DEPS_INCLUDES) $(SYS_INCLUDES_CXX) -include ps3/include/ps3_cvars.h -w
LUS_CXXFLAGS_BASE := -std=gnu++20 -O2 $(MACHDEP) -MMD -MP -fno-strict-aliasing -fwrapv -fpermissive $(DEFS) $(LUS_INCLUDES) $(SYS_INCLUDES_CXX) -w
LUS_CXXFLAGS := -I$(PCHDIR) -include lus_pch.h $(LUS_CXXFLAGS_BASE)
MM_CXXFLAGS_BASE := -std=gnu++20 -O2 $(MACHDEP) -MMD -MP -fno-strict-aliasing -fwrapv -fpermissive $(DEFS) $(MM_INCLUDES) $(SYS_INCLUDES_CXX) -w
MM_CXXFLAGS := -I$(PCHDIR) -include mm_pch_cxx.h $(MM_CXXFLAGS_BASE)
MM_CFLAGS := -std=gnu11 -O2 $(MACHDEP) -MMD -MP -fno-strict-aliasing -fwrapv $(DEFS) $(MM_INCLUDES) $(SYS_INCLUDES_C) -include ps3/include/mm_pch_c.h -w
MIXER_CFLAGS := -std=gnu11 -O2 $(MACHDEP) -MMD -MP -fno-strict-aliasing -fwrapv $(DEFS) $(MM_INCLUDES) $(SYS_INCLUDES_C) -include ps3/include/ps3_cvars.h -w

LDFLAGS := $(MACHDEP) -Wl,--gc-sections -Wl,-Map,build/2ship.map -Wl,--wrap=zip_name_locate -Wl,--wrap=zip_close -L$(PS3DEV)/ppu/lib -L$(PS3DEV)/ppu/powerpc64-ps3-elf/lib -L$(PORTLIBS)/lib
LIBS := -lrsx -lgcm_sys -laudio -lio -lsysutil -lsysmodule -lvorbisfile -lvorbis -logg -lzip -lpng -lbz2 -llzma -lzstd -lz -lSDL2 -lrt -llv2 -lm -lstdc++ -lc

CGCOMP := $(PS3DEV)/bin/cgcomp
BIN2S := $(PS3DEV)/bin/bin2s

SHADER_BINS := \
	$(SHADER_OUT)/f3d_vp.bin \
	$(SHADER_OUT)/f3d1_fp.bin \
	$(SHADER_OUT)/f3d2_fp.bin \
	$(SHADER_OUT)/ui_vp.bin \
	$(SHADER_OUT)/ui_fp.bin

SHADER_OBJS := $(patsubst $(SHADER_OUT)/%.bin,$(OBJDIR)/shaders/%.o,$(SHADER_BINS))

PS3_HW_SRC := ps3/ps3_hw.c
PS3_CXX_SRCS := \
	ps3/gfx_rsx.cpp \
	ps3/gfx_wm_ps3.cpp \
	ps3/ps3_font.cpp \
	ps3/ps3_ui.cpp

DEPS_C_SRCS := \
	deps/stb/stb_impl.c \
	deps/monocypher/monocypher.c \
	deps/monocypher/monocypher-ed25519.c \
	upstream/ZAPDTR/lib/libgfxd/gfxd.c \
	upstream/ZAPDTR/lib/libgfxd/uc.c \
	upstream/ZAPDTR/lib/libgfxd/uc_f3d.c \
	upstream/ZAPDTR/lib/libgfxd/uc_f3db.c \
	upstream/ZAPDTR/lib/libgfxd/uc_f3dex.c \
	upstream/ZAPDTR/lib/libgfxd/uc_f3dex2.c \
	upstream/ZAPDTR/lib/libgfxd/uc_f3dexb.c \
	upstream/libultraship/src/ship/utils/glob.c

DEPS_CXX_SRCS := \
	deps/imgui/imgui.cpp \
	deps/imgui/imgui_demo.cpp \
	deps/imgui/imgui_draw.cpp \
	deps/imgui/imgui_tables.cpp \
	deps/imgui/imgui_widgets.cpp \
	deps/imgui/backends/imgui_impl_sdl2.cpp \
	deps/spdlog/src/async.cpp \
	deps/spdlog/src/bundled_fmtlib_format.cpp \
	deps/spdlog/src/cfg.cpp \
	deps/spdlog/src/color_sinks.cpp \
	deps/spdlog/src/file_sinks.cpp \
	deps/spdlog/src/spdlog.cpp \
	deps/spdlog/src/stdout_sinks.cpp \
	upstream/ZAPDTR/lib/tinyxml2/tinyxml2.cpp

LUS_ALL_CXX := $(shell find upstream/libultraship/src -name '*.cpp' | sort)
LUS_EXCLUDED_CXX := \
	$(wildcard upstream/libultraship/src/fast/backends/*.cpp) \
	$(wildcard upstream/libultraship/src/ship/scripting/*.cpp) \
	$(wildcard upstream/libultraship/src/ship/security/*.cpp) \
	upstream/libultraship/src/libultraship/bridge/scriptingbridge.cpp \
	upstream/libultraship/src/ship/audio/CoreAudioAudioPlayer.cpp \
	upstream/libultraship/src/ship/audio/WasapiAudioPlayer.cpp \
	upstream/libultraship/src/ship/port/mobile/MobileImpl.cpp \
	upstream/libultraship/src/ship/resource/archive/OtrArchive.cpp
LUS_CXX_SRCS := $(filter-out $(LUS_EXCLUDED_CXX),$(LUS_ALL_CXX))

MM_2S2H_ALL_CXX := $(shell find upstream/mm/2s2h -name '*.cpp' | sort)
MM_2S2H_EXCLUDED_CXX := $(wildcard upstream/mm/2s2h/Extractor/*.cpp)
MM_2S2H_CXX_SRCS := $(filter-out $(MM_2S2H_EXCLUDED_CXX),$(MM_2S2H_ALL_CXX))

MM_2S2H_C_SRCS := \
	upstream/mm/2s2h/DeveloperTools/BetterMapSelect.c \
	upstream/mm/2s2h/framebuffer_effects.c \
	upstream/mm/2s2h/gu_pc.c \
	upstream/mm/2s2h/mixer.c

MM_DECOMP_C_SRCS := $(shell find upstream/mm/src -name '*.c' \
	! -path 'upstream/mm/src/dmadata/*' \
	! -path 'upstream/mm/src/elf_message/*' \
	! -path 'upstream/mm/src/libultra/*' | sort)

MM_C_OBJS := $(patsubst %.c,$(OBJDIR)/%.c.o,$(MM_2S2H_C_SRCS) $(MM_DECOMP_C_SRCS))
MM_RANDO_CXX_OBJS := $(patsubst %.cpp,$(OBJDIR)/%.cpp.o,$(filter upstream/mm/2s2h/Rando/%,$(MM_2S2H_CXX_SRCS)))
MM_ENH_CXX_OBJS := $(patsubst %.cpp,$(OBJDIR)/%.cpp.o,$(filter upstream/mm/2s2h/Enhancements/%,$(MM_2S2H_CXX_SRCS)))
MM_OTHER_CXX_OBJS := $(patsubst %.cpp,$(OBJDIR)/%.cpp.o,$(filter-out upstream/mm/2s2h/Rando/% upstream/mm/2s2h/Enhancements/%,$(MM_2S2H_CXX_SRCS)))

OBJS := \
	$(GLOBALS_IO_FIXED_OBJ) \
	$(EH_ALLOC_NOCTOR_OBJ) \
	$(SHADER_OBJS) \
	$(patsubst %.c,$(OBJDIR)/%.c.o,$(PS3_HW_SRC)) \
	$(patsubst %.cpp,$(OBJDIR)/%.cpp.o,$(PS3_CXX_SRCS)) \
	$(patsubst %.c,$(OBJDIR)/%.c.o,$(DEPS_C_SRCS)) \
	$(patsubst %.cpp,$(OBJDIR)/%.cpp.o,$(DEPS_CXX_SRCS)) \
	$(patsubst %.cpp,$(OBJDIR)/%.cpp.o,$(LUS_CXX_SRCS)) \
	$(patsubst %.cpp,$(OBJDIR)/%.cpp.o,$(MM_2S2H_CXX_SRCS)) \
	$(MM_C_OBJS)

.PHONY: all clean shaders mm_c_objs mm_rando_objs mm_enh_objs mm_other_objs
.PRECIOUS: $(OBJDIR)/shaders/%.S $(SHADER_BINS)

all: $(TARGET)

shaders: $(SHADER_OBJS)

mm_c_objs: $(MM_C_OBJS)

mm_rando_objs: $(MM_RANDO_CXX_OBJS)

mm_enh_objs: $(MM_ENH_CXX_OBJS)

mm_other_objs: $(MM_OTHER_CXX_OBJS)

$(PCHDIR)/lus_pch.h.gch: ps3/include/lus_pch.h ps3/include/ps3_cvars.h ps3/include/ps3_threads_shim.h
	@mkdir -p $(PCHDIR)
	cp ps3/include/lus_pch.h $(PCHDIR)/lus_pch.h
	$(CXX) -x c++-header $(LUS_CXXFLAGS_BASE) $(PCHDIR)/lus_pch.h -o $@

$(PCHDIR)/mm_pch_cxx.h.gch: ps3/include/mm_pch_cxx.h ps3/include/ps3_cvars.h ps3/include/ps3_threads_shim.h
	@mkdir -p $(PCHDIR)
	cp ps3/include/mm_pch_cxx.h $(PCHDIR)/mm_pch_cxx.h
	$(CXX) -x c++-header $(MM_CXXFLAGS_BASE) $(PCHDIR)/mm_pch_cxx.h -o $@

$(GLOBALS_IO_FIXED_OBJ):
	@mkdir -p $(dir $@)
	cd build && $(AR) x $(PS3DEV)/ppu/powerpc64-ps3-elf/lib/libstdc++.a globals_io.o
	$(OBJCOPY) --rename-section .ctors.65445=.ctors.65420 build/globals_io.o $@
	rm -f build/globals_io.o

$(EH_ALLOC_NOCTOR_OBJ):
	@mkdir -p $(dir $@)
	cd build && $(AR) x $(PS3DEV)/ppu/powerpc64-ps3-elf/lib/libstdc++.a eh_alloc.o
	$(OBJCOPY) -R .ctors -R '.ctors.*' -R .init_array -R '.init_array.*' build/eh_alloc.o $@
	rm -f build/eh_alloc.o

$(TARGET): $(OBJS)
	@mkdir -p $(dir $@)
	@printf "%s\n" $(OBJS) > build/objs.rsp
	$(CXX) $(LDFLAGS) @build/objs.rsp -o $@ $(LIBS)

$(SHADER_OUT)/%_vp.bin: ps3/shaders/%.vp
	@mkdir -p $(dir $@)
	$(CGCOMP) -a -v $< $@

$(SHADER_OUT)/%_fp.bin: ps3/shaders/%.fp
	@mkdir -p $(dir $@)
	$(CGCOMP) -a -f $< $@

$(OBJDIR)/shaders/%.S: $(SHADER_OUT)/%.bin
	@mkdir -p $(dir $@)
	$(BIN2S) -a 64 $< > $@

$(OBJDIR)/shaders/%.o: $(OBJDIR)/shaders/%.S
	@mkdir -p $(dir $@)
	$(AS) $< -o $@

$(OBJDIR)/ps3/ps3_hw.c.o: ps3/ps3_hw.c
	@mkdir -p $(dir $@)
	$(CC) $(PS3_HW_CFLAGS) -c $< -o $@

$(OBJDIR)/ps3/%.cpp.o: ps3/%.cpp $(PCHDIR)/lus_pch.h.gch
	@mkdir -p $(dir $@)
	$(CXX) $(LUS_CXXFLAGS) -c $< -o $@

$(OBJDIR)/deps/%.c.o: deps/%.c
	@mkdir -p $(dir $@)
	$(CC) $(DEPS_CFLAGS) -c $< -o $@

$(OBJDIR)/upstream/ZAPDTR/%.c.o: upstream/ZAPDTR/%.c
	@mkdir -p $(dir $@)
	$(CC) $(GFXD_CFLAGS) -c $< -o $@

$(OBJDIR)/upstream/libultraship/src/ship/utils/glob.c.o: upstream/libultraship/src/ship/utils/glob.c
	@mkdir -p $(dir $@)
	$(CC) $(DEPS_CFLAGS) -Iupstream/libultraship/include -c $< -o $@

$(OBJDIR)/deps/%.cpp.o: deps/%.cpp
	@mkdir -p $(dir $@)
	$(CXX) $(DEPS_CXXFLAGS) -c $< -o $@

$(OBJDIR)/upstream/ZAPDTR/%.cpp.o: upstream/ZAPDTR/%.cpp
	@mkdir -p $(dir $@)
	$(CXX) $(DEPS_CXXFLAGS) -c $< -o $@

$(OBJDIR)/upstream/libultraship/src/fast/interpreter.cpp.o: upstream/libultraship/src/fast/interpreter.cpp $(PCHDIR)/lus_pch.h.gch
	@mkdir -p $(dir $@)
	$(CXX) $(LUS_CXXFLAGS) -O2 --param ggc-min-expand=10 --param ggc-min-heapsize=16384 -c $< -o $@

$(OBJDIR)/upstream/libultraship/%.cpp.o: upstream/libultraship/%.cpp $(PCHDIR)/lus_pch.h.gch
	@mkdir -p $(dir $@)
	$(CXX) $(LUS_CXXFLAGS) -c $< -o $@

$(OBJDIR)/upstream/mm/2s2h/mixer.c.o: upstream/mm/2s2h/mixer.c
	@mkdir -p $(dir $@)
	$(CC) $(MIXER_CFLAGS) -c $< -o $@

$(OBJDIR)/upstream/mm/2s2h/%.c.o: upstream/mm/2s2h/%.c
	@mkdir -p $(dir $@)
	$(CC) $(MM_CFLAGS) -c $< -o $@

$(OBJDIR)/upstream/mm/2s2h/SaveManager/SaveManager.cpp.o: upstream/mm/2s2h/SaveManager/SaveManager.cpp $(PCHDIR)/mm_pch_cxx.h.gch
	@mkdir -p $(dir $@)
	$(CXX) $(MM_CXXFLAGS) -O1 --param ggc-min-expand=5 --param ggc-min-heapsize=8192 -c $< -o $@

$(OBJDIR)/upstream/mm/2s2h/BenPort.cpp.o: upstream/mm/2s2h/BenPort.cpp $(PCHDIR)/mm_pch_cxx.h.gch
	@mkdir -p $(dir $@)
	$(CXX) $(MM_CXXFLAGS) -O2 --param ggc-min-expand=10 --param ggc-min-heapsize=16384 -c $< -o $@

$(OBJDIR)/upstream/mm/2s2h/%.cpp.o: upstream/mm/2s2h/%.cpp $(PCHDIR)/mm_pch_cxx.h.gch
	@mkdir -p $(dir $@)
	$(CXX) $(MM_CXXFLAGS) --param ggc-min-expand=10 --param ggc-min-heapsize=16384 -c $< -o $@

$(OBJDIR)/upstream/mm/src/%.c.o: upstream/mm/src/%.c
	@mkdir -p $(dir $@)
	$(CC) $(MM_CFLAGS) -c $< -o $@

clean:
	rm -rf build pkgbuild dist

-include $(shell find $(OBJDIR) -name '*.d' 2>/dev/null)
