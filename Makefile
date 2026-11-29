#---------------------------------------------------------------------------------
# Modern Combat: Sandstorm -- Nintendo Switch wrapper (32-bit / AArch32,
# android32 / dcr32).
#
# Ships NO game code and NO game assets: the player's own APK supplies
# libsandstorm.so and their own extracted data supplies the paks; both are
# read at run time. Build with ./build.sh (MSYS2 + devkitARM; see build.sh).
#---------------------------------------------------------------------------------
TARGET               := mc1_nx
PORT_NPDM_PROGRAM_ID := 0x01000000000010D3
PORT_NPDM_VERSION    := 1.0.0
# The engine's stack use: Irrlicht + gameswf + the game's own recursive
# loaders; the main thread gets 12 MB (the NPDM's main-stack field).
PORT_NPDM_MAIN_STACK := 0xC00000

# The engine loads its paks with many small reads.
PORT_CFLAGS += -DRT_STDIO_READ_BUF=65536
# During bring-up: log the first GL errors of texture/framebuffer calls (the
# texture format a TGA is uploaded with is the first thing a white model asks).
PORT_CFLAGS += -DRT_GL_CHECK=1

include runtime/runtime.mk

# The ExeFS `main` is a 32-bit NSO. devkitPro's elf2nso takes AArch64 only
# (the upstream ports run a container build that carries a 32-bit one), so the
# port converts its own ELF32: three LZ4 segments, the format elf2nso.c writes.
$(BUILD)/$(TARGET).nso: $(TARGET).elf | $(BUILD)
	@echo $(TARGET).nso
	@python3 tools/elf2nso32.py $< $@
