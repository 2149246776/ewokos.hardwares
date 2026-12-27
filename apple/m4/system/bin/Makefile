include ../make.inc
SYS_DIR=$(ewokos)/system
include $(SYS_DIR)/platform/$(ARCH)/make.rule

BUILD_DIR = $(SYS_DIR)/build_$(ARCH)/$(HW)
TARGET_DIR = $(BUILD_DIR)/rootfs

LDFLAGS = -L $(BUILD_DIR)/lib
CFLAGS += -I $(BUILD_DIR)/include -std=gnu11

WDPING_OBJS = $(ARCH)/wdping.o
WDPING = $(TARGET_DIR)/bin/wdping
ANETEST_OBJS = $(ARCH)/m4anetest.o
ANETEST = $(TARGET_DIR)/bin/m4anetest
AVTEST_OBJS = $(ARCH)/m4avtest.o $(ARCH)/avd_h264.o $(ARCH)/hevc_h265.o $(ARCH)/hevc_h2645.o
AVTEST = $(TARGET_DIR)/bin/m4avtest
BOOTARM_OBJS = $(ARCH)/m4bootarm.o
BOOTARM = $(TARGET_DIR)/bin/m4bootarm

all: $(WDPING) $(ANETEST) $(AVTEST) $(BOOTARM)

$(WDPING): $(WDPING_OBJS) $(BUILD_DIR)/lib/libewoksys.a
	$(LD) -Ttext=100 $(WDPING_OBJS) -o $(WDPING) $(LDFLAGS) $(EWOK_LIBC)

$(ANETEST): $(ANETEST_OBJS) $(BUILD_DIR)/lib/libbsp.a
	$(LD) -Ttext=100 $(ANETEST_OBJS) -o $(ANETEST) $(LDFLAGS) $(BSP_LFLAGS) $(EWOK_LIBC)

$(AVTEST): $(AVTEST_OBJS) $(BUILD_DIR)/lib/libbsp.a
	$(LD) -Ttext=100 $(AVTEST_OBJS) -o $(AVTEST) $(LDFLAGS) $(BSP_LFLAGS) -lgraph -lg2dclient $(EWOK_LIBC)

$(BOOTARM): $(BOOTARM_OBJS) $(BUILD_DIR)/lib/libbsp.a
	$(LD) -Ttext=100 $(BOOTARM_OBJS) -o $(BOOTARM) $(LDFLAGS) -lbsp $(EWOK_LIBC)

$(ARCH)/%.o: %.c
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -c $< -o $@

$(ARCH)/hevc_h265.o: hevc/h265.c
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -I hevc -c $< -o $@

$(ARCH)/hevc_h2645.o: hevc/h2645.c
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -I hevc -c $< -o $@

clean:
	rm -f $(WDPING_OBJS) $(WDPING) $(ANETEST_OBJS) $(ANETEST) \
		$(AVTEST_OBJS) $(AVTEST) $(BOOTARM_OBJS) $(BOOTARM)

.PHONY: all clean
