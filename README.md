# zmk-control-hid

为 `tangbonze` 旗下 ZMK 多分支仓库提供统一的 USB Raw HID 识别与软件进 DFU 控制接口（Usage Page `0xFF69`, Usage `0x01`），与 `zmk-vial` / `zmk-matrix-tester`（`0xFF60/0x61`）、`ZMK Studio` 与 `DYA Studio` 完全兼容，拔掉 USB 后零额外功耗。

## 在 `tangbonze/zmk-config-sofle` 三个分支中的接入方法

### 1. `config/west.yml`（或 `DYA` 的 `config/west-dependency.yml`）新增项目

```yaml
- name: zmk-control-hid
  remote: tangbonze
  revision: main
```

### 2. 分支与 HID 实例分配

| 分支 | 现有 HID 设备 | `CONFIG_USB_HID_DEVICE_COUNT` | `CONFIG_ZMK_CONTROL_HID_DEVICE` | `CONFIG_ZMK_CONTROL_HID_BRANCH_ID` |
| :--- | :--- | :--- | :--- | :--- |
| `zmk-vial` | `HID_0`(键鼠), `HID_1`(Vial) | `3` | `"HID_2"` | `1` |
| `zmk-studio` | `HID_0`(键鼠) | `2` | `"HID_1"` | `2` |
| `DYA` | `HID_0`(键鼠), `HID_1`(matrix-tester) | `3` | `"HID_2"` | `3` |

> 若当前分支未启用 `zmk-matrix-tester`，`DYA` 可设为 `COUNT=2`、`DEVICE="HID_1"`。

### 3. 左手主机 Kconfig（按变体写入 `sofle_left.conf` 或 `cmake-args`）

```ini
CONFIG_ZMK_CONTROL_HID=y
CONFIG_USB_HID_DEVICE_COUNT=2
CONFIG_ZMK_CONTROL_HID_DEVICE="HID_1"
CONFIG_ZMK_CONTROL_HID_MODEL="sofle"
CONFIG_ZMK_CONTROL_HID_VARIANT="oled" # nice!view 变体在 build.yaml 里覆写为 niceview
CONFIG_ZMK_CONTROL_HID_BRANCH_ID=2    # 1=zmk-vial, 2=zmk-studio, 3=dya
CONFIG_ZMK_CONTROL_HID_SPLIT_ROLE=1   # 1=left_central
CONFIG_ZMK_CONTROL_HID_VER_MAJOR=1
CONFIG_ZMK_CONTROL_HID_VER_MINOR=0
CONFIG_ZMK_CONTROL_HID_VER_PATCH=0
```
