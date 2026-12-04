TARGET = CW32L010_Proj12

CC      = arm-none-eabi-gcc
OBJCOPY = arm-none-eabi-objcopy
SIZE    = arm-none-eabi-size

BUILD_DIR = output/gcc
LDSCRIPT  = ../../../common/gcc/cw32l010.ld
STARTUP   = ../../../common/gcc/startup_cw32l010_gcc.s

C_INCLUDES = \
  -ILibraries/inc \
  -I../../../common/CMSIS/Include \
  -I../firmware/inc \
  -I../firmware/bsp

C_SOURCES = \
  Libraries/src/system_cw32l010.c \
  Libraries/src/cw32l010_gpio.c \
  Libraries/src/cw32l010_spi.c \
  Libraries/src/cw32l010_sysctrl.c \
  Libraries/src/cw32l010_systick.c \
  ../firmware/src/main.c \
  ../firmware/bsp/lcd_panel.c \
  ../firmware/bsp/lcd_font.c \
  ../firmware/bsp/letter_path.c

CFLAGS = -mcpu=cortex-m0plus -mthumb -Os -ffunction-sections -fdata-sections \
         -Wall -Wno-unused-function -std=c11 $(C_INCLUDES)

ASFLAGS = -mcpu=cortex-m0plus -mthumb -x assembler-with-cpp

LDFLAGS = -mcpu=cortex-m0plus -mthumb -T$(LDSCRIPT) \
          -specs=nano.specs -specs=nosys.specs \
          -Wl,--gc-sections -Wl,-Map=$(BUILD_DIR)/$(TARGET).map

OBJECTS  = $(addprefix $(BUILD_DIR)/,$(notdir $(C_SOURCES:.c=.o)))
OBJECTS += $(BUILD_DIR)/startup_cw32l010_gcc.o

vpath %.c $(sort $(dir $(C_SOURCES)))
vpath %.s $(dir $(STARTUP))

all: $(BUILD_DIR)/$(TARGET).elf $(BUILD_DIR)/$(TARGET).hex $(BUILD_DIR)/$(TARGET).bin

$(BUILD_DIR)/%.o: %.c | $(BUILD_DIR)
	$(CC) -c $(CFLAGS) $< -o $@

$(BUILD_DIR)/%.o: %.s | $(BUILD_DIR)
	$(CC) -c $(ASFLAGS) $< -o $@

$(BUILD_DIR)/$(TARGET).elf: $(OBJECTS)
	$(CC) $(OBJECTS) $(LDFLAGS) -o $@
	$(SIZE) $@

$(BUILD_DIR)/$(TARGET).hex: $(BUILD_DIR)/$(TARGET).elf
	$(OBJCOPY) -O ihex $< $@

$(BUILD_DIR)/$(TARGET).bin: $(BUILD_DIR)/$(TARGET).elf
	$(OBJCOPY) -O binary -S $< $@

$(BUILD_DIR):
	mkdir -p $(BUILD_DIR)

clean:
	rm -rf $(BUILD_DIR)

.PHONY: all clean
