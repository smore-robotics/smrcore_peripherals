<!-- release-category: sdk -->

## 中文

- 固定使用官方 SDK 0.3.0。Pico 适配正式版 DH 夹爪接口，保留既有从站地址 1。CI 编译 Pico 遥操验证接口兼容性。

补齐单臂和双臂 `--impedance-direct-target`：首帧锚定实测 TCP，随后直发校验通过的平衡点，跳过主机目标整形。默认仍启用整形，输入超时、目标检查和松手退出保护保留。

## English

- Pin the official SDK 0.3.0 release. Adapt Pico DH gripper calls to the stable SDK while preserving the existing slave address 1. CI compiles Pico teleoperation to verify SDK compatibility.

Restore opt-in `--impedance-direct-target` for single and dual arms: seed from measured TCP, then write approved equilibria without host shaping. Shaping remains the default; input deadlines, target checks and release cleanup are retained.
