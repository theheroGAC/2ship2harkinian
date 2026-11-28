#!/usr/bin/env bash
set -euo pipefail

ROOT="$(cd "$(dirname "$0")" && pwd)"
PS3DEV_SRC="/mnt/d/ps3dev-sdk"

if [ -x "$PS3DEV_SRC/ppu/bin/powerpc64-ps3-elf-gcc" ]; then
	if [ ! -f "$ROOT/assets/2ship.o2r" ]; then
		python3 "$ROOT/tools/make_2ship_o2r.py"
	fi
	if [ ! -f "$ROOT/assets/ICON0.PNG" ] || [ ! -f "$ROOT/assets/PIC1.PNG" ]; then
		python3 "$ROOT/assets/make_assets.py"
	fi

	if [ -n "${PS3_JOBS:-}" ]; then
		JOBS="$PS3_JOBS"
	else
		MEM_KB="$(awk '/MemTotal:/ {print $2}' /proc/meminfo 2>/dev/null || echo 0)"
		if [ "$MEM_KB" -lt 1500000 ]; then
			JOBS=1
		else
			JOBS="$(nproc)"
		fi
	fi

	case "$ROOT" in
		/mnt/*)
			FAST_BASE="$HOME/.cache/2s2h-ps3"
			FAST_SDK="$FAST_BASE/sdk"
			FAST_WORK="$FAST_BASE/work"
			if [ ! -d "$FAST_SDK/bin" ] || [ ! -d "$FAST_SDK/ppu" ] || [ ! -d "$FAST_SDK/portlibs/ppu" ]; then
				mkdir -p "$FAST_SDK/portlibs"
				cp -au "$PS3DEV_SRC/bin" "$FAST_SDK/"
				cp -au "$PS3DEV_SRC/ppu" "$FAST_SDK/"
				cp -au "$PS3DEV_SRC/portlibs/ppu" "$FAST_SDK/portlibs/"
			fi
			if [ ! -x "$FAST_SDK/bin/cgcomp" ] || [ ! -x "$FAST_SDK/bin/bin2s" ] || [ ! -x "$FAST_SDK/ppu/bin/ppu-g++" ] || [ ! -x "$FAST_SDK/ppu/libexec/gcc/powerpc64-ps3-elf/13.2.0/cc1plus" ]; then
				chmod -R 755 "$FAST_SDK/bin" "$FAST_SDK/ppu/bin" "$FAST_SDK/ppu/libexec" "$FAST_SDK/ppu/powerpc64-ps3-elf/bin"
			fi
			if [ ! -L "$FAST_SDK/ppu/ppu" ] || [ ! -e "$FAST_SDK/ppu/bin/ppu-g++" ] || [ ! -e "$FAST_SDK/portlibs/ppu/include/png.h" ]; then
				rm -rf "$FAST_SDK/ppu/ppu"
				ln -sfn powerpc64-ps3-elf "$FAST_SDK/ppu/ppu"
				(
					cd "$FAST_SDK/ppu/bin"
					for f in powerpc64-ps3-elf-*; do
						sfx="${f#powerpc64-ps3-elf-}"
						rm -f "ppu-$sfx"
						ln -s "$f" "ppu-$sfx"
					done
				)
				(
					cd "$FAST_SDK/portlibs/ppu"
					rm -f include/png.h include/pngconf.h lib/libpng.a lib/libpng.la lib/pkgconfig/libpng.pc bin/libpng-config
					ln -s libpng14/png.h include/png.h
					ln -s libpng14/pngconf.h include/pngconf.h
					ln -s libpng14.a lib/libpng.a
					ln -s libpng14.la lib/libpng.la
					ln -s libpng14.pc lib/pkgconfig/libpng.pc
					ln -s libpng14-config bin/libpng-config
				)
			fi
			touch "$FAST_SDK/.sdk_ready"

			mkdir -p "$FAST_WORK"
			cp -af "$ROOT/Makefile" "$FAST_WORK/Makefile"
			cp -af "$ROOT/ps3" "$FAST_WORK/"
			if [ ! -f "$FAST_WORK/.src_ready" ] || [ ! -d "$FAST_WORK/upstream/mm/2s2h/Rando/ActorBehavior" ]; then
				cp -au "$ROOT/deps" "$FAST_WORK/"
				cp -au "$ROOT/upstream" "$FAST_WORK/"
				touch "$FAST_WORK/.src_ready"
			else
				for rel in \
					upstream/libultraship/src/fast/Fast3dGui.cpp \
					upstream/libultraship/src/fast/Fast3dWindow.cpp \
					upstream/libultraship/src/fast/interpreter.cpp \
					upstream/libultraship/src/libultraship/controller/controldeck/ControlDeck.cpp \
					upstream/libultraship/src/ship/controller/controldeck/ControlDeck.cpp \
					upstream/libultraship/src/ship/controller/controldevice/controller/mapping/factories/GyroMappingFactory.cpp \
					upstream/libultraship/src/ship/controller/controldevice/controller/mapping/factories/LEDMappingFactory.cpp \
					upstream/libultraship/src/ship/controller/controldevice/controller/mapping/factories/RumbleMappingFactory.cpp \
					upstream/libultraship/src/ship/controller/controldevice/controller/mapping/sdl/SDLButtonToAnyMapping.cpp \
					upstream/libultraship/src/ship/controller/controldevice/controller/mapping/sdl/SDLGyroMapping.cpp \
					upstream/libultraship/src/ship/controller/controldevice/controller/mapping/sdl/SDLLEDMapping.cpp \
					upstream/libultraship/src/ship/controller/physicaldevice/ConnectedPhysicalDeviceManager.cpp \
					upstream/libultraship/src/libultraship/libultra/os.cpp \
					upstream/libultraship/src/ship/Context.cpp \
					upstream/libultraship/src/ship/audio/SDLAudioPlayer.cpp \
					upstream/libultraship/src/ship/resource/ResourceManager.cpp \
					upstream/mm/2s2h/BenPort.cpp \
					upstream/mm/2s2h/z_play_2SH.cpp \
					upstream/mm/2s2h/resource/importer/AudioSampleFactory.cpp \
					upstream/mm/2s2h/SaveManager/SaveManager.cpp \
					upstream/mm/2s2h/ShipUtils.cpp \
					upstream/mm/2s2h/PresetManager/PresetManager.cpp \
					upstream/mm/2s2h/BenGui/UIWidgets.cpp \
					upstream/mm/2s2h/Enhancements/Audio/AudioEditor.cpp \
					upstream/mm/2s2h/BenGui/BenMenu.cpp \
					upstream/mm/2s2h/BenGui/BenMenuBar.cpp \
					deps/imgui/imgui.cpp \
					deps/spdlog/include/spdlog/details/thread_pool-inl.h \
					deps/spdlog/include/spdlog/details/periodic_worker-inl.h \
					upstream/mm/src/audio/lib/playback.c \
					upstream/mm/src/code/graph.c \
					upstream/mm/src/code/main.c \
					upstream/mm/src/code/stubs.c \
					upstream/mm/src/overlays/actors/ovl_En_Knight/z_en_knight.h; do
					if [ -f "$ROOT/$rel" ]; then
						cp -af "$ROOT/$rel" "$FAST_WORK/$rel"
					fi
				done
			fi
			export PS3DEV="$FAST_SDK"
			export PSL1GHT="$FAST_SDK"
			cd "$FAST_WORK"
			make -f "$FAST_WORK/Makefile" -j"$JOBS" "$@"
			if [ -f "$FAST_WORK/build/2ship.elf" ]; then
				mkdir -p "$ROOT/build"
				cp -f "$FAST_WORK/build/2ship.elf" "$ROOT/build/2ship.elf"
			fi
			exit 0
			;;
		*)
			export PS3DEV="${PS3DEV:-$PS3DEV_SRC}"
			export PSL1GHT="${PSL1GHT:-$PS3DEV}"
			cd "$ROOT"
			exec make -f "$ROOT/Makefile" -j"$JOBS" "$@"
			;;
	esac
fi

if ! command -v wsl.exe >/dev/null 2>&1; then
	echo "PS3 toolchain not executable and WSL unavailable." >&2
	exit 1
fi

WROOT="$(wsl.exe -e wslpath -a "$ROOT" | tr -d '\r')"
exec wsl.exe -e bash -lc "cd '$WROOT' && bash ./build.sh $*"
