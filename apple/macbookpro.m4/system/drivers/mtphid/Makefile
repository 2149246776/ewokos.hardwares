include ../../make.inc
SYS_DIR=$(ewokos)/system
include $(SYS_DIR)/platform/$(ARCH)/make.rule

BUILD_DIR = $(SYS_DIR)/build_$(ARCH)/$(HW)
TARGET_DIR = $(BUILD_DIR)/rootfs

LDFLAGS = -L $(BUILD_DIR)/lib
CFLAGS += -I $(BUILD_DIR)/include -I$(SYS_DIR)/xwin/libs/x/include -I../displayd -I../../../kernel/bsp -std=gnu11

MTP_SRCS = smc asc rtkit m4_plat m4_dart adt_stub kboot_stub sart_stub iova
TASK_OBJS = $(ARCH)/mtphid.o $(patsubst %,$(ARCH)/%.o,$(MTP_SRCS))
$(ARCH)/%.o: %.c
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -c $< -o $@
$(ARCH)/%.o: ../displayd/%.c
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -c $< -o $@
TASK = $(TARGET_DIR)/drivers/$(HW)/mtphid

$(TASK): $(TASK_OBJS) $(BUILD_DIR)/lib/libewoksys.a $(BUILD_DIR)/lib/libhid.a
	$(LD) -Ttext=100 $(TASK_OBJS) -o $(TASK) $(LDFLAGS) -lhid $(EWOK_LIBC)

clean:
	rm -f $(TASK_OBJS) $(TASK)
