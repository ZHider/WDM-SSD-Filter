/*++
Module Name: debug.c
Abstract: Debug output helpers — property/descriptor dump functions.
--*/

#include "Driver.h"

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

VOID DebugDumpDeviceDescriptor(_In_ PSTORAGE_DEVICE_DESCRIPTOR Desc)
{
    DBG_INFO("  DeviceDescriptor: Version=%lu Size=%lu",
             Desc->Version, Desc->Size);
    DBG_INFO("    DeviceType=0x%02X Removable=%d BusType=%d",
             Desc->DeviceType, Desc->RemovableMedia, Desc->BusType);
    DBG_INFO("    VendorIdOffset=%lu ProductIdOffset=%lu SerialNumberOffset=%lu",
             Desc->VendorIdOffset, Desc->ProductIdOffset, Desc->SerialNumberOffset);

    if (Desc->SerialNumberOffset && Desc->SerialNumberOffset < Desc->Size) {
        DBG_INFO("    SerialNumber = \"%s\"",
                 (PCSTR)((PUCHAR)Desc + Desc->SerialNumberOffset));
    }
    if (Desc->ProductIdOffset && Desc->ProductIdOffset < Desc->Size) {
        DBG_INFO("    ProductId    = \"%s\"",
                 (PCSTR)((PUCHAR)Desc + Desc->ProductIdOffset));
    }
}

VOID DebugDumpSeekPenalty(_In_ PDEVICE_SEEK_PENALTY_DESCRIPTOR Desc)
{
    DBG_INFO("  SeekPenalty: Version=%lu Size=%lu IncursSeekPenalty=%d",
             Desc->Version, Desc->Size, Desc->IncursSeekPenalty);
}

VOID DebugDumpTrim(_In_ PDEVICE_TRIM_DESCRIPTOR Desc)
{
    DBG_INFO("  Trim: Version=%lu Size=%lu TrimEnabled=%d",
             Desc->Version, Desc->Size, Desc->TrimEnabled);
}
