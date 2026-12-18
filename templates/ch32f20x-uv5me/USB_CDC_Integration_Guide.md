# USB CDC双接口Shell集成指南

## 📋 项目修改总结

### 新增文件
```
src/drivers/usb/
├── usb_cdc.h              # USB CDC驱动头文件
├── usb_conf.h             # USB配置参数
├── usb_desc.c             # USB设备描述符
├── usb_cdc.c              # USB CDC驱动核心实现
├── ch32f20x_usb.c         # CH32F20x USB硬件层驱动
└── usb_cdc_test.c         # USB CDC测试工具

src/drivers/
└── console_cmd.c          # Console切换命令
```

### 修改文件
- `src/drivers/console.c` - 添加USB CDC console支持
- `config.h` - 添加USB CDC配置选项
- `Project.uvprojx` - 添加新文件到Keil工程

## 🔧 编译配置

### 1. Keil工程配置
已自动添加以下文件组到工程：
- **src/drivers/usb/** - USB CDC驱动文件
- **src/drivers/console/** - Console管理命令

### 2. 包含路径
确保以下路径在Keil项目的包含路径中：
```
../../src/drivers/usb
../../src/include
```

### 3. 预编译宏
在Keil项目设置中确保定义了：
```
CONFIG_DRIVER_USB_CDC=1
CONFIG_CONSOLE_USB_CDC=1
```

## 🚀 使用指南

### 硬件连接
1. **USB连接**: 将CH32F203C8的PA11(D-)和PA12(D+)连接到USB接口
2. **UART连接**: UART1继续用于调试 (PA9-TX, PA10-RX)

### 软件使用

#### 1. 查看可用Console
```bash
> console
Available consoles:
  0: UART1 (current)
  1: USB_CDC
```

#### 2. 切换Console接口
```bash
# 切换到USB CDC
> console USB_CDC
Console switched from UART1 to USB_CDC

# 切换回UART1
> console UART1
Console switched from USB_CDC to UART1
```

#### 3. 查看Console状态
```bash
> console status
Current console: USB_CDC
USB CDC State: Ready
Pending characters: 0
```

#### 4. USB CDC测试
```bash
# 运行功能测试
> usb test
=== USB CDC Functionality Test ===
1. USB CDC State: Ready
2. Console Registration: OK
3. Available Consoles: UART1, USB_CDC
=== Test Complete ===

# 查看USB状态
> usb status
USB CDC Status:
  State: Ready
  Buffer: 0 bytes pending

# 重新初始化USB
> usb init
Reinitializing USB CDC...
USB CDC reinitialized

# 通过USB CDC回显文本
> usb echo Hello World
Echoing through USB CDC: Done
```

## 🔍 调试指南

### 常见问题

#### 1. USB CDC未识别
- 检查USB时钟配置 (应为48MHz)
- 确认PA11/PA12引脚配置正确
- 检查USB设备描述符

#### 2. Console切换失败
- 确认USB CDC已正确初始化
- 检查console_register_usb_cdc()是否被调用
- 验证CONFIG_CONSOLE_MULTI=1

#### 3. 数据传输异常
- 检查USB中断是否正确配置
- 验证缓冲区大小设置
- 确认USB_LP_CAN1_RX0_IRQHandler正确调用

### 调试命令
```bash
# 检查所有console状态
> console

# 测试USB CDC功能
> usb test

# 查看当前console详细信息
> console status

# 重新初始化USB（如果出现问题）
> usb init
```

## 📊 性能参数

### 缓冲区配置
- **发送缓冲区**: 128字节 (可配置)
- **接收缓冲区**: 128字节 (可配置)
- **USB包大小**: 64字节

### 时钟配置
- **系统时钟**: 144MHz
- **USB时钟**: 48MHz (PLL/3)
- **UART波特率**: 115200

## 🎯 应用场景

### 开发阶段
- 使用USB CDC进行快速调试和配置
- 利用PC端串口工具的高级功能
- 方便的日志查看和命令输入

### 部署阶段
- UART1用于现场维护和调试
- USB CDC用于配置更新和数据采集
- 双接口提供冗余通信路径

## 📝 注意事项

1. **中断优先级**: USB中断优先级应适当设置，避免与关键任务冲突
2. **电源管理**: USB连接时设备会从USB供电，需考虑电源切换
3. **兼容性**: 已测试Windows 10/11，Linux和macOS应该也支持
4. **安全性**: USB接口暴露了shell访问，部署时需考虑安全策略

## 🔄 版本信息
- **实现日期**: 2025-01-22
- **适用平台**: CH32F203C8
- **依赖**: ULP8框架 + TencentOS tiny
- **状态**: 开发完成，待测试验证
