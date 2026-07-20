# SsdFilter

> **简体中文版**: [ReadMe_zh.md](ReadMe_zh.md)

> WDM Boot-Start disk filter driver that spoofs specified HDDs as SSDs.

## 1. Overview

SsdFilter is a Windows kernel-mode filter driver that sits on the disk class driver stack. It intercepts `IOCTL_STORAGE_QUERY_PROPERTY`, ATA, and SCSI pass-through responses and patches the following fields:

| Field | Original | Patched | Effect |
|-------|----------|---------|--------|
| `IncursSeekPenalty` | 1 | 0 | Non-rotational media |
| `TrimEnabled` | 0 | 1 | TRIM support |
| ATA Word 217 (rotation rate) | HDD value | 0x0001 | SSD |
| SCSI VPD 0xB1 (rotation rate) | HDD value | 0x0001 | SSD |

**How it works**: The driver loads at boot (`StartType=0`), identifies each disk automatically, and spoofs only those listed in the registry `TargetDisks` value.

---

## 2. Files

```
WDMSSDFilter.sys    Kernel driver
WDMSSDFilter.inf    Driver installation information
install.bat         Installation script
uninstall.bat       Uninstallation script
update.bat          Driver update script (replace .sys only)
readlog.exe         Ring-buffer log reader
```

## 2.1 Driver Signing Requirements

Windows 10 1607+ enforces driver signature verification. One of the following is required:

### Option A: Test Signing (development / personal use)

```cmd
# Run as Administrator
bcdedit /set testsigning on
```

After reboot, a "Test Mode" watermark appears in the desktop corner.
- Import the certificate as a trusted root CA
- Or self-sign with a test certificate:
```cmd
# Generate test certificate (one-time)
makecert -r -pe -ss PrivateCertStore -n "CN=SsdFilterTest" SsdFilterTest.cer
# Sign the driver
signtool sign /v /s PrivateCertStore /n "SsdFilterTest" /fd SHA256 WDMSSDFilter.sys
```

### Option B: EV Code Signing Certificate (production deployment)

1. Purchase an EV code signing certificate (DigiCert / Sectigo, ~$300-500/year)
2. Sign `.sys` with the EV certificate
3. Optionally: submit HLK tests for Microsoft WHQL signing
4. No special configuration required on target machines

> ⚠️ **Never** use `bcdedit /set nointegritychecks on` — disabling integrity checks is far more dangerous than test signing.

## 2.2 Installation

1. **Sign the driver** (see [2.1 Driver Signing Requirements](#21-driver-signing-requirements)).
2. **Edit `install.bat`** to set the `TARGET_DISKS` variable.
3. **Run as Administrator**:
   ```cmd
   install.bat
   ```
4. **Reboot**.

### What install.bat does

| Step | Action |
|------|--------|
| 1/3 | Copy `WDMSSDFilter.sys` to `C:\Windows\System32\drivers\`, create Boot-Start service |
| 2/3 | Write `TargetDisks` and `LogEnabled` registry values, add to `UpperFilters` |
| 3/3 | Verify service status and `UpperFilters` |

---

## 3. Configuration

All settings are under:
```
HKLM\SYSTEM\CurrentControlSet\Services\SsdFilter\Parameters
```

### 3.1 TargetDisks (required)

**Type**: `REG_MULTI_SZ`

Each entry supports one of two matching modes:

| Format | Example | Matching Logic |
|--------|---------|----------------|
| Device description substring | `VMware, VMware Virtual S` | Checks if `Vendor + " " + Product` contains this substring |
| Disk number | `DiskNumber:0` | Exact match on physical disk number |

**Multi-disk example**:
```
VMware, VMware Virtual S
DiskNumber:3
```

> **Priority**: Disk number matching takes precedence over substring matching.

**Finding disk numbers**:
```powershell
Get-PhysicalDisk | Select DeviceNumber, FriendlyName, BusType, MediaType
```

**Finding Vendor/Product strings (with logging enabled)**:
```cmd
readlog.exe | findstr "Vendor="
```

### 3.2 LogEnabled (optional)

**Type**: `REG_DWORD`

| Value | Effect |
|-------|--------|
| `1` (default) | Allocate ~512 KB ring buffer, record diagnostic logs |
| `0` or absent | Zero memory overhead, all logging silently disabled |

> **Set to 0 in production** to save non-paged pool memory. Set to 1 for debugging; takes effect after reboot.

---

## 4. Logging

### 4.1 Reading Logs

```cmd
readlog.exe                # Print to console
readlog.exe C:\log.txt     # Save to file
```

### 4.2 Log Format

```
[      1] DRIVER  :  42 | Ring-buffer logger initialized
[      2] ADDDEV  :  69 | Attached 'Disk drive'
[      5] COMPLETE:  70 | Vendor='VMware, ' Product='VMware Virtual S'
[     25] COMPLETE: 106 | MATCH by DiskNumber: 0
[     28] FILTER  :  42 | SeekPenalty: IncursSeekPenalty=1 -> FALSE
```

| Tag | Meaning |
|-----|---------|
| `DRIVER` | `DriverEntry` / control device initialization |
| `ADDDEV` | Per-disk `AddDevice` phase |
| `DISPATCH` | IOCTL interception decisions |
| `COMPLETE` | Disk identification and matching results |
| `REGISTRY` | Registry loading and matching attempts |
| `FILTER` | Actual data patching events |

### 4.3 Ring Buffer

- Capacity: 2048 entries
- Memory: Non-paged pool, always resident
- Wraps automatically when full
- Accessed via `\\.\SsdFilterLog` control device

---

## 5. Updating the Driver

When the driver is already installed and only the `.sys` file needs replacement:

```cmd
update.bat
```

> Takes effect after reboot. Registry configuration is preserved.

---

## 6. Uninstallation

```cmd
uninstall.bat
```

**Note**: The uninstall script will:
1. Precisely remove `SsdFilter` from `UpperFilters` (preserving `partmgr` and other filters)
2. Delete the service and driver file
3. **Require a reboot** to complete

---

## 7. Notes

### 7.1 Boot Safety

- The driver is designed to **never fail AddDevice**: the system boots normally even if some disks fail to attach
- `partmgr` in the `UpperFilters` list **must not be removed** — the uninstall script correctly preserves it

### 7.2 VM Compatibility

| Virtual Bus | BusType | Identification Method |
|-------------|---------|-----------------------|
| VMware PVSCSI (SAS) | 10 | Vendor + Product |
| VMware NVMe | 17 | Auto-excluded (no match) |
| Hyper-V SCSI | — | Adjust based on actual Vendor/Product |

### 7.3 Performance

- Only 5 IOCTL types are intercepted; all others pass through
- Disk identification runs once (cached after first IOCTL completion)
- Zero additional memory overhead when logging is disabled

### 7.4 Debugging

- **Do not enable kernel debugger `DbgPrint` in production**
- Use `readlog.exe` instead of `DbgView` — the ring buffer works from the BOOT_START phase
- `LogEnabled=0` eliminates all logging subsystem overhead

### 7.5 Known Limitations

- ATA Word 217 patching is limited to `BusTypeAta` / `BusTypeSata` (SCSI/SAS/NVMe are handled via SeekPenalty + VPD)
- Requires test signing or EV certificate to load
- `SCSI Class` group load order is fixed and does not conflict with other filters of the same class
