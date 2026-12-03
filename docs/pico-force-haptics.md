# Pico 原生遥操与随力震动

Pico 原生应用在同一个 OpenXR 会话内采集头显和双手柄位姿、Grip、Trigger 和摇杆，并给左右手柄独立输出震动。电脑端经 Wi-Fi ADB 将位姿送入现有遥操程序，并把震动强度回传。Pico 浏览器在本次实测中拒绝了震动请求，因此实机振感使用原生应用。

## 参数与退出行为

- 单臂笛卡尔阻抗采用历史 B3 的 SpaceMouse 配置，平移刚度/阻尼为 400/30，旋转为 30/2。直发模式在校验通过后更新平衡点，首帧从实测末端位姿开始。
- 震动输入为估算平移外力的模长，包含模型和摩擦残差。5 N 及以下幅值为零，5～20 N 线性增加，20 N 达到最大幅值 0.7。沿用 100 ms 滤波和幅值变化限制。
- 松开 Grip、丢失跟踪或反馈过期会停止震动。原生脉冲最长 85 ms。松手后机械臂停止接收平衡点，柜端返回 4311 时沿用双臂的最多三轮停稳检查。
- 本次 i3 读回的六轴驱动器摩擦补偿是 90，即 0.9。这个值属于柜端配置，由现场按需确认。

## 构建与安装

在 `app/pico_native` 下运行 `./build.sh`。依赖 Android NDK r27d、build-tools 34、Android 34 的 android.jar 及 Khronos Android OpenXR loader 1.1.53。分别设置 `ANDROID_NDK`、`BUILD_TOOLS`、`ANDROID_JAR`、`XR_MODULE`。最后一个变量指向解包后的 AAR 中 `prefab/modules/openxr_loader`。输出 APK 位于 `app/pico_native/build/pico-native-teleop.apk`。升级已安装的调试版本时，用 `PICO_NATIVE_SIGNING_KEY` 指向原来的本地调试签名文件。

在仓库根目录执行以下命令，先把 `PICO_ADB` 设为实际头显的 Wi-Fi ADB 地址：

```bash
adb connect "${PICO_ADB:?请先设置 Wi-Fi ADB 地址}"
adb -s "$PICO_ADB" install -r app/pico_native/build/pico-native-teleop.apk
adb -s "$PICO_ADB" shell am start -n local.demo.picoteleop/android.app.NativeActivity
```

## 只读与震动测试

电脑的 Python 环境需要 `websocket-client`。佩戴头显并进入原生应用的青色画面。只读探针查看右手柄追踪和 Grip 值。模拟震动时持续握住右 Grip，默认弱、中、强各 5 秒，用 `--hand left` 时改握左 Grip。两种模式都不会连接机器人。

```bash
python3 app/pico_native/bridge.py --device "$PICO_ADB" --probe
python3 app/pico_native/bridge.py --device "$PICO_ADB" --simulate
```

## 启动单臂遥操

在电脑上分别启动遥操主程序和原生中继。退出旧浏览器遥操页面，防止它占用本机 WebSocket。启动后先松开右 Grip，等程序报告右手柄就绪，再握住右 Grip 跟随。

```bash
./build_Release/bin/app_peripherals_pico_bridge \
  --single-arm --robot-ip "${ROBOT_IP:?请先设置待测机器人地址}" \
  --control-mode impedance --impedance-profile spacemouse \
  --impedance-direct-target --operator-frame face-to-face \
  --no-gripper --force-haptics --enable-motion
```

```bash
python3 app/pico_native/bridge.py --device "$PICO_ADB"
```


## 双臂模式

Pico 应用 1.1 支持左右手柄完整输入。双臂运行时，主程序去掉 `--single-arm`，原生中继增加 `--dual`：

```bash
python3 app/pico_native/bridge.py --device "$PICO_ADB" --dual
```

| 模式 | 原生输入 | 随力震动 |
| --- | --- | --- |
| `servop` | 两侧位姿、Grip、Trigger 和摇杆，沿用现有 ServoP / 夹爪 / J6 行为 | 关闭 |
| `fdcc` | 两侧位姿、Grip 和 Trigger，沿用现有 FDCC / 夹爪行为 | 关闭 |
| `impedance` | 两侧位姿、Grip 和 Trigger，沿用现有阻抗 / 夹爪行为 | 加 `--force-haptics`，每臂独立 |

`face-to-face` 模式下右手控制左臂，左手控制右臂。震动反馈使用同一映射，左臂的估算外力由右手柄提示，反之亦然。松开一侧 Grip 或该侧追踪丢失后，该手柄停止震动；阻抗退出仍按各臂独立处理。


## 兼容旧控制参数

WebXR 和 OpenXR 使用同一个 C++ 遥操入口和控制参数。旧命令里的模式、单/双臂、坐标映射、平移和旋转倍率、夹爪、J6、FDCC 和阻抗参数，都继续传给主程序。原生中继只需要 ADB 设备、端口和是否双臂；若改变主程序的 `--port`，中继同步设置 `--host-port`。完整参数见主程序的 `--help-advanced`。

历史参数 `--impedance-joint-max-speed DEG_S` 可选用于单臂和双臂阻抗，取值大于 0 且不超过 180 度/秒。它限制通过 IK 校验后的关节参考变化，再经 FK 更新平衡点。该模式与 `--impedance-direct-target` 互斥。省略参数时保持原默认整形。ServoP 的摇杆 J6、Grip 离合和夹爪 Trigger 仍遵循各模式原有规则。
