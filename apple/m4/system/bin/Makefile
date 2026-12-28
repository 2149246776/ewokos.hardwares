include ../make.inc
SYS_DIR=$(ewokos)/system
include $(SYS_DIR)/platform/$(ARCH)/make.rule

BUILD_DIR = $(SYS_DIR)/build_$(ARCH)/$(HW)
TARGET_DIR = $(BUILD_DIR)/rootfs

LDFLAGS = -L $(BUILD_DIR)/lib
CFLAGS += -I $(BUILD_DIR)/include -std=gnu11

BOOTARM_OBJS = $(ARCH)/m4bootarm.o
BOOTARM = $(TARGET_DIR)/bin/m4bootarm

all: $(BOOTARM)

$(BOOTARM): $(BOOTARM_OBJS) $(BUILD_DIR)/lib/libbsp.a
	@mkdir -p $(TARGET_DIR)/bin
	$(LD) -Ttext=100 $(BOOTARM_OBJS) -o $(BOOTARM) $(LDFLAGS) -lbsp $(EWOK_LIBC)

$(ARCH)/%.o: %.c
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -c $< -o $@

clean:
	rm -f $(BOOTARM_OBJS) $(BOOTARM)

.PHONY: all clean
