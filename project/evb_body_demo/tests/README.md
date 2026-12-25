# EVB Body Demo 独立 Host 验证

在 UFM 根目录运行，按需通过 `--output` 指定一个**尚不存在**的目录保存结果。省略后使用临时目录，不写原 build。

```powershell
python -B project/evb_body_demo/tests/run_host.py
python -B project/evb_body_demo/tests/test_wire.py
```

依赖 Python 3.10+、GCC/GNU ld（Windows MinGW 已实测、Linux 为预期可用环境），线级用例还需要与生成器一致的 `cantools==45.3.1`，见 `tools/can_dbc_tools/requirements.txt`。默认使用本仓库产品；`--root` 可指向包含相同结构的隔离候选。二者均用普通和 `-fshort-enums` 两种 Host ABI，不替代 ARM ABI 或实板验收。

- `run_host.py` 编译真正的 `body_demo_init/body_demo_run`、产品 APP/board I/O/通信与生成代码、CanIf/CanBuf/DbcComm；替换的是真实驱动接口的底层资源和前台时钟。测试用 GNU linker wrap 模拟事件 setter 失败，不向生产代码增加测试钩子。覆盖 26 个场景，含 A/B/C 权限断档、DLC/帧身份校验、ADC/PWM、按键消抖、两路故障和事件。
- `test_wire.py` 将手算载荷与独立 Intel/Motorola bit walker、cantools 严格 DLC、实际生成 C 的 pack/unpack 逐项对照。验证 9 帧、11 个载荷、22 个长短 DLC 负例与 8 个范围负例；不把 PDU 解码当产品接收验收。期望来自固定 `wire_goldens.json`，不会由待测生成器产生。

这些测试不访问真实设备、存储、串口 或总线，不能证明 CAN ACK、光学输出或功率负载安全。
