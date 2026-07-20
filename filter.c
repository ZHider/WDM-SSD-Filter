/*++
Module Name: filter.c — IOCTL data patching + ring-buffer logging
--*/


#include "Driver.h"
#include "log.h"
#include <ata.h>
#include <ntddscsi.h>

PCSTR DebugPropertyIdToString(_In_ STORAGE_PROPERTY_ID Id)
{
    switch (Id) {
    case StorageDeviceProperty:              return "StorageDeviceProperty";
    case StorageAdapterProperty:             return "StorageAdapterProperty";
    case StorageDeviceIdProperty:            return "StorageDeviceIdProperty";
    case StorageDeviceUniqueIdProperty:      return "StorageDeviceUniqueIdProperty";
    case StorageDeviceWriteCacheProperty:    return "StorageDeviceWriteCacheProperty";
    case StorageMiniportProperty:            return "StorageMiniportProperty";
    case StorageAccessAlignmentProperty:     return "StorageAccessAlignmentProperty";
    case StorageDeviceSeekPenaltyProperty:   return "StorageDeviceSeekPenaltyProperty";
    case StorageDeviceTrimProperty:          return "StorageDeviceTrimProperty";
    case StorageDeviceWriteAggregationProperty: return "StorageDeviceWriteAggregationProperty";
    case StorageDeviceDeviceTelemetryProperty:  return "StorageDeviceDeviceTelemetryProperty";
    default:                                 return "Unknown";
    }
}

NTSTATUS FilterHandleQueryProperty(
    _In_ STORAGE_PROPERTY_ID PropertyId,
    _In_ PVOID               OutputBuffer,
    _In_ size_t              OutputLength,
    _In_ size_t              Information)
{
    UNREFERENCED_PARAMETER(OutputLength);

    switch (PropertyId) {

    case StorageDeviceSeekPenaltyProperty:
        if (Information >= sizeof(DEVICE_SEEK_PENALTY_DESCRIPTOR)) {
            PDEVICE_SEEK_PENALTY_DESCRIPTOR spd = (PDEVICE_SEEK_PENALTY_DESCRIPTOR)OutputBuffer;
            LOG_FLT("SeekPenalty: IncursSeekPenalty=%d -> FALSE", spd->IncursSeekPenalty);
            spd->IncursSeekPenalty = FALSE;
        }
        break;

    case StorageDeviceTrimProperty:
        if (Information >= sizeof(DEVICE_TRIM_DESCRIPTOR)) {
            PDEVICE_TRIM_DESCRIPTOR td = (PDEVICE_TRIM_DESCRIPTOR)OutputBuffer;
            LOG_FLT("Trim: TrimEnabled=%d -> TRUE", td->TrimEnabled);
            td->TrimEnabled = TRUE;
        }
        break;

    case StorageDeviceProperty:
        if (Information >= sizeof(STORAGE_DEVICE_DESCRIPTOR)) {
            PSTORAGE_DEVICE_DESCRIPTOR desc = (PSTORAGE_DEVICE_DESCRIPTOR)OutputBuffer;
            PCSTR vendor = "", product = "", revision = "";
            if (desc->VendorIdOffset && desc->VendorIdOffset < desc->Size)
                vendor = (PCSTR)((PUCHAR)desc + desc->VendorIdOffset);
            if (desc->ProductIdOffset && desc->ProductIdOffset < desc->Size)
                product = (PCSTR)((PUCHAR)desc + desc->ProductIdOffset);
            if (desc->ProductRevisionOffset && desc->ProductRevisionOffset < desc->Size)
                revision = (PCSTR)((PUCHAR)desc + desc->ProductRevisionOffset);

            LOG_FLT("DeviceProp: BusType=%d Vendor='%s' Product='%s' Rev='%s'",
                    desc->BusType, vendor, product, revision);

            if (desc->BusType == BusTypeAta || desc->BusType == BusTypeSata) {
                ULONG ataOffset = desc->Size;
                if (ataOffset + 512 <= (ULONG)Information) {
                    PUSHORT data = (PUSHORT)((PUCHAR)desc + ataOffset);
                    USHORT w217 = data[217];
                    LOG_FLT("ATA Word217: 0x%04X -> 0x0001", w217);
                    if (w217 != 1) data[217] = 1;
                } else {
                    LOG_FLT("DeviceProp: ATA data out of range, offset=%lu", ataOffset);
                }
            }
        }
        break;

    default:
        break;
    }

    return STATUS_SUCCESS;
}

NTSTATUS FilterHandleAtaPassThrough(
    _In_ PIRP   Irp,
    _In_ PVOID  OutputBuffer,
    _In_ size_t OutputLength,
    _In_ size_t Information)
{
    PIO_STACK_LOCATION irpSp = IoGetCurrentIrpStackLocation(Irp);
    PATA_PASS_THROUGH_DIRECT aptd;
    UNREFERENCED_PARAMETER(OutputBuffer);
    UNREFERENCED_PARAMETER(OutputLength);
    UNREFERENCED_PARAMETER(Information);

    if (irpSp->Parameters.DeviceIoControl.InputBufferLength < sizeof(ATA_PASS_THROUGH_DIRECT))
        return STATUS_SUCCESS;

    aptd = (PATA_PASS_THROUGH_DIRECT)Irp->AssociatedIrp.SystemBuffer;

    if (aptd->AtaFlags & ATA_FLAGS_DATA_IN) {
        UCHAR cmd = aptd->CurrentTaskFile[6];
        if ((cmd == 0xEC || cmd == 0xA1) && aptd->DataBuffer && aptd->DataTransferLength >= 512) {
            PUSHORT data = (PUSHORT)aptd->DataBuffer;
            USHORT w217 = data[217];
            LOG_FLT("ATA IDENTIFY(cmd=0x%02X) Word217: 0x%04X -> 0x0001", cmd, w217);
            if (w217 != 1) data[217] = 1;
        }
    }

    return STATUS_SUCCESS;
}

NTSTATUS FilterHandleScsiPassThrough(
    _In_ PIRP   Irp,
    _In_ PVOID  OutputBuffer,
    _In_ size_t OutputLength,
    _In_ size_t Information)
{
    PIO_STACK_LOCATION irpSp = IoGetCurrentIrpStackLocation(Irp);
    PSCSI_PASS_THROUGH_DIRECT sptd;
    UNREFERENCED_PARAMETER(OutputBuffer);
    UNREFERENCED_PARAMETER(OutputLength);
    UNREFERENCED_PARAMETER(Information);

    if (irpSp->Parameters.DeviceIoControl.InputBufferLength < sizeof(SCSI_PASS_THROUGH_DIRECT))
        return STATUS_SUCCESS;

    sptd = (PSCSI_PASS_THROUGH_DIRECT)Irp->AssociatedIrp.SystemBuffer;

    if (sptd->CdbLength >= 6 && sptd->Cdb[0] == 0x12) {
        UCHAR evpd = sptd->Cdb[1] & 0x01;
        UCHAR page = sptd->Cdb[2];
        if (evpd && page == 0xB1 && sptd->DataBuffer && sptd->DataTransferLength >= 6) {
            PUCHAR vpd = (PUCHAR)sptd->DataBuffer;
            USHORT rot = (USHORT)((vpd[4] << 8) | vpd[5]);
            LOG_FLT("SCSI VPD B1 RotationRate: 0x%04X -> 0x0001", rot);
            if (rot != 1) { vpd[4] = 0; vpd[5] = 1; }
        }
    }

    return STATUS_SUCCESS;
}
