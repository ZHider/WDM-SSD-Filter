# SsdFilter 用户手册

> WDM Boot-Start 磁盘过滤器，将指定 HDD 伪装为 SSD。

## 1. 概述

SsdFilter 是一个 Windows 内核过滤器驱动，挂载在磁盘类驱动栈上，拦截 `IOCTL_STORAGE_QUERY_PROPERTY`、ATA/SCSI 透传命令的返回结果，修改以下字段：

| 属性 | 原值 | 改值 | 效果 |
|------|------|------|------|
| `IncursSeekPenalty` | 1 | 0 | 声明为非旋转介质 |
| `TrimEnabled` | 0 | 1 | 声明支持 TRIM |
| ATA Word 217 (旋转速率) | HDD 值 | 0x0001 | 声明为 SSD |
| SCSI VPD 0xB1 (旋转速率) | HDD 值 | 0x0001 | 声明为 SSD |

**工作原理**：驱动随系统启动加载（`StartType=0`），对每个磁盘设备自动识别，并仅对注册表 `TargetDisks` 中列出的磁盘执行伪装。

---

## 2. 文件清单

```
KMDFSSDFilter.sys    内核驱动
KMDFSSDFilter.inf    驱动安装信息
install.bat          安装脚本
uninstall.bat        卸载脚本
update.bat           驱动更新脚本（仅替换 .sys）
readlog.exe          环形缓冲区日志读取工具
```

## 2.1 驱动签名要求

Windows 10 1607+ 强制驱动签名验证。加载本驱动需要以下任一条件：

**方案 A：测试模式（开发/个人使用）**
```cmd
REM 管理员执行
bcdedit /set testsigning on
```
重启后桌面右下角出现"测试模式"水印。然后用测试证书签名即可加载：
```cmd
REM 生成测试证书（一次性）
makecert -r -pe -ss PrivateCertStore -n "CN=SsdFilterTest" SsdFilterTest.cer
REM 签名驱动
signtool sign /v /s PrivateCertStore /n "SsdFilterTest" /fd SHA256 KMDFSSDFilter.sys
```

**方案 B：EV 代码签名证书（生产部署）**
1. 购买 EV 代码签名证书（DigiCert / Sectigo，约 $300-500/年）
2. 用 EV 证书签名 `.sys`
3. 可选：提交 HLK 测试通过后微软签发 WHQL 签名
4. 用户端无需任何特殊配置

> ⚠️ **禁止** `bcdedit /set nointegritychecks on`——禁用完整性检查比测试模式危险数倍。

1. **签名驱动**（参照 [2.1 驱动签名要求](#21-驱动签名要求) 完成签名）。

2. **编辑 `install.bat`**，确认 `TARGET_DISKS` 变量：
   set TARGET_DISKS=VMware, VMware Virtual S
   ```

3. **以管理员身份运行**：
   ```cmd
   install.bat
   ```

4. **重启系统**。

### 安装脚本做了什么

| 步骤 | 操作 |
|------|------|
| 1/4 | 清理旧服务、注册表 |
| 2/4 | 复制 `KMDFSSDFilter.sys` 到 `C:\Windows\System32\drivers\`，创建 Boot-Start 服务 |
| 3/4 | 写入 `TargetDisks` 和 `LogEnabled` 注册表项，添加到 `UpperFilters` |
| 4/4 | 验证服务状态及 `UpperFilters` |

---

## 4. 配置

所有配置项位于：
```
HKLM\SYSTEM\CurrentControlSet\Services\SsdFilter\Parameters
```

### 4.1 TargetDisks（必填）

**类型**：`REG_MULTI_SZ`

每条记录的匹配方式：

| 格式 | 示例 | 匹配逻辑 |
|------|------|----------|
| 设备描述子串 | `VMware, VMware Virtual S` | 检查 `Vendor + " " + Product` 是否包含该子串 |
| 磁盘编号 | `DiskNumber:0` | 精确匹配物理磁盘编号 |

**多磁盘示例**：
```
VMware, VMware Virtual S
DiskNumber:3
```

> **优先级**：磁盘编号匹配优先于子串匹配。

**查看磁盘编号**：
```powershell
Get-PhysicalDisk | Select DeviceNumber, FriendlyName, BusType, MediaType
```

**查看 Vendor/Product（启用日志后）**：
```cmd
readlog.exe | findstr "Vendor="
```

### 4.2 LogEnabled（可选）

**类型**：`REG_DWORD`

| 值 | 效果 |
|----|------|
| `1`（默认） | 分配 ~512 KB 环形缓冲区，记录诊断日志 |
| `0` 或缺失 | 零内存开销，所有日志静默关闭 |

> **生产环境建议设为 0**，节省非分页池内存。调试时设为 1，重启后生效。

---

## 5. 日志

### 5.1 读取日志

```cmd
readlog.exe                # 输出到控制台
readlog.exe C:\log.txt     # 保存到文件
```

### 5.2 日志格式

```
[      1] DRIVER  :  42 | Ring-buffer logger initialized
[      2] ADDDEV  :  69 | Attached 'Disk drive'
[      5] COMPLETE:  70 | Vendor='VMware, ' Product='VMware Virtual S'
[     25] COMPLETE: 106 | MATCH by DiskNumber: 0
[     28] FILTER  :  42 | SeekPenalty: IncursSeekPenalty=1 -> FALSE
```

| 标签 | 含义 |
|------|------|
| `DRIVER` | `DriverEntry` / 控制设备初始化 |
| `ADDDEV` | 每个磁盘的 `AddDevice` 阶段 |
| `DISPATCH` | IOCTL 拦截决策 |
| `COMPLETE` | 磁盘识别及匹配结果 |
| `REGISTRY` | 注册表加载及匹配尝试 |
| `FILTER` | 实际数据修补事件 |

### 5.3 环形缓冲区

- 容量：2048 条记录
- 内存：非分页池，始终驻留
- 满时自动覆盖最早记录
- 通过 `\\.\SsdFilterLog` 控制设备读取

---

## 6. 更新驱动

驱动已安装，仅需替换 `.sys` 文件：

```cmd
update.bat
```

> 重启后生效。注册表配置不受影响。

---

## 7. 卸载

```cmd
uninstall.bat
```

**注意**：卸载脚本会：
1. 从 `UpperFilters` 中精确移除 `SsdFilter`（保留 `partmgr` 等其他过滤器）
2. 删除服务及驱动文件
3. **需要重启**彻底卸载

---

## 8. 注意事项

### 8.1 启动安全

- 驱动设计为 **永不失败 AddDevice**：即使部分磁盘挂载失败，系统仍可正常启动
- `UpperFilters` 列表中的 `partmgr` **不可删除**——卸载脚本已正确保护

### 8.2 虚拟机兼容性

| 虚拟总线 | BusType | 识别方式 |
|----------|---------|----------|
| VMware PVSCSI (SAS) | 10 | Vendor + Product |
| VMware NVMe | 17 | 自动排除（不匹配） |
| Hyper-V SCSI | — | 需根据实际 Vendor/Product 调整 |

### 8.3 性能

- 仅拦截 5 种 IOCTL 类型，其余全部直通
- 匹配识别仅执行一次（首次 IOCTL 完成后缓存结果）
- 禁用日志时零附加内存开销

### 8.4 调试

- **不要在生产环境启用内核调试器 `DbgPrint`**
- 使用 `readlog.exe` 替代 `DbgView`——环形缓冲区在 BOOT_START 阶段即可工作
- `LogEnabled=0` 完全消除日志子系统开销

### 8.5 已知限制

- 仅支持 `BusTypeAta` / `BusTypeSata` 的 ATA Word 217 修补（SCSI/SAS/NVMe 通过 SeekPenalty + VPD 处理）
- 需测试签名或 EV 签名才能加载
- `SCSI Class` 组加载顺序固定，不与其他同类过滤器冲突
