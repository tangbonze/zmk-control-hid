/*
 * Copyright (c) 2026 KeebNERD Hub Contributors
 * SPDX-License-Identifier: MIT
 *
 * Unified USB Raw HID identity + software DFU control module for ZMK.
 * Compatible with Zephyr 3.5 (ZMK v0.3.0) and Zephyr 4.1 (ZMK main / DYA).
 */

#include <string.h>

#include <zephyr/device.h>
#include <zephyr/init.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zephyr/sys/reboot.h>
#include <zephyr/usb/usb_device.h>
#include <zephyr/usb/class/usb_hid.h>

#if IS_ENABLED(CONFIG_RETENTION_BOOT_MODE)
#include <zephyr/retention/bootmode.h>
#endif

#include <zmk/usb.h>

LOG_MODULE_DECLARE(zmk, CONFIG_ZMK_LOG_LEVEL);

BUILD_ASSERT(CONFIG_ZMK_CONTROL_HID_REPORT_SIZE <= CONFIG_HID_INTERRUPT_EP_MPS,
             "CONFIG_ZMK_CONTROL_HID_REPORT_SIZE must be <= CONFIG_HID_INTERRUPT_EP_MPS");

#define REPORT_SIZE CONFIG_ZMK_CONTROL_HID_REPORT_SIZE
#define USAGE_PAGE CONFIG_ZMK_CONTROL_HID_USAGE_PAGE
#define USAGE_ID CONFIG_ZMK_CONTROL_HID_USAGE

#define HID_REPORT_TYPE_MASK 0xff00
#define HID_REPORT_TYPE_OUTPUT 0x0200

#define CONTROL_PROTO_VERSION 0x01
#define DFU_MAGIC_UF2_RESET 0x57

enum control_cmd {
    CMD_GET_INFO = 0x01,
    CMD_ENTER_DFU = 0x02,
    CMD_PING = 0x03,
};

enum control_rsp {
    RSP_INFO = 0x81,
    RSP_DFU_ACK = 0x82,
    RSP_PONG = 0x83,
};

enum dfu_mode_arg {
    DFU_MODE_AUTO = 0x00,
    DFU_MODE_UF2 = 0x01,
    DFU_MODE_SERIAL_ONLY = 0x02,
};

static const uint8_t control_hid_report_desc[] = {
    HID_ITEM(HID_ITEM_TAG_USAGE_PAGE, HID_ITEM_TYPE_GLOBAL, 2),
    (uint8_t)(USAGE_PAGE & 0xFF),
    (uint8_t)((USAGE_PAGE >> 8) & 0xFF),
    HID_USAGE((uint8_t)(USAGE_ID & 0xFF)),
    HID_COLLECTION(HID_COLLECTION_APPLICATION),

    /* Input Report (Device -> Host) */
    HID_USAGE(0x02),
    HID_LOGICAL_MIN8(0x00),
    HID_LOGICAL_MAX16(0xFF, 0x00),
    HID_REPORT_SIZE(0x08),
    HID_REPORT_COUNT(REPORT_SIZE),
    HID_INPUT(0x02), /* Data, Var, Abs */

    /* Output Report (Host -> Device) */
    HID_USAGE(0x03),
    HID_LOGICAL_MIN8(0x00),
    HID_LOGICAL_MAX16(0xFF, 0x00),
    HID_REPORT_SIZE(0x08),
    HID_REPORT_COUNT(REPORT_SIZE),
    HID_OUTPUT(0x02), /* Data, Var, Abs */

    HID_END_COLLECTION,
};

static const struct device *control_hid_dev;
static K_SEM_DEFINE(control_tx_sem, 1, 1);

static uint8_t pending_tx_buf[REPORT_SIZE];
static uint8_t pending_dfu_mode = DFU_MODE_AUTO;

static void tx_work_handler(struct k_work *work) {
    ARG_UNUSED(work);

    if (!control_hid_dev || !zmk_usb_is_hid_ready()) {
        return;
    }

    if (k_sem_take(&control_tx_sem, K_MSEC(50)) != 0) {
        return;
    }

    int err = hid_int_ep_write(control_hid_dev, pending_tx_buf, REPORT_SIZE, NULL);
    if (err) {
        k_sem_give(&control_tx_sem);
        LOG_WRN("Control HID write failed: %d", err);
    }
}

static K_WORK_DEFINE(tx_work, tx_work_handler);

static void dfu_reboot_handler(struct k_work *work) {
    ARG_UNUSED(work);
    ARG_UNUSED(pending_dfu_mode);

#if IS_ENABLED(CONFIG_RETENTION_BOOT_MODE)
    bootmode_set(BOOT_MODE_TYPE_BOOTLOADER);
    sys_reboot(SYS_REBOOT_WARM);
#else
    /* DFU_MAGIC_UF2_RESET (0x57) enables both UF2 MSC and CDC Serial DFU on Adafruit nRF52 Bootloader */
    sys_reboot(DFU_MAGIC_UF2_RESET);
#endif
}

static K_WORK_DELAYABLE_DEFINE(dfu_reboot_work, dfu_reboot_handler);

static void copy_padded(uint8_t *dst, size_t dst_len, const char *src) {
    memset(dst, 0, dst_len);
    if (!src) {
        return;
    }
    size_t n = strlen(src);
    if (n > dst_len) {
        n = dst_len;
    }
    memcpy(dst, src, n);
}

static uint8_t detect_bootloader_caps(void) {
#if IS_ENABLED(CONFIG_SOC_SERIES_NRF52X) || IS_ENABLED(CONFIG_SOC_NRF52840)
    /* Bit 0: nRF52 Serial DFU, Bit 1: UF2 MSC */
    return 0x03;
#else
    /* Bit 1: UF2 MSC */
    return 0x02;
#endif
}

static void handle_command(const uint8_t *buf, size_t len) {
    if (len < 1) {
        return;
    }

    uint8_t cmd = buf[0];
    memset(pending_tx_buf, 0, sizeof(pending_tx_buf));

    switch (cmd) {
    case CMD_GET_INFO:
        pending_tx_buf[0] = RSP_INFO;
        pending_tx_buf[1] = CONTROL_PROTO_VERSION;
        pending_tx_buf[2] = (uint8_t)CONFIG_ZMK_CONTROL_HID_BRANCH_ID;
        pending_tx_buf[3] = (uint8_t)CONFIG_ZMK_CONTROL_HID_SPLIT_ROLE;
        pending_tx_buf[4] = detect_bootloader_caps();
        pending_tx_buf[5] = (uint8_t)CONFIG_ZMK_CONTROL_HID_VER_MAJOR;
        pending_tx_buf[6] = (uint8_t)CONFIG_ZMK_CONTROL_HID_VER_MINOR;
        pending_tx_buf[7] = (uint8_t)CONFIG_ZMK_CONTROL_HID_VER_PATCH;
        copy_padded(&pending_tx_buf[8], 12, CONFIG_ZMK_CONTROL_HID_MODEL);
        copy_padded(&pending_tx_buf[20], 8, CONFIG_ZMK_CONTROL_HID_VARIANT);
        k_work_submit(&tx_work);
        break;

    case CMD_ENTER_DFU:
        pending_dfu_mode = (len >= 2) ? buf[1] : DFU_MODE_AUTO;
        pending_tx_buf[0] = RSP_DFU_ACK;
        pending_tx_buf[1] = 0x00; /* OK */
        pending_tx_buf[2] = pending_dfu_mode;
        k_work_submit(&tx_work);
        /* Delay 150ms so WebHID receives ACK before USB disconnects */
        k_work_reschedule(&dfu_reboot_work, K_MSEC(150));
        break;

    case CMD_PING:
        pending_tx_buf[0] = RSP_PONG;
        if (len >= 5) {
            memcpy(&pending_tx_buf[1], &buf[1], 4);
        }
        k_work_submit(&tx_work);
        break;

    default:
        LOG_DBG("Unknown control HID command: 0x%02x", cmd);
        break;
    }
}

static void in_ready_cb(const struct device *dev) {
    ARG_UNUSED(dev);
    k_sem_give(&control_tx_sem);
}

#if IS_ENABLED(CONFIG_ENABLE_HID_INT_OUT_EP)
static void out_ready_cb(const struct device *dev) {
    uint8_t rx_buf[REPORT_SIZE];
    size_t read_bytes = 0;

    if (hid_int_ep_read(dev, rx_buf, sizeof(rx_buf), &read_bytes) == 0 && read_bytes > 0) {
        handle_command(rx_buf, read_bytes);
    }
}
#endif

static int set_report_cb(const struct device *dev, struct usb_setup_packet *setup, int32_t *len,
                         uint8_t **data) {
    ARG_UNUSED(dev);

    if ((setup->wValue & HID_REPORT_TYPE_MASK) != HID_REPORT_TYPE_OUTPUT) {
        return -ENOTSUP;
    }

    if (*len < 1 || !data || !(*data)) {
        return -EINVAL;
    }

    handle_command(*data, (size_t)*len);
    return 0;
}

static const struct hid_ops control_hid_ops = {
    .int_in_ready = in_ready_cb,
#if IS_ENABLED(CONFIG_ENABLE_HID_INT_OUT_EP)
    .int_out_ready = out_ready_cb,
#endif
    .set_report = set_report_cb,
};

static int control_hid_init(void) {
    control_hid_dev = device_get_binding(CONFIG_ZMK_CONTROL_HID_DEVICE);
    if (!control_hid_dev) {
        LOG_ERR("Unable to locate %s device", CONFIG_ZMK_CONTROL_HID_DEVICE);
        return -EINVAL;
    }

    usb_hid_register_device(control_hid_dev, control_hid_report_desc,
                            sizeof(control_hid_report_desc), &control_hid_ops);
    usb_hid_init(control_hid_dev);

    return 0;
}

SYS_INIT(control_hid_init, APPLICATION, CONFIG_ZMK_CONTROL_HID_INIT_PRIORITY);
