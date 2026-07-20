/*++
Module Name: filter.c
Abstract: Core IOCTL interception logic. Patches completion buffers to
          make a HDD appear as SSD:
            - SeekPenalty → FALSE
            - Trim         → TRUE
            - ATA Word 217 → 0x0001 (non-rotating)
            - SCSI VPD 0xB1 rotation rate → 0x0001

IMPORTANT: These functions are called from a completion routine that
may run at DISPATCH_LEVEL. They MUST NOT be pageable.
--*/

#include "Driver.h"

/*
 * Determine whether an IOCTL should be intercepted for the given disk.
 * Called from EvtIoDeviceControl / EvtIoInternalDeviceControl at
 * PASSIVE_LEVEL, but also from tests.  Safe at any IRQL.
 */
BOOLEAN FilterShouldIntercept(
    _In_ PFILTER_DEVICE_CONTEXT ctx,
    _In_ ULONG                  IoControlCode)
{
    if (!ctx->IsTargetDisk) return FALSE;

    switch (IoControlCode) {
    case IOCTL_STORAGE_QUERY_PROPERTY:
    case IOCTL_ATA_PASS_THROUGH_DIRECT:
    case IOCTL_ATA_PASS_THROUGH:
    case IOCTL_SCSI_PASS_THROUGH_DIRECT:
    case IOCTL_SCSI_PASS_THROUGH:
        return TRUE;
    default:
        return FALSE;
    }
}

/*
 * Handle IOCTL_STORAGE_QUERY_PROPERTY completion.
 * PropertyId and QueryType were pre-read from the input buffer BEFORE
 * forwarding the request, because METHOD_BUFFERED causes the lower driver
 * to overwrite the input area with output data.
 */
NTSTATUS FilterHandleQueryProperty(
    _In_ PFILTER_DEVICE_CONTEXT ctx,
    _In_ STORAGE_PROPERTY_ID    PropertyId,
    _In_ STORAGE_QUERY_TYPE     QueryType,
    _In_ PVOID                  OutputBuffer,
    _In_ size_t                 OutputLength,
    _In_ size_t                 Information)
{
    UNREFERENCED_PARAMETER(ctx);
    UNREFERENCED_PARAMETER(QueryType);

    DBG_TRACE("  QueryProperty: PropertyId=%d (%s) QueryType=%d OutLen=%llu Info=%llu",
              PropertyId,
              DebugPropertyIdToString(PropertyId),
              QueryType,
              (ULONG64)OutputLength,
              (ULONG64)Information);

    switch (PropertyId) {

    /* ① SeekPenalty → force FALSE (SSD has no seek penalty) */
    case StorageDeviceSeekPenaltyProperty:
        if (Information >= sizeof(DEVICE_SEEK_PENALTY_DESCRIPTOR)) {
            PDEVICE_SEEK_PENALTY_DESCRIPTOR spd =
                (PDEVICE_SEEK_PENALTY_DESCRIPTOR)OutputBuffer;

            DBG_INFO("  >>> INTERCEPT SeekPenalty: original=%d => forcing FALSE",
                     spd->IncursSeekPenalty);
            spd->IncursSeekPenalty = FALSE;
            DBG_INFO("  >>> SeekPenalty patched OK");
        }
        break;

    /* ② Trim → force TRUE (SSD supports TRIM) */
    case StorageDeviceTrimProperty:
        if (Information >= sizeof(DEVICE_TRIM_DESCRIPTOR)) {
            PDEVICE_TRIM_DESCRIPTOR td =
                (PDEVICE_TRIM_DESCRIPTOR)OutputBuffer;

            DBG_INFO("  >>> INTERCEPT Trim: original=%d => forcing TRUE",
                     td->TrimEnabled);
            td->TrimEnabled = TRUE;
            DBG_INFO("  >>> Trim patched OK");
        }
        break;

    /* ③ DeviceProperty → patch ATA rotation rate if embedded */
    case StorageDeviceProperty:
        if (Information >= sizeof(STORAGE_DEVICE_DESCRIPTOR)) {
            PSTORAGE_DEVICE_DESCRIPTOR desc =
                (PSTORAGE_DEVICE_DESCRIPTOR)OutputBuffer;

            DBG_INFO("  >>> INTERCEPT DeviceProperty: BusType=%d", desc->BusType);

            if (desc->BusType == BusTypeAta || desc->BusType == BusTypeSata) {
                ULONG ataOffset = desc->Size;
                if (ataOffset + 512 <= (ULONG)Information) {
                    PUSHORT identifyData = (PUSHORT)((PUCHAR)desc + ataOffset);
                    USHORT word217 = identifyData[217];

                    DBG_INFO("  >>> ATA Identify Word217 (RotationRate) = 0x%04X (%u)",
                             word217, word217);

                    if (word217 != 1) {
                        identifyData[217] = 1;
                        DBG_INFO("  >>> Word217 patched: 0x%04X => 0x0001 (Non-rotating)",
                                 word217);
                    }
                } else {
                    DBG_TRACE("  >>> ATA Identify data not present (offset=%lu info=%llu)",
                              ataOffset, (ULONG64)Information);
                }
            }
        }
        break;

    default:
        DBG_TRACE("  QueryProperty: PropertyId=%d not intercepted", PropertyId);
        break;
    }

    return STATUS_SUCCESS;
}

/*
 * Handle IOCTL_ATA_PASS_THROUGH_DIRECT / IOCTL_ATA_PASS_THROUGH completion.

/*
 * Handle IOCTL_ATA_PASS_THROUGH_DIRECT / IOCTL_ATA_PASS_THROUGH completion.
 * Intercepts ATA IDENTIFY DEVICE (0xEC) / IDENTIFY PACKET DEVICE (0xA1)
 * and patches Word 217 (rotation rate) to 0x0001 (non-rotating / SSD).
 */
NTSTATUS FilterHandleAtaPassThrough(
    _In_ PFILTER_DEVICE_CONTEXT ctx,
    _In_ WDFREQUEST             Request,
    _In_ PVOID                  OutputBuffer,
    _In_ size_t                 OutputLength,
    _In_ size_t                 Information)
{
    PVOID  inBuf = NULL;
    size_t inLen = 0;
    PATA_PASS_THROUGH_DIRECT aptd;
    NTSTATUS status;

    UNREFERENCED_PARAMETER(ctx);
    UNREFERENCED_PARAMETER(OutputBuffer);
    UNREFERENCED_PARAMETER(OutputLength);
    UNREFERENCED_PARAMETER(Information);

    status = WdfRequestRetrieveInputBuffer(Request, sizeof(ATA_PASS_THROUGH_DIRECT),
                                           &inBuf, &inLen);
    if (!NT_SUCCESS(status) || !inBuf) return STATUS_NOT_HANDLED;

    aptd = (PATA_PASS_THROUGH_DIRECT)inBuf;

    /* Only intercept DATA-IN commands (device → host) */
    if (aptd->AtaFlags & ATA_FLAGS_DATA_IN) {
        UCHAR command = aptd->CurrentTaskFile[6]; /* Command register */

        DBG_TRACE("  AtaPassThrough: Command=0x%02X DataBufferLength=%lu",
                  command, aptd->DataBufferLength);

        if ((command == 0xEC || command == 0xA1) &&
            aptd->DataBuffer && aptd->DataBufferLength >= 512) {

            PUSHORT identifyData = (PUSHORT)aptd->DataBuffer;
            USHORT word217 = identifyData[217];

            DBG_INFO("  >>> INTERCEPT ATA IDENTIFY: Word217=0x%04X", word217);

            if (word217 != 1) {
                identifyData[217] = 1;
                DBG_INFO("  >>> ATA IDENTIFY Word217 patched => 0x0001 (SSD)");
            }

            DBG_TRACE("  >>> Word0=0x%04X Word1=0x%04X",
                      identifyData[0], identifyData[1]);
        }
    }

    return STATUS_SUCCESS;
}

/*
 * Handle IOCTL_SCSI_PASS_THROUGH_DIRECT / IOCTL_SCSI_PASS_THROUGH completion.
 * Intercepts SCSI INQUIRY VPD Page 0xB1 (Block Device Characteristics)
 * and patches the Medium Rotation Rate (bytes 4-5) to 0x0001 (non-rotating).
 */
NTSTATUS FilterHandleScsiPassThrough(
    _In_ PFILTER_DEVICE_CONTEXT ctx,
    _In_ WDFREQUEST             Request,
    _In_ PVOID                  OutputBuffer,
    _In_ size_t                 OutputLength,
    _In_ size_t                 Information)
{
    PVOID  inBuf = NULL;
    size_t inLen = 0;
    PSCSI_PASS_THROUGH_DIRECT sptd;
    NTSTATUS status;

    UNREFERENCED_PARAMETER(ctx);
    UNREFERENCED_PARAMETER(OutputBuffer);
    UNREFERENCED_PARAMETER(OutputLength);
    UNREFERENCED_PARAMETER(Information);

    status = WdfRequestRetrieveInputBuffer(Request,
                                           sizeof(SCSI_PASS_THROUGH_DIRECT),
                                           &inBuf, &inLen);
    if (!NT_SUCCESS(status) || !inBuf) return STATUS_NOT_HANDLED;

    sptd = (PSCSI_PASS_THROUGH_DIRECT)inBuf;

    /* Check: INQUIRY (0x12), EVPD=1, Page Code=0xB1 */
    if (sptd->CdbLength >= 6 && sptd->Cdb[0] == 0x12) {
        UCHAR evpd = sptd->Cdb[1] & 0x01;
        UCHAR page = sptd->Cdb[2];

        DBG_TRACE("  ScsiPassThrough: INQUIRY EVPD=%d Page=0x%02X DataLen=%lu",
                  evpd, page, sptd->DataTransferLength);

        if (evpd && page == 0xB1 &&
            sptd->DataBuffer && sptd->DataTransferLength >= 6) {

            PUCHAR vpd = (PUCHAR)sptd->DataBuffer;
            USHORT rotRate = (USHORT)((vpd[4] << 8) | vpd[5]);

            DBG_INFO("  >>> INTERCEPT SCSI VPD 0xB1: RotationRate=0x%04X (%u)",
                     rotRate, rotRate);

            if (rotRate != 1) {
                vpd[4] = 0x00;
                vpd[5] = 0x01;  /* 0x0001 = Non-rotating media */
                DBG_INFO("  >>> SCSI VPD 0xB1 RotationRate patched => 0x0001");
            }
        }
    }

    return STATUS_SUCCESS;
}
