# UFM 工程创建工具

PRJ-01 支持在 Windows 新建和刷新 CVM0146 EVB 独立冷启动工程。默认生成到仓库的 project 目录。生成和编译均不需要 Make、Tk、旧脚本或示例产品。

## 启动

Windows 需要 Python 3.12、Python 启动器和 Microsoft Edge WebView2 Runtime。首次安装依赖时在仓库根目录运行以下命令。

~~~powershell
py -3.12 -m pip install -r tools/prj/requirements.txt
~~~

双击 [start.bat](start.bat)。也可以在仓库根目录执行下列命令，启动同一窗口。

~~~powershell
py -3.12 -B tools/prj
~~~

1. 在“新建工程”填写工程名。只接受英文字母开头的字母、数字和下划线组合，最多 48 位。
2. 查看右侧“工程文件”和“编译分组”，确认目标路径，点击“生成工程”。
3. 点击“打开 Keil”，或直接打开 project 下同名目录内的 uvprojx。需要已安装 Keil µVision 5、Arm Compiler 6 和 CVA.M01 设备包。按钮使用 Windows 的 uvprojx 文件关联。
4. 在 Keil 执行 Rebuild。obj 下应得到 AXF、HEX 和 MAP。工程引用仓库相对路径，不要单独移动产品目录。

**启动边界**：向量从 0 开始，适用于独立工程。不要用作现有 Bootloader 下的 APP。工具不执行下载。默认 main.c 在 board_idle 中等待中断，不配置负载输出、周期唤醒或看门狗服务。

## 后续修改

| 位置 | 用法 |
|---|---|
| src/main.c、board/ | 由开发者维护。普通源码内容变化直接编译 |
| project.json | 在 sources 登记新增的 src 或 board 下的 C 文件。新增头文件目录写入 include_dirs，路径用 / |
| config/project.config | 当前只支持修改 CONFIG_STACK_SIZE、CONFIG_HEAP_SIZE。以 0x 开头，单位字节，均按 8 字节对齐 |
| config/board.json | 现阶段固定为 CVM0146 EVB，pins 留空 |
| generated/ulp/config.h、linker/cvm0146.sct、uvprojx | 工具维护。请勿手改，刷新发现冲突会停止 |
| generated/prj/manifest.json | 记录上述三个文件的上次生成摘要，随工程保存 |

修改清单或配置后，在“已有工程”选择产品，点击“重新检查”，确认差异后点击“刷新工程”。如果 Keil 已打开该工程，请先关闭再刷新，防止 IDE 回写旧内容。未在清单登记的业务文件不会自动加入工程。工程无变更时可以直接打开 Keil。

刷新只处理生成器负责的文件。用户修改过的生成文件须先核对并恢复，工具不会直接覆盖。不要删除生成清单或同时用多个窗口修改同一产品。窗口使用本地页面，WebView2 的缓存位于 %LOCALAPPDATA%\\UFM\\prj\\WebView2。

## 维护与验证

- [统一设计](../../docs/06-开发与交付/配置工具预研/PRJ-00-工程生成器与产品目录设计.md)
- [PRJ-01 验收记录](../../docs/07-评审与验证/PRJ-01-CVM0146独立工程生成验收.md)
- [平台输入](catalog/cvm0146/platform.json)、[启动模板](../../templates/cvm0146/template.json)、[Keil 骨架](../../templates/common/cvm0146/Project.uvprojx.in)

~~~powershell
py -3.12 -B -m unittest discover -s tools/prj/tests
py -3.12 -B tools/prj/tests/window_smoke.py
~~~

两个测试仅写入临时工程。第二个测试使用真实 WebView2 窗口，自动新建并刷新。Kconfig 模块选择、外设配置、Bootloader 与 APP 模板尚未开放。
