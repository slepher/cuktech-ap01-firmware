# AP01 电源表

在更新后的 0055 ABI 4 固件上，用旋钮切到这张页面。四格分别显示 C1、C2、C3、USB-A 的电压、电流、功率、协议，以及接入设备的 USB-PD `VID:PID`。页首显示总功率，页脚显示 USB-C 和底座温度。端口断开时显示 `OFF`，设备身份不可用时显示 `----:----`。

示例在页面可见时每 500 ms 通过 `AP01_SERVICE_POWER` v1 刷新一次，使用 116 字节快照。更新显示由 UI 执行器完成。包声明 core、UI 和 power 能力，无后台任务。

## 构建

在仓库根目录执行。需要项目的 RISC-V 工具链和带 `pyelftools` 的 Python 环境，输出目录须为空。

```sh
mkdir -p build/power-meter-app
python3 -B tooling/scripts/build-app.py \
  --app-config tooling/app-examples/power-meter/build.json \
  --out build/power-meter-app --app-id power_meter --version 1.0.0 \
  --capabilities 145 --heap-bytes 0 --stack-bytes 256 --tool-prefix riscv-none-elf-
```

输出为 `build/power-meter-app/app.apx`。在 App 集合清单里为它分配 `pages=1`、`tasks=0`、`tcp=0`、`udp=0`。如果和 `codex_status` 共存，把电源表排在其后。清单是完整集合，更新时应包含要保留的 App，并使用设备接受的新序号。

## 宿主烟测

在项目测试服务器上运行。测试用模拟电源服务和 UI 检查文本输出、断开端口、刷新限速、隐藏页面以及窗口重建。

```sh
clang++ -std=c++17 -Wall -Wextra -Werror -fsanitize=address,undefined \
  -Itooling/firmware-modules \
  tooling/app-examples/power-meter/{power_meter,test_power_meter}.cpp \
  -o "$TMPDIR/test-power-meter"
"$TMPDIR/test-power-meter"
```
