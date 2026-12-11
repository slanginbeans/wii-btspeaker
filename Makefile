ifeq ($(strip $(DEVKITPPC)),)
$(error DEVKITPPC is not set. On Windows run build.bat instead)
endif
include $(DEVKITPPC)/wii_rules

TARGET  := boot
BUILD   := build
SOURCES := source source/bt

CFLAGS  = -O2 -Wall -Wno-unused-parameter $(MACHDEP) $(INCLUDE)
LDFLAGS = $(MACHDEP) -Wl,-Map,$(notdir $@).map
LIBS    := -lfat -ljpeg -logc -lm

ifneq ($(BUILD),$(notdir $(CURDIR)))

export OUTPUT  := $(CURDIR)/$(TARGET)
export VPATH   := $(foreach dir,$(SOURCES),$(CURDIR)/$(dir))
export DEPSDIR := $(CURDIR)/$(BUILD)
export OFILES  := $(foreach dir,$(SOURCES),$(patsubst %.c,%.o,$(notdir $(wildcard $(dir)/*.c))))
export INCLUDE := $(foreach dir,$(SOURCES),-I$(CURDIR)/$(dir)) -I$(CURDIR)/$(BUILD) -I$(LIBOGC_INC) -I$(DEVKITPRO)/portlibs/ppc/include
export LIBPATHS := -L$(LIBOGC_LIB) -L$(DEVKITPRO)/portlibs/ppc/lib
export LD      := $(CC)

.PHONY: $(BUILD) clean

$(BUILD):
	@[ -d $@ ] || mkdir -p $@
	@$(MAKE) --no-print-directory -C $(BUILD) -f $(CURDIR)/Makefile

clean:
	@rm -rf $(BUILD) dist $(TARGET).elf $(TARGET).dol

else

$(OUTPUT).dol: $(OUTPUT).elf
$(OUTPUT).elf: $(OFILES)

-include $(OFILES:.o=.d)

endif
