# Mosaico Vibe Tools：在触屏上回复 OMP

在 ESP-Mosaico 上查看并回复多个 OMP 会话的单选问题。点选的是来源会话的表单选项，不向终端模拟键盘输入，也不批准命令。每个需要显示的 OMP 都必须加载扩展。

饭团猫界面有三种状态：**待命**时猫咪睡觉；**开工**时一只猫居中打字，右上角显示活跃会话总数，下方显示任务主题，最多两行共 24 个字符，超长以省略号收尾；多任务时每两秒轮换一次。**等你**时举爪提示回答，长题可触屏上下滑动。Mac 断开后，工作会话约 15 秒过期。

任务主题优先使用 OMP 当前进行中的待办，没有待办则用会话标题。两者都没有时显示「处理任务」，不会自动加前缀，也不显示目录名或会话编号。可通过 `MOSAICO_FLOW_NAME=排查摄像头` 指定主题。不同会话的提问按到达顺序排队，新题到前台时短震两下、亮灯，刷新不会重复震动。马达不可用时用声音提示。

OMP 正常结束一轮工作且没有剩余待办时，板子显示「完成」和任务主题，并亮灯四秒；不响铃、不震动。取消、报错和等待后台任务不算完成。待答问题优先，完成通知随后显示。

在 USB 手势版（`omp_vision`）中，手掌朝向镜头、五指张开稍停，整只手下移 / 上移，即可向下 / 向上滚动当前长题。一次动作只滚一段，移回起点才能再滚，斜移或距离过短不触发；滚动不提交答案，短题没有可滚动内容时不移动。`omp_vision` 是带私密相机管线的专用镜像，详见 `vision/CAPTURE.md`。

## 如何连接

1. 先安装本仓库的 Mosaico 应用。出厂的 Vibe Mode 负责维护，不能直接显示 OMP 提问。请保留其分区；不要整板擦除或覆盖设备身份。板端源代码见 `firmware/`。
2. **推荐 USB。** 保持数据线连接，在开发工作区运行 `python3 mosaico.py iris run --project projects/omp_reply` 并保留该进程。用 `python3 mosaico.py iris device-status --project projects/omp_reply --json` 获取本次握手确认的设备 ID。在启动 OMP 的终端导出 `MOSAICO_WORKSPACE`（工作区绝对路径）和 `MOSAICO_DEVICE_ID`（上述 ID）；如系统 Python 低于 3.10，另设 `MOSAICO_PYTHON` 为对应解释器绝对路径。USB 不要求切换 Mac 的互联网连接，不读写串口控制台。
3. 可选 Wi-Fi：不设 `MOSAICO_WORKSPACE`，加入板上 `OMP-Mosaico` 热点并运行 `python3 scripts/pair.py`，输入屏上密码。重启后重新配对。热点不提供互联网；使用云模型时需第二条上网链路。
4. 使用 OMP 的 `--extension` 参数加载本仓库 `host/extension.ts`。从待开发项目的目录运行 `omp --extension /absolute/path/to/mosaico_vibe-tools/host/extension.ts`，保留原项目上下文。已打开且没加载扩展的旧会话不会被接管。
5. 让 OMP 用 `ask` 提一个简短的单选问题，例如“下一步做界面还是测试？”。在板上选择，然后在原会话查看结果。长文本、复杂表单、命令确认仍在 Mac 上处理。也可以直接在 Mac 上回答。

USB 快捷启动：在你要开发的项目目录，用 Python 3.10+ 运行 `python3 /path/to/mosaico_vibe-tools/scripts/omp-usb.py /path/to/esp-mosaico-vibe`。启动器检查连接的板子确实运行 `omp_reply`，再载入扩展；不会刷机或修改全局 OMP 配置。

## 构建板端应用

使用 [esp-mosaico-vibe 工作区版本 1872fd8](https://github.com/esp-mosaico/esp-mosaico-vibe/tree/1872fd88c01d7807556d01fd2a19864e40a307c9) 以及其固定的 utils 和 BSP。在工作区激活其指定的 ESP-IDF `7b9cc1ac79f865983f59bb8ff3ff43eb74ff1dbe` 环境后运行：

```sh
git submodule update --init submodule/esp-mosaico-utils submodule/esp-mosaico-bsp
python3 mosaico.py project init omp_reply
python3 /path/to/mosaico_vibe-tools/scripts/install-firmware.py projects/omp_reply
runner=submodule/esp-mosaico-utils/mosaico-tools/skills/idf-low-noise-build/scripts/idf_low_noise_build.py
python3 "$runner" --project projects/omp_reply doctor
python3 "$runner" --project projects/omp_reply build
```

安装前检查 `iris status --all`、`iris list --details` 和 `iris device-status`，确认所有权、设备 ID 与维护模式，保留诊断数据。按工作区规则对已确认的板子执行 `python3 mosaico.py iris system-update --project projects/omp_reply --device-id <ID>`。这会替换应用；如果要求恢复或擦除数据，不要自动继续。真机验收：在加载扩展的 OMP 中输入 `/mosaico-test`，只点板上的选项，确认原会话显示对应答案。此命令使用一次正常模型交互。

## 连接边界

仅限自己的板上 WPA2 热点。**不要把设备 HTTP 接口映射到局域网或公网。** 配对证明防止误把问题发给普通路由器，不替代 TLS；持有热点密码的人应视作受信任。问题不应含密钥或其他不适合旁人看到的信息。题目与回复按随机 ID 匹配；离线、无效索引或旧题目不会产生默认的板端答案。

Mac 测试（Bun）：`bun test host/`。网络测试使用回环地址，不需要设备和模型额度；这不等于真机触屏验收。
