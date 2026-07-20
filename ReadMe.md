# SsdFilter — Windows 磁盘 SSD 伪装过滤驱动

让 Windows 将指定的 HDD 机械硬盘识别为 SSD 固态硬盘。

## 原理

Windows 判断 SSD/HDD 主要依据三个属性：

| 属性 | HDD 值 | 伪装为 SSD |
|------|--------|-----------|
| `IncursSeekPenalty` (寻道惩罚) | `1` | `0` |
| `TrimEnabled` (TRIM 支持) | `0` | `1` |
| ATA Word 217 (旋转速率) | `7200` / 非 1 | `0x0001` (非旋转) |

本驱动作为 DiskDrive 类上层过滤器，拦截 `IOCTL_STORAGE_QUERY_PROPERTY` 的完成响应并篡改以上字段。**不修改硬盘固件**，仅影响 Windows 操作系统层面的判断。

效果：
- 设备管理器 → 磁盘属性 → 显示为"固态硬盘"
- 优化驱动器 (dfrgui) → 执行 TRIM 而非碎片整理
- 任务管理器 → MediaType 显示 "SSD"
- `Get-PhysicalDisk` → MediaType = SSD

## 系统要求

- **Windows 10 1903+ (10.0.18362+) / Windows 11**
- **测试签名模式**（开发/测试阶段）：

```powershell
# 以管理员身份运行，然后重启
bcdedit /set testsigning on
```

右下角出现"测试模式"水印表示已启用。

> 生产环境需 EV 代码签名证书 + WHQL 认证。

## 安装

### 1. 编译

- Visual Studio 2022+ + WDK 10.0.26100+
- 打开 `KMDF SSD Filter.slnx`
- 选择 `Debug | x64` 或 `Release | x64`
- 生成 → 生成解决方案

### 2. 签名（测试）

```powershell
# 创建测试证书（仅首次）
MakeCert /r /pe /ss PrivateCertStore /n "CN=SsdFilterTest" SsdFilterTest.cer

# 将证书导入受信任的根证书颁发机构
certutil -addstore root SsdFilterTest.cer

# 签名驱动
signtool sign /v /s PrivateCertStore /n "SsdFilterTest" /fd SHA256 SsdFilter.sys
```

### 3. 安装驱动

```powershell
pnputil /add-driver KMDFSSDFilter.inf /install
```

## 项目结构

```
SsdFilter/
├── Driver.h              # 主头文件 — 类型、宏、函数声明
├── Driver.c              # DriverEntry, EvtDeviceAdd, EvtDevicePrepareHardware
├── Device.c / Device.h   # FilterDeviceCreate — 过滤设备创建
├── Queue.c / Queue.h     # I/O 队列 + IOCTL 分发 + 完成例程
├── filter.c              # 核心拦截: SeekPenalty/Trim/ATA Word217/SCSI VPD
├── identify.c            # 磁盘身份查询 (序列号/型号/原始属性)
├── registry.c            # 注册表目标磁盘列表读取与匹配
├── debug.c               # DbgPrintEx 调试输出辅助
├── KMDFSSDFilter.inf     # DiskDrive 类 Upper Filter (AddFilter 声明式)
└── KMDF SSD Filter.vcxproj
```

> `Public.h` / `Trace.h` 为最小化包装，WPP 已禁用，调试走 `DbgPrintEx`。

## 配置目标磁盘

### 查看磁盘信息

先确认要伪装的磁盘：

```powershell
Get-PhysicalDisk | Select-Object DeviceNumber, FriendlyName, SerialNumber, MediaType
```

输出示例：
```
DeviceNumber FriendlyName              SerialNumber          MediaType
------------ ------------              ------------          ---------
           0 Samsung SSD 980 PRO       S5GXNF0T123456        SSD
           1 WDC WD10EZEX-00WN4A0      WD-WCC3F0123456       HDD
           2 ST2000DM008-2FR102        ZFL12345              HDD
```

### 设置注册表

```powershell
$key = "HKLM:\SYSTEM\CurrentControlSet\Services\SsdFilter\Parameters"
New-Item -Path $key -Force

# 指定要伪装的磁盘（支持三种格式）
Set-ItemProperty -Path $key -Name "TargetDisks" -Value @(
    "WD-WCC3F0123456",         # 按序列号匹配
    "DiskNumber:2",            # 按磁盘编号匹配
    "ST2000DM008-2FR102_ZFL12345"  # 按型号_序列号组合匹配
) -Type MultiString
```

> **优先级**：`DiskNumber:N` > 序列号精确匹配。建议用序列号匹配，磁盘编号在重启后可能变化。

### 生效

```powershell
# 重新扫描磁盘使配置生效
pnputil /restart-device "SCSI\Disk&Ven_WDC&Prod_WD10EZEX-00WN4A0\..."
```

或直接**重启计算机**。

## 验证

```powershell
# 检查 MediaType 是否变为 SSD
Get-PhysicalDisk -DeviceNumber 2 | Select-Object MediaType, BusType

# 检查 TRIM 是否启用
fsutil behavior query DisableDeleteNotify
# 应返回 0（TRIM 启用）

# 优化驱动器
dfrgui
# 目标磁盘应显示为"固态硬盘"
```

## 查看调试输出

驱动使用 `DbgPrintEx` 输出调试信息。查看方法：

### DebugView（推荐测试用）

1. 下载 [Sysinternals DebugView](https://learn.microsoft.com/sysinternals/downloads/debugview)
2. 以管理员运行
3. 菜单 → Capture → **Capture Kernel**（勾选）
4. 过滤器：`SsdFilter`

### 启用内核调试输出

```powershell
reg add "HKLM\SYSTEM\CurrentControlSet\Control\Session Manager\Debug Print Filter" /v IHVDRIVER /t REG_DWORD /d 0xFFFFFFFF /f
```

重启后生效。

### Release vs Debug 日志量

| 构建 | 日志级别 | 典型输出示例 |
|------|---------|-------------|
| Debug | TRACE（全量） | 每次 IOCTL 分发、每个 PropertyId 查询详情 |
| Release | INFO（关键） | 加载/卸载、磁盘识别结果、拦截确认 |

Release 典型输出：
```
[SsdFilter] INFO  ========================================
[SsdFilter] INFO    SsdFilter Driver Loading
[SsdFilter] INFO    Build: Jul 20 2026 16:30:00
[SsdFilter] INFO  EvtDeviceAdd: new disk device arriving
[SsdFilter] INFO    DiskNumber   = 2 (PhysicalDrive2)
[SsdFilter] INFO    MATCH by SerialNumber: "WD-WCC3F0123456"
[SsdFilter] INFO    *** THIS DISK IS TARGETED FOR SSD SPOOFING ***
[SsdFilter] INFO    >>> INTERCEPT SeekPenalty: original=1 => forcing FALSE
[SsdFilter] INFO    >>> SeekPenalty patched OK
[SsdFilter] INFO    >>> INTERCEPT Trim: original=0 => forcing TRUE
[SsdFilter] INFO    >>> Trim patched OK
```

## 卸载

```powershell
# 移除驱动
pnputil /delete-driver KMDFSSDFilter.inf /uninstall

# 关闭测试签名模式（如果不再需要）
bcdedit /set testsigning off

# 重启
```

## 常见问题

**Q: 安装后磁盘没变化？**
A: 检查注册表 `TargetDisks` 是否正确配置，确认序列号与 `Get-PhysicalDisk` 输出一致（注意大小写不敏感）。

**Q: 第三方工具（CrystalDiskInfo 等）仍显示 HDD？**
A: 正常。本驱动只拦截 Windows 的 IOCTL 查询，第三方工具可能直接用 ATA PASS-THROUGH 绕过驱动栈。驱动不支持时用 `Get-PhysicalDisk` 验证。

**Q: 驱动加载失败？**
A: 确认 `testsigning` 已启用、驱动已签名、Secure Boot 已关闭（或使用已签名的 shim）。
