#---------------------------------------------------------------------------------
# Argand add-in for the fx-CG50, adapted from the PrizmSDK 0.6 example Makefile.
# Run it through build.ps1 or build.bat: make cannot handle the spaces in this
# project's path, so those scripts build from a temporary subst drive.
#---------------------------------------------------------------------------------
.SUFFIXES:

ifeq ($(strip $(FXCGSDK)),)
export FXCGSDK := $(abspath sdk/PrizmSDK-win-0.6)
endif

include $(FXCGSDK)/toolchain/prizm_rules

TARGET		:=	Argand
BUILD		:=	build
SOURCES		:=	src
DATA		:=
INCLUDES	:=

# mkg3a runs inside $(BUILD), so the icon paths are relative to that directory.
MKG3AFLAGS := -n basic:Argand -n internal:ARGAND -V 01.00.0000 -i uns:../assets/unselected.bmp -i sel:../assets/selected.bmp

# -mnomacsave is needed: -mhitachi in MACHDEP makes GCC treat MACH and MACL as kept across
# every call, but the SDK's libgcc changes them in __muldf3. Without it, plot_draw reused an
# old product as an array offset and wrote wild. tests/run_device_tests.ps1 checks this.
CFLAGS	= -Os -Wall -Wextra $(MACHDEP) -mnomacsave $(INCLUDE) -ffunction-sections -fdata-sections
CXXFLAGS	=	$(CFLAGS) -fno-exceptions

LDFLAGS	= $(MACHDEP) -T$(FXCGSDK)/toolchain/prizm.x -Wl,-static -Wl,-gc-sections -Wl,-Map=$(TARGET).map

LIBS	:=	 -lc -lfxcg -lgcc
LIBDIRS	:=

ifneq ($(BUILD),$(notdir $(CURDIR)))
#---------------------------------------------------------------------------------

export OUTPUT	:=	$(CURDIR)/$(BUILD)/$(TARGET)

export VPATH	:=	$(foreach dir,$(SOURCES),$(CURDIR)/$(dir))

export DEPSDIR	:=	$(CURDIR)/$(BUILD)

CFILES		:=	$(foreach dir,$(SOURCES),$(notdir $(wildcard $(dir)/*.c)))

export LD	:=	$(CC)

export OFILES	:=	$(CFILES:.c=.o)

export INCLUDE	:=	$(foreach dir,$(INCLUDES), -iquote $(CURDIR)/$(dir)) \
					$(foreach dir,$(LIBDIRS),-I$(dir)/include) \
					-I$(CURDIR)/$(BUILD) -I$(LIBFXCG_INC)

export LIBPATHS	:=	$(foreach dir,$(LIBDIRS),-L$(dir)/lib) \
					-L$(LIBFXCG_LIB)

.PHONY: all clean

all: $(BUILD)
	@make --no-print-directory -C $(BUILD) -f $(CURDIR)/Makefile

$(BUILD):
	@mkdir $@

export CYGWIN := nodosfilewarning
clean:
	$(call rmdir,$(BUILD))

#---------------------------------------------------------------------------------
else

DEPENDS	:=	$(OFILES:.o=.d)

$(OUTPUT).g3a: $(OUTPUT).bin
$(OUTPUT).bin: $(OFILES)

-include $(DEPENDS)

#---------------------------------------------------------------------------------
endif
